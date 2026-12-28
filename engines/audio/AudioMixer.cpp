// SPDX-License-Identifier: GPL-2.0-or-later

#include "AudioMixer.h"

#include <algorithm>
#include <cmath>
#include <utility>

static constexpr float kPi = 3.14159265358979323846f;
/* Quieter than this (about -56 dB) is silence. */
static constexpr float kSilence = 0.0015f;

AudioMixer::AudioMixer()
    : reference(kSilence)
{
    samples.reserve((size_t)kFft * 2);
}

void AudioMixer::SetSampleRate(int rate)
{
    rate = std::max(8000, rate);
    thin = std::max(1, (int)std::lround((float)rate / 48000.0f));
    thin_count = 0;
    thin_sum = 0.0f;
    sample_rate = rate / thin;
}

void AudioMixer::Feed(const float* in, int frames)
{
    for(int i = 0; i < frames; ++i)
    {
        thin_sum += std::complex<float>(in[2 * i], in[2 * i + 1]);
        if(++thin_count < thin)
        {
            continue;
        }
        samples.push_back(thin_sum / (float)thin);
        thin_sum = 0.0f;
        thin_count = 0;
        if((int)samples.size() == kFft)
        {
            Analyze();
            samples.erase(samples.begin(), samples.begin() + kHop);
        }
    }
}

static void Fft(std::vector<std::complex<float>>& a)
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
    static const std::vector<std::complex<float>> turns = [n]() {
        std::vector<std::complex<float>> t(n / 2);
        for(size_t k = 0; k < t.size(); ++k)
        {
            t[k] = std::polar(1.0f, -2.0f * kPi * (float)k / (float)n);
        }
        return t;
    }();
    for(size_t len = 2; len <= n; len <<= 1)
    {
        for(size_t i = 0; i < n; i += len)
        {
            for(size_t k = 0; k < len / 2; k++)
            {
                const std::complex<float> u = a[i + k];
                const std::complex<float> v = a[i + k + len / 2] * turns[k * (n / len)];
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
            }
        }
    }
}

template<size_t N>
static float Median(std::array<float, N> values)
{
    std::nth_element(values.begin(), values.begin() + N / 2, values.end());
    return values[N / 2];
}

int AudioMixer::BinOf(float hz) const
{
    return std::clamp((int)std::lround(hz * (float)kFft / (float)sample_rate), 1, kBins - 1);
}

float AudioMixer::Energy(const Bins& bins, float low_hz, float high_hz) const
{
    float sum = 0.0f;
    for(int i = BinOf(low_hz); i <= BinOf(high_hz); ++i)
    {
        sum += bins[(size_t)i] * bins[(size_t)i];
    }
    return std::sqrt(sum);
}

/** The newest kFft samples, every kHop samples. */
void AudioMixer::Analyze()
{
    static const std::vector<float> window = []() {
        std::vector<float> w((size_t)kFft);
        for(size_t i = 0; i < w.size(); ++i)
        {
            w[i] = 0.5f - 0.5f * std::cos(2.0f * kPi * (float)i / (float)kFft);
        }
        return w;
    }();

    float sum = 0.0f;
    for(size_t i = (size_t)(kFft - kHop); i < (size_t)kFft; ++i)
    {
        sum += 0.5f * std::norm(samples[i]);
    }
    const float dt = (float)kHop / (float)sample_rate;
    const float loud = std::sqrt(sum / (float)kHop);
    /* The volume of the song: up at once, down over a quiet minute. */
    reference = std::max({loud, reference * std::exp(-dt / 20.0f), kSilence});
    const float level = loud < kSilence ? 0.0f : std::min(1.0f, loud / reference);
    sound.level = std::max(level, sound.level * std::exp(-dt / 0.15f));

    std::vector<std::complex<float>> buffer((size_t)kFft);
    for(size_t i = 0; i < buffer.size(); ++i)
    {
        buffer[i] = samples[i] * window[i];
    }
    Fft(buffer);
    /* One transform does both sides: what is even in it is left, what is odd is right. */
    for(size_t i = 1; i < (size_t)kBins; ++i)
    {
        const std::complex<float> a = buffer[i];
        const std::complex<float> b = std::conj(buffer[(size_t)kFft - i]);
        const std::complex<float> left = 0.5f * (a + b);
        const std::complex<float> right = std::complex<float>(0.0f, -0.5f) * (a - b);
        const float both = std::norm(left) + std::norm(right);
        mags[i] = std::sqrt(0.5f * both) / (kFft * 0.25f);
        alike[i] += 0.30f * (2.0f * (left * std::conj(right)).real() - alike[i]);
        power[i] += 0.30f * (both - power[i]);
    }
    past[(size_t)past_at] = mags;
    past_at = (past_at + 1) % kPast;

    Separate();
    MeasureStrips(dt);
    MeasureSpectrum(dt);
    MeasureNotes();
}

/** A note goes on: it is still there in the middle of the last frames. A drum is there in all pitches at once: it
 *  is still there in the middle of the pitches beside it. */
void AudioMixer::Separate()
{
    const int low_end = BinOf(320.0f);
    for(int i = 1; i < kBins; ++i)
    {
        const size_t at = (size_t)i;
        std::array<float, kPast> times;
        for(size_t t = 0; t < times.size(); ++t)
        {
            times[t] = past[t][at];
        }
        const float here = mags[at];
        const float goes_on = std::min(here, Median(times));
        if(i < low_end)
        {
            /* Too few pitches down here to compare; what is new is a drum. */
            tones[at] = goes_on;
            drums[at] = here - goes_on;
            rest[at] = 0.0f;
            continue;
        }
        std::array<float, kBeside> pitches;
        for(int k = 0; k < kBeside; ++k)
        {
            pitches[(size_t)k] = mags[(size_t)std::clamp(i + k - kBeside / 2, 1, kBins - 1)];
        }
        const float wide = std::min(here, Median(pitches));
        const float a = wide * wide;
        const float b = goes_on * goes_on;
        const float drum = a / (a + b + 1e-14f);
        drums[at] = wide * drum;
        tones[at] = goes_on * (1.0f - drum);
        rest[at] = std::max(0.0f, here - drums[at] - tones[at]);
    }
}

/** 0 up to `from`, 1 from `to`, soft in between. */
static float Ramp(float from, float to, float value)
{
    const float x = std::clamp((value - from) / (to - from), 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}

void AudioMixer::MeasureStrips(float dt)
{
    /* In the middle of the stereo picture, or beside it. */
    float middle = 0.0f;
    float beside = 0.0f;
    float voice = 0.0f;
    float instruments = 0.0f;
    const float apart = std::clamp((width - 0.02f) / 0.06f, 0.0f, 1.0f); /* a mono song has no sides to go by */
    for(int i = BinOf(200.0f); i <= BinOf(5000.0f); ++i)
    {
        const size_t at = (size_t)i;
        const float same = alike[at] / (power[at] + 1e-12f);
        const float centre = std::clamp((same - 0.55f) / 0.35f, 0.0f, 1.0f);
        const float tone = tones[at] * tones[at];
        const float sung = tones[at] + rest[at];
        middle += centre * tone;
        beside += (1.0f - centre) * tone;
        voice += centre * sung * sung;
        instruments += (1.0f - centre * apart) * tone;
    }
    if(middle + beside > kSilence * kSilence)
    {
        width += 0.02f * (beside / (middle + beside) - width);
    }

    /* A new bass note is new at its own pitch, but the bass as a whole is hardly louder for it. A kick is, and it
       is louder than the bass that goes on under it. */
    std::array<float, kPast> lows;
    for(size_t t = 0; t < lows.size(); ++t)
    {
        lows[t] = Energy(past[t], 40.0f, 125.0f);
    }
    const float jump = std::max(0.0f, Energy(mags, 40.0f, 125.0f) - Median(lows));
    const float fresh = Energy(drums, 40.0f, 125.0f);
    const float is_kick = Ramp(0.50f, 0.95f, fresh / (Energy(tones, 40.0f, 125.0f) + 1e-6f));

    /* A snare is a drum with a hiss; a kick, or a word that starts, has much less of that. */
    const float skin = Energy(drums, 170.0f, 550.0f);
    const float hiss = Energy(drums, 3000.0f, 7000.0f);
    const float is_snare = Ramp(0.03f, 0.11f, hiss / (skin + 1e-6f));

    std::array<float, kChannels> now;
    now[Kick] = std::min(fresh, jump) * is_kick;
    now[Snare] = std::sqrt(skin * hiss) * is_snare;
    now[Hats] = Energy(drums, 7500.0f, 15000.0f);
    now[Bass] = Energy(tones, 40.0f, 260.0f);
    now[Vocals] = std::sqrt(voice);
    now[Melody] = std::sqrt(instruments);
    /* What starts a hit: the channel itself, but a bass note starts where the lows are new and it is no kick. */
    std::array<float, kChannels> starts = now;
    starts[Bass] = fresh * (1.0f - is_kick) * 2.0f;

    struct Scale
    {
        float least;   /**< of the whole song: the least its full scale can be, or its noise would fill the room */
        float release; /**< how long it rings on */
        float gap;     /**< the least time between two hits */
        float step;    /**< how much it has to rise for a hit */
        float curve;   /**< under 1 lifts the soft hits, for a channel that others spill into */
    };
    static constexpr Scale kScales[kChannels] = {
        {0.35f, 0.14f, 0.13f, 0.36f, 1.0f},  {0.11f, 0.12f, 0.12f, 0.36f, 1.0f}, {0.04f, 0.06f, 0.08f, 0.34f, 0.6f},
        {0.20f, 0.16f, 0.18f, 0.26f, 1.0f},  {0.18f, 0.16f, 0.18f, 0.26f, 1.0f}, {0.08f, 0.20f, 0.18f, 0.26f, 1.0f}};
    constexpr int kGrow = 2;
    for(size_t c = 0; c < (size_t)kChannels; ++c)
    {
        const Scale& scale = kScales[c];
        Strip& strip = strips[c];
        strip.peak = std::max({now[c], strip.peak * std::exp(-dt / 8.0f), reference * scale.least});
        const float level = std::pow(now[c] / strip.peak, scale.curve);
        const float value = std::pow(std::min(1.0f, starts[c] / strip.peak), scale.curve);
        sound.channels[c] = std::max(level, sound.channels[c] * std::exp(-dt / scale.release));

        const float lowest = *std::min_element(strip.before.begin(), strip.before.end());
        std::move(strip.before.begin() + 1, strip.before.end(), strip.before.begin());
        strip.before.back() = value;
        if(c == (size_t)Bass && (strips[Kick].rising > 0.0f || strips[Kick].rest > 0))
        {
            strip.rising = 0.0f; /* that was the kick */
            continue;
        }
        if(strip.rest > 0)
        {
            --strip.rest;
        }
        else if(strip.rising > 0.0f)
        {
            /* Waits for the top, but not for long. */
            const bool grows = value > strip.rising * 1.03f;
            strip.rising = std::max(strip.rising, value);
            if(!grows || ++strip.grown >= kGrow)
            {
                ++sound.hits[c];
                sound.strength[c] = std::min(1.0f, strip.rising);
                strip.rising = 0.0f;
                strip.rest = (int)std::lround(scale.gap / dt);
            }
        }
        else if(value - lowest > scale.step)
        {
            strip.rising = value;
            strip.grown = 0;
        }
    }
}

/** In decibels under the volume of the song, high notes lifted as the ear does. */
void AudioMixer::MeasureSpectrum(float dt)
{
    constexpr float kRange = 42.0f;
    const float bin_hz = (float)sample_rate / (float)kFft;
    const float fall = std::exp(-dt / 0.12f);
    for(int c = 0; c < kColumns; ++c)
    {
        const float low = kLowHz * std::pow(kHighHz / kLowHz, (float)c / (float)kColumns);
        const float high = kLowHz * std::pow(kHighHz / kLowHz, (float)(c + 1) / (float)kColumns);
        const float from = low / bin_hz;
        const float to = high / bin_hz;
        float most = 0.0f;
        if(to - from < 1.5f)
        {
            const float at = std::clamp(0.5f * (from + to), 1.0f, (float)(kBins - 2));
            const size_t i = (size_t)at;
            most = mags[i] + (at - (float)i) * (mags[i + 1] - mags[i]);
        }
        for(int i = (int)std::ceil(from); i <= std::min((int)to, kBins - 1); ++i)
        {
            most = std::max(most, mags[(size_t)i]);
        }
        const float lift = 4.0f * std::log2(std::max(low, 100.0f) / 100.0f);
        const float db = 20.0f * std::log10(most / reference + 1e-6f) + lift;
        float& column = sound.spectrum[(size_t)c];
        column = std::max(std::clamp(1.0f + db / kRange, 0.0f, 1.0f), column * fall);
    }
}

/** All octaves laid over each other, and the notes that stand out there. */
void AudioMixer::MeasureNotes()
{
    float sums[kSemitones] = {};
    for(int i = BinOf(110.0f); i <= BinOf(4000.0f); ++i)
    {
        const float hz = (float)i * (float)sample_rate / (float)kFft;
        const float midi = 69.0f + 12.0f * std::log2(hz / 440.0f);
        const float nearest = std::floor(midi + 0.5f);
        const float middle = 1.0f - std::fabs(midi - nearest);
        sums[(int)nearest % kSemitones] += tones[(size_t)i] * middle;
    }
    const float peak = *std::max_element(std::begin(sums), std::end(sums));
    chroma_peak = std::max({peak, chroma_peak * 0.995f, reference * 0.05f});
    for(int c = 0; c < kSemitones; ++c)
    {
        chroma[(size_t)c] += 0.35f * (sums[c] / chroma_peak - chroma[(size_t)c]);
    }

    std::vector<Note> heard;
    for(int c = 0; c < kSemitones && (int)heard.size() < kNotes; ++c)
    {
        const float here = chroma[(size_t)c];
        const float rise = here - chroma[(size_t)((c + kSemitones - 1) % kSemitones)];
        const float fall = here - chroma[(size_t)((c + 1) % kSemitones)];
        if(rise <= 0.0f || fall < 0.0f || here < std::max(0.12f, sound.note_drive * 0.35f))
        {
            continue;
        }
        heard.push_back({(float)c + rise / (rise + fall) - 0.5f, std::min(1.0f, here * 1.15f)});
    }
    TrackNotes(heard);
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
void AudioMixer::TrackNotes(const std::vector<Note>& heard)
{
    std::vector<Note> old = sound.notes;
    std::vector<Note> next;
    for(const Note& note : heard)
    {
        Note* nearest = nullptr;
        float distance = 1.65f;
        for(Note& candidate : old)
        {
            const float d = std::fabs(CircleDelta(note.mean, candidate.mean, 12.0f));
            if(candidate.amp > 0.0f && d < distance)
            {
                nearest = &candidate;
                distance = d;
            }
        }
        Note out = note;
        if(nearest)
        {
            out.mean = nearest->mean + 0.32f * CircleDelta(note.mean, nearest->mean, 12.0f);
            out.amp = 0.42f * nearest->amp + 0.58f * note.amp;
            nearest->amp = 0.0f; /* taken */
        }
        out.mean = OnCircle(out.mean, 12.0f);
        next.push_back(out);
    }
    for(Note note : old)
    {
        note.amp *= 0.80f;
        if(note.amp >= 0.04f)
        {
            next.push_back(note);
        }
    }
    std::sort(next.begin(), next.end(), [](const Note& a, const Note& b) { return a.amp > b.amp; });
    if(next.size() > (size_t)kNotes)
    {
        next.resize((size_t)kNotes);
    }
    sound.notes = std::move(next);

    const float loudest = sound.notes.empty() ? 0.0f : sound.notes.front().amp;
    sound.note_drive += 0.30f * (std::min(loudest, 1.0f) - sound.note_drive);
    if(loudest > 0.04f)
    {
        sound.note_hue =
            OnCircle(sound.note_hue + 0.25f * CircleDelta(sound.notes.front().mean / 12.0f, sound.note_hue, 1.0f), 1.0f);
    }
}
