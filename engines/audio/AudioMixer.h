// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef AUDIOMIXER_H
#define AUDIOMIXER_H

#include <array>
#include <complex>
#include <cstdint>
#include <vector>

/** Takes a finished song apart again, as far as that goes while it plays: six channels, like on a mixing desk.
 *  Drums are short and wide, notes are long and narrow; the voice, the kick and the bass are in the middle of
 *  the stereo picture, the rest is mostly beside it. Each channel is measured against itself only. */
class AudioMixer
{
public:
    enum Channel : int
    {
        Kick = 0,
        Snare = 1,
        Hats = 2,
        Bass = 3,
        Vocals = 4,
        Melody = 5,
        kChannels = 6
    };
    static constexpr int kColumns = 64;
    static constexpr int kNotes = 8;
    static constexpr float kLowHz = 40.0f;
    static constexpr float kHighHz = 16000.0f;

    /** A note that sounds: `mean` is its place in the octave, 0..12 from C. */
    struct Note
    {
        float mean = 0.0f;
        float amp = 0.0f;
    };

    /** What there is to hear now; a new one is silence. All 0..1. */
    struct Sound
    {
        float level = 0.0f;
        std::array<float, kChannels> channels{};
        std::array<std::uint32_t, kChannels> hits{}; /**< how many there have been */
        std::array<float, kChannels> strength{};     /**< of the last hit */
        std::array<float, kColumns> spectrum{};      /**< kLowHz to kHighHz, equal steps for the ear */
        std::vector<Note> notes;                     /**< loudest first */
        float note_drive = 0.0f;
        float note_hue = 0.0f;
    };

    AudioMixer();

    void SetSampleRate(int rate);
    /** Left and right in turn. */
    void Feed(const float* samples, int frames);
    const Sound& Now() const { return sound; }

private:
    static constexpr int kFft = 2048;
    static constexpr int kHop = 512;
    static constexpr int kBins = kFft / 2;
    static constexpr int kPast = 13;     /**< frames that tell a note from a drum, about 140 ms */
    static constexpr int kBeside = 17;   /**< bins that tell a drum from a note */
    static constexpr int kSemitones = 12;

    typedef std::array<float, kBins> Bins;

    /** What a channel does over time. */
    struct Strip
    {
        float peak = 0.0f;
        std::array<float, 6> before{}; /**< the last frames */
        float rising = 0.0f;           /**< the top of a hit that is still growing, 0 for none */
        int   grown = 0;
        int   rest = 0;                /**< frames until the next hit can come */
    };

    void Analyze();
    void Separate();
    void MeasureStrips(float dt);
    void MeasureSpectrum(float dt);
    void MeasureNotes();
    void TrackNotes(const std::vector<Note>& heard);
    int  BinOf(float hz) const;
    /** How strong `bins` is between two pitches. */
    float Energy(const Bins& bins, float low_hz, float high_hz) const;

    int   sample_rate = 48000;
    int   thin = 1;       /**< so many samples become one */
    int   thin_count = 0;
    std::complex<float> thin_sum;

    std::vector<std::complex<float>> samples; /**< left + i right */
    std::array<Bins, kPast> past{};
    int   past_at = 0;
    Bins  mags{};
    Bins  drums{};
    Bins  tones{};
    Bins  rest{};         /**< neither: breath, a gliding voice */
    Bins  alike{};        /**< left and right: together, against */
    Bins  power{};
    float width = 0.0f;   /**< 0 for a mono song */
    float reference = 0.0f; /**< the loudest of the last while */
    std::array<Strip, kChannels> strips;

    std::array<float, kSemitones> chroma{};
    float chroma_peak = 0.0f;
    Sound sound;
};

#endif
