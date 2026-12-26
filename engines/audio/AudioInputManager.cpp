// SPDX-License-Identifier: GPL-2.0-or-later

#include "AudioInputManager.h"

#include <QMutexLocker>
#include <algorithm>
#include <cmath>
#include <complex>
#include <utility>

static constexpr float kPi = 3.14159265358979323846f;

/* The level is measured between the quietest and the loudest of the last while. */
static constexpr float kLevelMinPeak = 0.0006f;
static constexpr float kLevelMinRange = 0.01f;

typedef std::array<std::complex<float>, AudioInputManager::kFftSize> FftBuffer;

AudioInputManager* AudioInputManager::instance()
{
    static AudioInputManager* const manager = new AudioInputManager();
    return manager;
}

AudioInputManager::Analysis::Analysis()
    : level_peak(kLevelMinPeak)
    , level_floor(kLevelMinPeak * 0.25f)
{
    peak.fill(0.1f);
    activity_peak.fill(0.05f);
}

AudioInputManager::AudioInputManager()
{
    eq_gain.fill(1.0f);
    level_timer.setInterval(33);
    connect(&level_timer, &QTimer::timeout, this, [this]() {
        float level;
        {
            QMutexLocker lock(&mutex);
            level = now.level;
        }
        emit LevelUpdated(level);
    });
}

void AudioInputManager::setDeviceByIndex(int index)
{
    if(index < 0 || index == selected_index)
    {
        return;
    }
    const bool was_running = running;
    stop();
    selected_index = index;
    if(was_running)
    {
        start();
    }
}

void AudioInputManager::start()
{
    if(running || selected_index < 0 || selected_index >= (int)devices.size())
    {
        return;
    }
    StartCapture(devices[(size_t)selected_index]);
    running = true;
    level_timer.start();
}

void AudioInputManager::stop()
{
    if(!running)
    {
        return;
    }
    running = false;
    level_timer.stop();
    StopCapture();
    QMutexLocker lock(&mutex);
    now = Analysis();
}

void AudioInputManager::setGain(float g)
{
    QMutexLocker lock(&mutex);
    gain = std::clamp(g, 0.05f, 100.0f);
}

void AudioInputManager::setSmoothing(float s)
{
    QMutexLocker lock(&mutex);
    smoothing = std::clamp(s, 0.0f, 0.99f);
}

void AudioInputManager::SetSampleRate(int rate)
{
    QMutexLocker lock(&mutex);
    sample_rate = std::max(8000, rate);
}

void AudioInputManager::setEqGain(int band_index, float g)
{
    if(band_index >= 0 && band_index < kBands)
    {
        QMutexLocker lock(&mutex);
        eq_gain[(size_t)band_index] = std::clamp(g, 0.0f, 2.0f);
    }
}

float AudioInputManager::getEqGain(int band_index) const
{
    QMutexLocker lock(&mutex);
    return band_index >= 0 && band_index < kBands ? eq_gain[(size_t)band_index] : 1.0f;
}

void AudioInputManager::resetEq()
{
    QMutexLocker lock(&mutex);
    eq_gain.fill(1.0f);
}

AudioInputManager::FrequencyRange AudioInputManager::RangeLocked() const
{
    return {(float)sample_rate / (float)kFftSize, (float)sample_rate * 0.5f};
}

AudioInputManager::FrequencyRange AudioInputManager::getRange() const
{
    QMutexLocker lock(&mutex);
    return RangeLocked();
}

/** A stretch of a range, both ends 0..1, in equal steps for the ear. */
static AudioInputManager::FrequencyRange Part(const AudioInputManager::FrequencyRange& range, float from, float to)
{
    const float ratio = range.high / range.low;
    return {range.low * std::pow(ratio, from), range.low * std::pow(ratio, to)};
}

AudioInputManager::FrequencyRange AudioInputManager::getBandRange(int band_index) const
{
    const float band = (float)std::clamp(band_index, 0, kBands - 1);
    return Part(getRange(), band / (float)kBands, (band + 1.0f) / (float)kBands);
}

void AudioInputManager::FeedPCM16(const int16_t* samples, int count)
{
    if(count <= 0)
    {
        return;
    }
    QMutexLocker lock(&mutex);
    double sum = 0.0;
    for(int i = 0; i < count; i++)
    {
        const float limited = std::tanh((float)samples[i] / 32768.0f * gain);
        now.samples.push_back(limited);
        sum += (double)limited * limited;
    }
    AddLevelLocked(std::sqrt(sum / count));
    if((int)now.samples.size() >= kFftSize)
    {
        AnalyzeLocked();
        now.samples.erase(now.samples.begin(), now.samples.end() - kFftSize / 2);
    }
}

void AudioInputManager::AddLevelLocked(double rms)
{
    const float value = (float)rms;
    now.level_peak = std::max(value > now.level_peak ? value : now.level_peak * 0.995f, kLevelMinPeak);
    now.level_floor = std::min(now.level_floor, now.level_peak);
    now.level_floor += (value - now.level_floor) * (value < now.level_floor ? 0.05f : 0.0005f);
    now.level_floor = std::clamp(now.level_floor, 1e-6f, now.level_peak * 0.9f);
    const float range = std::max(now.level_peak - now.level_floor, kLevelMinRange);
    const float level = std::clamp((value - now.level_floor) / range, 0.0f, 1.0f);
    now.level = smoothing * now.level + (1.0f - smoothing) * level;
}

static void Fft(FftBuffer& a)
{
    const size_t n = a.size();
    size_t j = 0;
    for(size_t i = 1; i < n; i++)
    {
        size_t bit = n >> 1;
        for(; j & bit; bit >>= 1)
        {
            j ^= bit;
        }
        j ^= bit;
        if(i < j)
        {
            std::swap(a[i], a[j]);
        }
    }
    for(size_t len = 2; len <= n; len <<= 1)
    {
        const float angle = -2.0f * kPi / (float)len;
        const std::complex<float> step(std::cos(angle), std::sin(angle));
        for(size_t i = 0; i < n; i += len)
        {
            std::complex<float> w(1.0f, 0.0f);
            for(size_t k = 0; k < len / 2; k++)
            {
                const std::complex<float> u = a[i + k];
                const std::complex<float> v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= step;
            }
        }
    }
}

static std::array<float, AudioInputManager::kFftSize> HannWindow()
{
    std::array<float, AudioInputManager::kFftSize> window;
    for(size_t i = 0; i < window.size(); i++)
    {
        window[i] = 0.5f * (1.0f - std::cos(2.0f * kPi * (float)i / (float)(window.size() - 1)));
    }
    return window;
}

void AudioInputManager::AnalyzeLocked()
{
    static const std::array<float, kFftSize> window = HannWindow();
    FftBuffer buffer;
    const size_t start = now.samples.size() - (size_t)kFftSize;
    for(size_t i = 0; i < buffer.size(); i++)
    {
        buffer[i] = now.samples[start + i] * window[i];
    }
    Fft(buffer);
    Mags mags;
    for(size_t i = 0; i < mags.size(); i++)
    {
        mags[i] = std::abs(buffer[i]) / (kFftSize * 0.5f);
    }
    AnalyzeBandsLocked(mags);
    AnalyzeSpectrumLocked(mags);
    AnalyzeOnsetLocked(mags);
    AnalyzeNotesLocked(mags);
    now.mags = mags;
}

/** The mean of the FFT in a range, quiet sounds lifted. */
template<size_t N>
static float RangeLoudness(const std::array<float, N>& mags, const AudioInputManager::FrequencyRange& range, float bin_hz)
{
    const int last = (int)N - 1;
    const int first = std::clamp((int)std::floor(range.low / bin_hz), 1, last - 1);
    const int end = std::clamp((int)std::ceil(range.high / bin_hz), first + 1, last);
    float sum = 0.0f;
    for(int i = first; i < end; i++)
    {
        sum += mags[(size_t)i];
    }
    const float mean = sum / (float)(end - first);
    return std::clamp(0.4f * std::log10(1.0f + 9.0f * mean) + 0.6f * std::min(mean, 1.0f), 0.0f, 1.0f);
}

void AudioInputManager::AnalyzeBandsLocked(const Mags& mags)
{
    /* How much of a band is what stands out of its own noise, against its plain level. */
    constexpr float kClarity = 0.60f;
    constexpr float kSlow = 0.052f;
    const FrequencyRange range = RangeLocked();
    for(size_t b = 0; b < kBands; b++)
    {
        const FrequencyRange part = Part(range, (float)b / (float)kBands, (float)(b + 1) / (float)kBands);
        const float loud = RangeLoudness(mags, part, range.low) * eq_gain[b];

        now.peak[b] = std::max({loud, now.peak[b] * (b < kBands / 4 ? 0.998f : 0.994f), 1e-6f});
        const float plain = std::min(1.0f, loud / now.peak[b]);

        now.noise_floor[b] += (loud - now.noise_floor[b]) * (loud <= now.noise_floor[b] ? 0.008f : 0.0008f);
        const float above = std::max(0.0f, (loud - now.noise_floor[b]) * (1.0f - kClarity * 0.88f));
        now.activity_peak[b] = std::max({above, now.activity_peak[b] * 0.992f, 1e-5f});
        const float activity = std::min(1.0f, above / now.activity_peak[b]);
        const float stands_out = activity * activity * (3.0f - 2.0f * activity);

        const float frame = (1.0f - kClarity) * plain + kClarity * stands_out;
        now.flux[b] = std::max(0.0f, frame - now.frame[b]);
        now.slow[b] += (frame - now.slow[b]) * kSlow;
        now.transient[b] = std::max(0.0f, frame - now.slow[b]);
        now.frame[b] = frame;
        now.bands[b] = smoothing * now.bands[b] + (1.0f - smoothing) * frame;
    }
}

void AudioInputManager::AnalyzeSpectrumLocked(const Mags& mags)
{
    const FrequencyRange range = RangeLocked();
    for(size_t i = 0; i < kSpectrumBins; ++i)
    {
        const FrequencyRange part = Part(range, (float)i / (float)kSpectrumBins, (float)(i + 1) / (float)kSpectrumBins);
        const float loud = RangeLoudness(mags, part, range.low);
        now.spectrum_peak[i] = std::max({loud, now.spectrum_peak[i] * 0.92f, 1e-4f});
        now.spectrum[i] = loud / now.spectrum_peak[i];
    }
}

/** How suddenly the sound changes, against how much it usually does. */
void AudioInputManager::AnalyzeOnsetLocked(const Mags& mags)
{
    float flux = 0.0f;
    for(size_t i = 0; i < mags.size(); i++)
    {
        flux += std::max(0.0f, mags[i] - now.mags[i]);
    }
    const float rise = std::log10(1.0f + 9.0f * flux);
    now.onset_mean = 0.92f * now.onset_mean + 0.08f * rise;
    const float excess = std::max(0.0f, rise - std::max(0.06f, now.onset_mean * 1.12f));
    now.onset = 0.55f * now.onset + 0.45f * std::min(1.0f, excess / std::max(0.07f, now.onset_mean));
}

/** Melody and voice (about 200 to 4000 Hz) count for more than the kick drum. */
static float VoiceWeight(float hz)
{
    if(hz < 80.0f)
    {
        return 0.04f;
    }
    if(hz < 200.0f)
    {
        return 0.20f + 0.55f * ((hz - 80.0f) / 120.0f);
    }
    if(hz <= 800.0f)
    {
        return 0.85f + 0.15f * ((hz - 200.0f) / 600.0f);
    }
    if(hz <= 2500.0f)
    {
        return 1.0f;
    }
    if(hz <= 4000.0f)
    {
        return 1.0f - 0.30f * ((hz - 2500.0f) / 1500.0f);
    }
    return 0.55f * (1.0f - (hz - 4000.0f) / 1000.0f);
}

/** All octaves laid over each other, and the notes that stand out there. */
void AudioInputManager::AnalyzeNotesLocked(const Mags& mags)
{
    const float bin_hz = RangeLocked().low;
    float sums[kChromaBins] = {};
    for(size_t i = 1; i < mags.size(); ++i)
    {
        const float hz = (float)i * bin_hz;
        if(hz < 55.0f || hz >= 5000.0f)
        {
            continue;
        }
        const float midi = 69.0f + 12.0f * std::log2(hz / 440.0f);
        const float middle = 1.0f - std::fabs(midi - std::floor(midi) - 0.5f) * 0.35f;
        sums[(int)midi % kChromaBins] += mags[i] * middle * VoiceWeight(hz);
    }

    const auto before = [](int c) { return (c + kChromaBins - 1) % kChromaBins; };
    const auto after = [](int c) { return (c + 1) % kChromaBins; };
    float blended[kChromaBins];
    float peak = 1e-6f;
    for(int c = 0; c < kChromaBins; ++c)
    {
        blended[c] = 0.65f * sums[c] + 0.175f * (sums[before(c)] + sums[after(c)]);
        peak = std::max(peak, blended[c]);
    }
    now.chroma_peak = 0.85f * now.chroma_peak + 0.15f * peak;
    const float norm = std::max(now.chroma_peak, 1e-5f);
    for(int c = 0; c < kChromaBins; ++c)
    {
        now.chroma[(size_t)c] = 0.55f * now.chroma[(size_t)c] + 0.45f * std::min(1.0f, blended[c] / norm);
    }

    std::vector<NotePeak> heard;
    const float least = std::max(0.08f, now.note_drive * 0.35f);
    for(int c = 0; c < kChromaBins && (int)heard.size() < kMaxNotePeaks; ++c)
    {
        const float here = now.chroma[(size_t)c];
        const float rise = here - now.chroma[(size_t)before(c)];
        const float fall = here - now.chroma[(size_t)after(c)];
        if(rise <= 0.0f || fall < 0.0f || here < least)
        {
            continue;
        }
        const float towards_louder = rise / (rise + fall) - 0.5f;
        heard.push_back({(float)c + towards_louder, std::min(1.0f, here * 1.15f)});
    }
    TrackNotesLocked(heard);
}

/** a - b on a circle, the short way round. */
static float CircleDelta(float a, float b, float round)
{
    return std::remainder(a - b, round);
}

static float OnCircle(float value, float round)
{
    return value - round * std::floor(value / round);
}

/** Notes that go on slide to where they are heard now; the others fade. */
void AudioInputManager::TrackNotesLocked(const std::vector<NotePeak>& heard)
{
    std::vector<NotePeak> old = now.notes;
    std::vector<NotePeak> next;
    for(const NotePeak& note : heard)
    {
        NotePeak* nearest = nullptr;
        float distance = 1.65f;
        for(NotePeak& candidate : old)
        {
            const float d = std::fabs(CircleDelta(note.mean, candidate.mean, 12.0f));
            if(candidate.amp > 0.0f && d < distance)
            {
                nearest = &candidate;
                distance = d;
            }
        }
        NotePeak out = note;
        if(nearest)
        {
            out.mean = nearest->mean + 0.32f * CircleDelta(note.mean, nearest->mean, 12.0f);
            out.amp = 0.42f * nearest->amp + 0.58f * note.amp;
            nearest->amp = 0.0f; /* taken */
        }
        out.mean = OnCircle(out.mean, 12.0f);
        next.push_back(out);
    }
    for(NotePeak note : old)
    {
        note.amp *= 0.72f;
        if(note.amp >= 0.04f)
        {
            next.push_back(note);
        }
    }
    std::sort(next.begin(), next.end(), [](const NotePeak& a, const NotePeak& b) { return a.amp > b.amp; });
    if(next.size() > kMaxNotePeaks)
    {
        next.resize(kMaxNotePeaks);
    }
    now.notes = std::move(next);

    const float loudest = now.notes.empty() ? 0.0f : now.notes.front().amp;
    now.note_drive = 0.70f * now.note_drive + 0.30f * std::min(loudest, 1.0f);
    if(loudest > 0.04f)
    {
        now.note_hue = OnCircle(now.note_hue + 0.55f * CircleDelta(now.notes.front().mean / 12.0f, now.note_hue, 1.0f), 1.0f);
    }
    else if(now.note_drive < 0.08f)
    {
        now.note_hue = OnCircle(now.note_hue + 0.0025f, 1.0f); /* quiet: does not stay on the last note */
    }
}

std::vector<float> AudioInputManager::getBands() const
{
    QMutexLocker lock(&mutex);
    return std::vector<float>(now.bands.begin(), now.bands.end());
}

std::vector<float> AudioInputManager::getSpectrum(int columns) const
{
    QMutexLocker lock(&mutex);
    std::vector<float> out((size_t)std::max(1, columns));
    for(size_t i = 0; i < out.size(); ++i)
    {
        out[i] = now.spectrum[(2 * i + 1) * kSpectrumBins / (2 * out.size())];
    }
    return out;
}

float AudioInputManager::getOnsetLevel() const
{
    QMutexLocker lock(&mutex);
    return now.onset;
}

std::vector<AudioInputManager::NotePeak> AudioInputManager::getActiveNotes() const
{
    QMutexLocker lock(&mutex);
    return now.notes;
}

float AudioInputManager::getDominantNoteHue01() const
{
    QMutexLocker lock(&mutex);
    return now.note_hue;
}

float AudioInputManager::getNoteDrive01() const
{
    QMutexLocker lock(&mutex);
    return now.note_drive;
}

/** A note of any octave falls into the range. */
static bool NoteInRange(float note, float low_hz, float high_hz)
{
    for(int octave = 1; octave <= 8; ++octave)
    {
        const float hz = 440.0f * std::exp2((12.0f * (float)octave + note - 69.0f) / 12.0f);
        if(hz >= low_hz && hz <= high_hz)
        {
            return true;
        }
    }
    return false;
}

float AudioInputManager::NoteEnergyLocked(float low_hz, float high_hz) const
{
    float best = 0.0f;
    for(int c = 0; c < kChromaBins; ++c)
    {
        if(now.chroma[(size_t)c] > best && NoteInRange((float)c, low_hz, high_hz))
        {
            best = now.chroma[(size_t)c];
        }
    }
    for(const NotePeak& note : now.notes)
    {
        if(note.amp > best && NoteInRange(note.mean, low_hz, high_hz))
        {
            best = note.amp;
        }
    }
    return std::min(best, 1.0f);
}

float AudioInputManager::getNoteEnergyInHz(float low_hz, float high_hz) const
{
    QMutexLocker lock(&mutex);
    return NoteEnergyLocked(low_hz, high_hz);
}

static float Mean(const std::array<float, AudioInputManager::kBands>& values, int first, int last, bool* any)
{
    first = std::max(first, 0);
    last = std::min(last, AudioInputManager::kBands - 1);
    *any = last >= first;
    float sum = 0.0f;
    for(int i = first; i <= last; ++i)
    {
        sum += values[(size_t)i];
    }
    return *any ? sum / (float)(last - first + 1) : 0.0f;
}

float AudioInputManager::BandMeasureLocked(const Bands& values, float low_hz, float high_hz) const
{
    const FrequencyRange range = RangeLocked();
    const auto band = [&range](float hz) {
        const float at = std::log(std::clamp(hz, range.low, range.high) / range.low) / std::log(range.high / range.low);
        return std::min((int)(at * kBands), kBands - 1);
    };
    const int first = band(low_hz);
    const int last = std::max(band(high_hz), std::min(first + 1, kBands - 1));
    const int span = last - first + 1;

    /* The middle of the range counts for more than its ends. */
    float sum = 0.0f;
    float weights = 0.0f;
    for(int i = first; i <= last; ++i)
    {
        const float s = span > 1 ? std::sin(kPi * (float)(i - first) / (float)(span - 1)) : 1.0f;
        const float weight = 0.12f + 0.88f * s * s;
        sum += values[(size_t)i] * weight;
        weights += weight;
    }

    const int beside = std::max(1, span / 2);
    bool has_below = false;
    bool has_above = false;
    const float below = Mean(values, first - beside, first - 1, &has_below);
    const float above = Mean(values, last + 1, last + beside, &has_above);
    const float spill = has_below && has_above ? 0.5f * (below + above) : below + above;
    return std::clamp(sum / weights - 0.55f * spill * (1.05f + 0.35f * (float)span / 8.0f), 0.0f, 1.0f);
}

float AudioInputManager::getBandOnsetLevel(float low_hz, float high_hz) const
{
    QMutexLocker lock(&mutex);
    const float rise = std::log10(1.0f + 9.0f * BandMeasureLocked(now.flux, low_hz, high_hz));
    const float excess = std::max(0.0f, rise - std::max(0.05f, now.onset_mean * 0.85f));
    const float onset = std::min(1.0f, excess / std::max(0.06f, now.onset_mean));
    return std::max(onset, NoteEnergyLocked(low_hz, high_hz) * 0.55f);
}

static float WithNote(float band, float note)
{
    return note > 1e-4f ? std::min(1.0f, 0.72f * band + 0.28f * note) : band;
}

float AudioInputManager::getBandTransientEnergyHz(float low_hz, float high_hz) const
{
    QMutexLocker lock(&mutex);
    return WithNote(BandMeasureLocked(now.transient, low_hz, high_hz), NoteEnergyLocked(low_hz, high_hz));
}

float AudioInputManager::getBandSlowEnergyHz(float low_hz, float high_hz) const
{
    QMutexLocker lock(&mutex);
    return WithNote(BandMeasureLocked(now.slow, low_hz, high_hz), NoteEnergyLocked(low_hz, high_hz));
}
