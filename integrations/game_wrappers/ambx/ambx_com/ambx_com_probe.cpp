// SPDX-License-Identifier: GPL-2.0-or-later
// CoCreate CamBXCOM and call amBX_EntryPoint.
//   ambx_com_probe.exe [--proxy|--local] [dllpath]
//     no dllpath → CoCreate from registry (needs install_ambx_com.ps1)
//     dllpath    → LoadLibrary + DllGetClassObject (no elevation)
#include <windows.h>
#include <objbase.h>
#include <psapi.h>
#include <cstdio>
#include <cstdint>
#include <cstring>

#pragma comment(lib, "psapi.lib")

static void PrintInterfacesComModules()
{
    HMODULE mods[512];
    DWORD needed = 0;
    if(!EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &needed))
        return;
    const unsigned n = needed / sizeof(HMODULE);
    for(unsigned i = 0; i < n; ++i)
    {
        char path[MAX_PATH]{};
        if(GetModuleFileNameA(mods[i], path, MAX_PATH) && std::strstr(path, "amBX_InterfacesCOM"))
            std::printf("loaded: %s\n", path);
    }
}

static const CLSID CLSID_CamBXCOM = {
    0x8C779023, 0xBD0E, 0x43A0, {0xA8, 0x76, 0xC4, 0xA5, 0x4E, 0x0A, 0x7D, 0x5C}};
static const IID IID_IamBXCOM = {
    0x2FEBF6A6, 0x9B56, 0x488B, {0x8D, 0x2A, 0x35, 0x84, 0x8D, 0xD4, 0xAC, 0x92}};

#pragma pack(push, 4)
struct EntryOut
{
    std::uint32_t status;
    void* pCore;
    void* pfnTeardown;
};
#pragma pack(pop)

/* Valid player markup: typed light asset + experience fragment with object. */
static const char kMarkup[] =
    "<ambx><version>1.0.0</version>"
    "<media><name>M</name><fragment><name>F</name>"
    "<asset><name>A</name><type>amBX_rgb_light</type><value>100 0 0</value>"
    "<state>A</state></asset>"
    "</fragment></media>"
    "<experience><name>E</name><level>normal</level>"
    "<fragment><name>F</name>"
    "<object><state>A</state><location>N</location>"
    "<duration>2.0</duration></object>"
    "</fragment></experience></ambx>";

static int Exercise(IUnknown* unk)
{
    auto** vtbl = *(void***)unk;
    using Ep = HRESULT(STDMETHODCALLTYPE*)(void*, ULONG, ULONG*, void*, void*);
    auto ep = (Ep)vtbl[7];
    ULONG actual = 0;
    EntryOut out{};
    HRESULT hr = ep(unk, 0x01010100u, &actual, nullptr, &out);
    std::printf("EntryPoint hr=0x%08lX actual=0x%08lX status=0x%08lX pCore=%p teardown=%p\n",
                (unsigned long)hr,
                (unsigned long)actual,
                (unsigned long)out.status,
                out.pCore,
                out.pfnTeardown);

    if(out.pCore && out.status == 0x3E8)
    {
        auto* core = (void**)out.pCore;
        using Reg = std::uint32_t(__cdecl*)(void*, void*, void*, void*, void*, void*, void*);
        auto register_app = (Reg)core[5];
        void* app = nullptr;
        std::uint32_t st =
            register_app(out.pCore, &app, (void*)"probe", (void*)"1.0", nullptr, nullptr, nullptr);
        std::printf("RegisterApp status=%u app=%p\n", st, app);
        if(app)
        {
            auto* appt = (void**)app;
            using Conn = std::uint32_t(__cdecl*)(void*, void*, void*, void*, void*, void*, void*);
            auto connect = (Conn)appt[2];
            /* Philips/ambxrt: ConnectEngine(app, 0, 0, 0, &eng, timeout_ms). */
            void* eng = nullptr;
            st = connect(app, nullptr, nullptr, nullptr, &eng, (void*)(std::uintptr_t)2000, nullptr);
            std::printf("ConnectEngine status=%u eng=%p app[1](data)=%p\n", st, eng, appt[1]);
            if(eng)
            {
                /* EngineClient1[2] = Send(data, len, 0, 0, 0, timeout_ms). */
                using Send = std::uint32_t(__cdecl*)(void*, void*, void*, void*, void*, void*, void*);
                auto send = (Send)((void**)eng)[2];
                st = send(eng,
                          (void*)kMarkup,
                          (void*)(std::uintptr_t)std::strlen(kMarkup),
                          nullptr,
                          nullptr,
                          nullptr,
                          (void*)(std::uintptr_t)2000);
                std::printf("EngineClient.Send markup status=%u eng[1](data)=%p\n", st, ((void**)eng)[1]);
                /* Let render thread emit GW01 grids. */
                Sleep(800);
            }
        }
    }
    return (out.status == 0x3E8) ? 0 : 3;
}

int main(int argc, char** argv)
{
    const char* mode = "local";
    const char* dll = nullptr;
    for(int i = 1; i < argc; ++i)
    {
        if(std::strcmp(argv[i], "--proxy") == 0)
            mode = "proxy";
        else if(std::strcmp(argv[i], "--local") == 0)
            mode = "local";
        else if(argv[i][0] != '-')
            dll = argv[i];
    }
    SetEnvironmentVariableA("OPENRGB_AMBX_COM", mode);
    SetEnvironmentVariableA("OPENRGB_GW_CAPTURE", "full");
    std::printf("mode=%s\n", mode);

    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if(FAILED(hr))
    {
        std::printf("CoInitializeEx failed 0x%08lX\n", (unsigned long)hr);
        return 1;
    }

    IUnknown* unk = nullptr;
    if(dll)
    {
        HMODULE mod = LoadLibraryA(dll);
        if(!mod)
        {
            std::printf("LoadLibrary failed err=%lu\n", GetLastError());
            CoUninitialize();
            return 2;
        }
        using GCO = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**);
        auto gco = (GCO)GetProcAddress(mod, "DllGetClassObject");
        if(!gco)
        {
            std::printf("DllGetClassObject missing\n");
            CoUninitialize();
            return 2;
        }
        IClassFactory* cf = nullptr;
        hr = gco(CLSID_CamBXCOM, IID_IClassFactory, (void**)&cf);
        if(FAILED(hr) || !cf)
        {
            std::printf("DllGetClassObject failed 0x%08lX\n", (unsigned long)hr);
            CoUninitialize();
            return 2;
        }
        hr = cf->CreateInstance(nullptr, IID_IamBXCOM, (void**)&unk);
        if(FAILED(hr))
            hr = cf->CreateInstance(nullptr, IID_IUnknown, (void**)&unk);
        cf->Release();
        std::printf("CreateInstance via DLL ok hr=0x%08lX\n", (unsigned long)hr);
    }
    else
    {
        hr = CoCreateInstance(CLSID_CamBXCOM, nullptr, CLSCTX_INPROC_SERVER, IID_IamBXCOM, (void**)&unk);
        if(FAILED(hr))
            hr = CoCreateInstance(CLSID_CamBXCOM, nullptr, CLSCTX_INPROC_SERVER, IID_IUnknown, (void**)&unk);
        std::printf("CoCreateInstance hr=0x%08lX\n", (unsigned long)hr);
    }

    if(FAILED(hr) || !unk)
    {
        CoUninitialize();
        return 2;
    }

    PrintInterfacesComModules();
    const int rc = Exercise(unk);
    unk->Release();
    CoUninitialize();
    return rc;
}
