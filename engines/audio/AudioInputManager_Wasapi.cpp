// SPDX-License-Identifier: GPL-2.0-or-later

/* Windows capture (WASAPI). Linux and macOS: AudioInputManager_Unix.cpp. */

#ifdef _WIN32

#include "AudioInputManager.h"
#include "PluginLog.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <thread>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <Functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace
{
struct ComScope
{
    HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    ~ComScope()
    {
        if(SUCCEEDED(result))
        {
            CoUninitialize();
        }
    }
};

/** Memory that Windows hands out. */
template<typename T>
struct CoMem
{
    T* p = nullptr;

    ~CoMem()
    {
        CoTaskMemFree(p);
    }
};
} // namespace

/** One channel of a frame into left and right. Surround sound is folded down. */
static void AddToSides(float* sides, float sample, int channel, int channels)
{
    constexpr float kFolded = 0.7f;
    const bool middle = channels == 1 || (channels >= 6 && (channel == 2 || channel == 3)); /* centre and subwoofer */
    const float part = channels == 1 || (channel < 2 && !middle) ? sample : sample * kFolded;
    if(middle || channel % 2 == 0)
    {
        sides[0] += part;
    }
    if(middle || channel % 2 == 1)
    {
        sides[1] += part;
    }
}

static ComPtr<IMMDeviceEnumerator> Enumerator()
{
    ComPtr<IMMDeviceEnumerator> enumerator;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
    return enumerator;
}

/** One sample, -1..1. `bytes` is the room it takes: 24-bit sound comes in three or four. */
static float ReadSample(const BYTE* at, int bytes, bool is_float)
{
    if(is_float)
    {
        float value;
        std::memcpy(&value, at, sizeof(value));
        return value;
    }
    /* The top bytes, whatever the size. */
    uint32_t value = 0;
    std::memcpy(reinterpret_cast<BYTE*>(&value) + (4 - bytes), at, (size_t)bytes);
    return (float)(int32_t)value / 2147483648.0f;
}

class AudioInputManager::WasapiCapturer
{
public:
    WasapiCapturer(AudioInputManager* mgr, const Device& dev)
        : manager(mgr)
        , device(dev)
        , thread([this]() { Run(); })
    {
    }

    ~WasapiCapturer()
    {
        stopping = true;
        thread.join();
    }

private:
    /** Until told to stop. A device that is unplugged, or changes its format, is opened again. */
    void Run()
    {
        ComScope com;
        bool logged = false;
        while(!stopping)
        {
            const HRESULT hr = Capture(&logged);
            if(stopping)
            {
                return;
            }
            if(!logged)
            {
                LOG_WARNING("[Audio] The audio device stopped (0x%08lx); trying it again every second", (unsigned long)hr);
                logged = true;
            }
            for(int i = 0; i < 20 && !stopping; ++i)
            {
                Sleep(50);
                FeedSilence(50);
            }
        }
    }

    /** The effects go dark instead of staying at the last sound. */
    void FeedSilence(int ms)
    {
        const int frames = rate * ms / 1000;
        stereo.assign((size_t)frames * 2, 0.0f);
        manager->Feed(stereo.data(), frames);
    }

    HRESULT Capture(bool* logged)
    {
        const ComPtr<IMMDeviceEnumerator> enumerator = Enumerator();
        if(!enumerator)
        {
            return E_FAIL;
        }
        ComPtr<IMMDevice> endpoint;
        HRESULT hr = enumerator->GetDevice(reinterpret_cast<LPCWSTR>(device.id.utf16()), &endpoint);
        ComPtr<IAudioClient> client;
        if(SUCCEEDED(hr))
        {
            hr = endpoint->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client);
        }
        CoMem<WAVEFORMATEX> format;
        if(SUCCEEDED(hr))
        {
            hr = client->GetMixFormat(&format.p);
        }
        if(SUCCEEDED(hr))
        {
            hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, device.loopback ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0,
                                    0, 0, format.p, nullptr);
        }
        ComPtr<IAudioCaptureClient> capture;
        if(SUCCEEDED(hr))
        {
            hr = client->GetService(IID_PPV_ARGS(&capture));
        }
        if(SUCCEEDED(hr))
        {
            hr = client->Start();
        }
        if(FAILED(hr))
        {
            return hr;
        }

        GUID kind = {};
        if(format.p->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
        {
            kind = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(format.p)->SubFormat;
        }
        const bool is_float = format.p->wFormatTag == WAVE_FORMAT_IEEE_FLOAT || kind == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
        const bool is_pcm = format.p->wFormatTag == WAVE_FORMAT_PCM || kind == KSDATAFORMAT_SUBTYPE_PCM;
        const int channels = format.p->nChannels;
        const int bytes = format.p->wBitsPerSample / 8;
        if(channels < 1 || !(is_float ? bytes == 4 : is_pcm && bytes >= 2 && bytes <= 4))
        {
            return AUDCLNT_E_UNSUPPORTED_FORMAT;
        }
        rate = (int)format.p->nSamplesPerSec;
        manager->SetSampleRate(rate);
        *logged = false;

        constexpr int kWaitMs = 5;
        int quiet_ms = 0;
        while(!stopping)
        {
            UINT32 waiting = 0;
            hr = capture->GetNextPacketSize(&waiting);
            if(FAILED(hr))
            {
                return hr;
            }
            if(waiting == 0)
            {
                /* An output that plays nothing sends nothing. */
                Sleep(kWaitMs);
                quiet_ms += kWaitMs;
                if(quiet_ms >= 50)
                {
                    FeedSilence(kWaitMs);
                }
                continue;
            }
            quiet_ms = 0;
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            hr = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
            if(FAILED(hr))
            {
                return hr;
            }
            stereo.assign((size_t)frames * 2, 0.0f);
            if(!(flags & AUDCLNT_BUFFERFLAGS_SILENT))
            {
                for(size_t i = 0; i < (size_t)frames; ++i)
                {
                    for(int c = 0; c < channels; ++c, data += bytes)
                    {
                        AddToSides(&stereo[i * 2], ReadSample(data, bytes, is_float), c, channels);
                    }
                }
            }
            capture->ReleaseBuffer(frames);
            manager->Feed(stereo.data(), (int)frames);
        }
        client->Stop();
        return S_OK;
    }

    AudioInputManager* const manager;
    const Device device;
    int rate = 48000;
    std::vector<float> stereo;
    std::atomic<bool> stopping{false};
    std::thread thread; /* last: it uses all the others */
};

QStringList AudioInputManager::listInputDevices()
{
    QStringList names;
    devices.clear();
    ComScope com;
    const ComPtr<IMMDeviceEnumerator> enumerator = Enumerator();
    if(!enumerator)
    {
        return names;
    }
    for(const EDataFlow flow : {eRender, eCapture})
    {
        ComPtr<IMMDeviceCollection> endpoints;
        UINT count = 0;
        if(FAILED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &endpoints))
           || FAILED(endpoints->GetCount(&count)))
        {
            continue;
        }
        for(UINT i = 0; i < count; i++)
        {
            ComPtr<IMMDevice> endpoint;
            CoMem<WCHAR> id;
            ComPtr<IPropertyStore> properties;
            if(FAILED(endpoints->Item(i, &endpoint)) || FAILED(endpoint->GetId(&id.p))
               || FAILED(endpoint->OpenPropertyStore(STGM_READ, &properties)))
            {
                continue;
            }
            PROPVARIANT value;
            PropVariantInit(&value);
            properties->GetValue(PKEY_Device_FriendlyName, &value);
            QString name = value.vt == VT_LPWSTR ? QString::fromWCharArray(value.pwszVal) : QStringLiteral("(Unknown)");
            PropVariantClear(&value);
            if(flow == eRender)
            {
                name += QStringLiteral(" (Loopback)");
            }
            names << name;
            devices.push_back({QString::fromWCharArray(id.p), flow == eRender});
        }
    }
    return names;
}

void AudioInputManager::StartCapture(const Device& device)
{
    capturer = std::make_shared<WasapiCapturer>(this, device);
}

void AudioInputManager::StopCapture()
{
    capturer.reset();
}

#endif // _WIN32
