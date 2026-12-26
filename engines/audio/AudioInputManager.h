// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef AUDIOINPUTMANAGER_H
#define AUDIOINPUTMANAGER_H

#include <QByteArray>
#include <QMutex>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

class QProcess;

/** Listens to one audio device and works out how loud each range of notes is. Everything but
 *  FeedPCM16 and SetSampleRate runs on the UI thread. */
class AudioInputManager : public QObject
{
    Q_OBJECT
public:
    static constexpr int kBands = 16;
    static constexpr int kFftSize = 512;
    static constexpr int kChromaBins = 12;

    /** A note that sounds: `mean` is its place in the octave, 0..12 from C. */
    struct NotePeak
    {
        float mean = 0.0f;
        float amp = 0.0f;
    };

    struct FrequencyRange
    {
        float low = 0.0f;
        float high = 0.0f;
    };

    static AudioInputManager* instance();

    /** Looks them up again. */
    QStringList listInputDevices();
    /** An entry of that list; goes on listening there when it was running. */
    void setDeviceByIndex(int index);

    void start();
    void stop();
    bool isRunning() const { return running; }

    void setGain(float gain);
    void setSmoothing(float smoothing);

    void setEqGain(int band_index, float gain);
    float getEqGain(int band_index) const;
    void resetEq();

    /** What the bands cover together, and one of them. */
    FrequencyRange getRange() const;
    FrequencyRange getBandRange(int band_index) const;

    /** All 0..1. */
    std::vector<float> getBands() const;
    std::vector<float> getSpectrum(int columns) const;
    float getOnsetLevel() const;
    float getBandOnsetLevel(float low_hz, float high_hz) const;
    float getBandTransientEnergyHz(float low_hz, float high_hz) const;
    float getBandSlowEnergyHz(float low_hz, float high_hz) const;

    /** Loudest first. */
    std::vector<NotePeak> getActiveNotes() const;
    float getNoteEnergyInHz(float low_hz, float high_hz) const;
    float getDominantNoteHue01() const;
    float getNoteDrive01() const;

    /** From the capture: one channel. */
    void FeedPCM16(const int16_t* samples, int count);
    void SetSampleRate(int rate);

signals:
    void LevelUpdated(float level);

private:
    static constexpr int kMaxNotePeaks = 8;
    static constexpr int kSpectrumBins = 256;
    static constexpr int kMags = kFftSize / 2;

    typedef std::array<float, kBands> Bands;
    typedef std::array<float, kMags> Mags;

    /** All that is worked out from the sound; a new one is silence. */
    struct Analysis
    {
        Analysis();

        float level = 0.0f;
        float level_peak;
        float level_floor;

        std::vector<float> samples;
        Mags  mags{};
        Bands bands{};
        Bands frame{};     /**< before smoothing */
        Bands slow{};
        Bands flux{};
        Bands transient{};
        Bands peak;
        Bands noise_floor{};
        Bands activity_peak;

        std::array<float, kSpectrumBins> spectrum{};
        std::array<float, kSpectrumBins> spectrum_peak{};

        float onset = 0.0f;
        float onset_mean = 0.08f;

        std::array<float, kChromaBins> chroma{};
        float chroma_peak = 0.05f;
        std::vector<NotePeak> notes;
        float note_drive = 0.0f;
        float note_hue = 0.0f;
    };

    AudioInputManager();

    FrequencyRange RangeLocked() const;
    void AddLevelLocked(double rms);
    void AnalyzeLocked();
    void AnalyzeBandsLocked(const Mags& mags);
    void AnalyzeSpectrumLocked(const Mags& mags);
    void AnalyzeOnsetLocked(const Mags& mags);
    void AnalyzeNotesLocked(const Mags& mags);
    void TrackNotesLocked(const std::vector<NotePeak>& heard);
    /** How loud `values` is in a range, less what spills over from beside it, with the notes there. */
    float BandMeasureLocked(const Bands& values, float low_hz, float high_hz) const;
    float NoteEnergyLocked(float low_hz, float high_hz) const;

    struct Device
    {
        QString id;
        bool loopback = false; /**< what an output plays */
    };
    void StartCapture(const Device& device);
    void StopCapture();

    QTimer level_timer;
    std::vector<Device> devices;
    int selected_index = -1;
    bool running = false;

    /* The capture thread writes, the UI thread reads. */
    mutable QMutex mutex;
    int   sample_rate = 48000;
    float gain = 1.0f;
    float smoothing = 0.8f;
    Bands eq_gain;
    Analysis now;

#ifdef _WIN32
    class WasapiCapturer;
    std::shared_ptr<WasapiCapturer> capturer;
#elif defined(__linux__)
    /* "parec" streams a PulseAudio or PipeWire source as 16-bit mono. */
    QProcess* parec = nullptr;
    QByteArray parec_pending;
    void readParec();
#endif
};

#endif
