#ifndef AUDIOSYSTEM_H
#define AUDIOSYSTEM_H

#include "miniaudio.h"
#include "dj_fft.h"
#include "IAudioListener.h"
#include "RecordingSession.h"
#include "AnalysisFreshness.h"
#include "AudioDownmix.h"
#include "LoadedMediaView.h"
#include "TransportSequence.h"
#include <atomic>
#include <mutex>
#include <algorithm>
#include <vector>
#include <array>
#include <string>
#include <map>
#include <cstring>
#include <complex>
#include <cstdint>

#define AUDIO_FILE_PATH_BUFFER_SIZE 256

// Threading contract (H1)
// ---------------------------------------------------------------------------
// The miniaudio capture/playback devices run data_callback_member on their own
// threads, concurrently with the main thread, so every member it touches is either
// atomic, guarded by one of the mutexes below, or handed over through a bounded
// ring buffer. The data callback:
//   * never allocates (the FFT rings are fixed-capacity and preallocated),
//   * never blocks on a mutex the main thread can hold across a frame
//     (every lock it takes is a try_lock; on contention the block is skipped),
//   * never reads `device`, the live decoder slot, or `m_listeners` unsynchronised
//     (capture parameters are cached in atomics at device start, the decoder slots
//     are guarded by m_decoderMutex, the transport word is one atomic, listeners
//     live in a fixed array of atomic slots).
//   * applies end-of-file with a compare-exchange on the transport word it captured
//     before the read. A test may install a barrier function pointer. It is null
//     unless a test sets it, and it is called only after the decoder lock is released.
// Teardown order (see Shutdown): set m_shuttingDown -> stop the devices (miniaudio
// joins the device threads) -> uninit the decoder -> uninit the context.
//
// Consequences for callers:
//   * IAudioListener::onAudioData runs on the audio device thread, so an
//     implementation must not block or allocate; it may be called again immediately.
//   * A listener must stay alive and registered until the device that calls it is
//     stopped: UnregisterListener() only clears the slot, it does not wait for a
//     callback that is already running. AudioSystem::Shutdown() does wait (it
//     uninit'ed the devices), so unregistering (or letting the listener die) before
//     Shutdown() is only safe if nothing can be playing.
// ---------------------------------------------------------------------------

class AudioSystem {
public:
    enum class AudioSource {
        Microphone = 0,
        AudioFile = 2 // Value 1 is reserved
    };

    // Which transport button is active, read from the single transport word. The
    // audio callback stores Stopped when
    // a file reaches the end only if no newer play, pause, stop, seek, or load landed
    // after it captured the transport word. The numeric values match TransportPhase.
    enum class TransportState {
        Stopped = 0,
        Playing,
        Paused
    };

    static_assert(static_cast<uint32_t>(TransportState::Stopped) == static_cast<uint32_t>(TransportPhase::Stopped), "transport phases diverged");
    static_assert(static_cast<uint32_t>(TransportState::Playing) == static_cast<uint32_t>(TransportPhase::Playing), "transport phases diverged");
    static_assert(static_cast<uint32_t>(TransportState::Paused) == static_cast<uint32_t>(TransportPhase::Paused), "transport phases diverged");

    static const int FFT_SIZE = 1024;

    // Frequency band definitions for FFT analysis
    // Based on a 48000 Hz sample rate and FFT_SIZE of 1024
    // Each FFT bin represents (48000 / 1024) = 46.875 Hz
    static const int BASS_BINS_END = 5;      // ~234 Hz
    static const int LOW_MIDS_BINS_END = 42; // ~1968 Hz
    static const int HIGH_MIDS_BINS_END = 170; // ~7968 Hz
    static const int HIGHS_BINS_END = 426;   // ~19968 Hz

    // Audio band contract (owner-approved): src/AudioSystem.cpp publishes iAudioBands
    // (raw, normalised, clamped, per frame) and iAudioBandsAtt (the same values through a
    // snap-attack / 250 ms-decay envelope).
    //   .x = bass   mean of the band's bins, DC bin 0 excluded (the mic path has no DC
    //               blocking, so an offset would sit in bin 0 and inflate .x/.w forever)
    //   .y = mids   mean over BASS_BINS_END..HIGH_MIDS_BINS_END (165 bins), i.e. the old
    //               low_mids + high_mids merged *bin-weighted*, not their average
    //   .z = treble mean over HIGH_MIDS_BINS_END..HIGHS_BINS_END (256 bins) - the old .w
    //   .w = overall = (x + y + z) / 3 of the normalised components
    //        Deliberately NOT the mean over all bins: the bins split 5 / 165 / 256, so a
    //        bin-weighted overall mean is ~60 % treble by construction and would quietly
    //        re-introduce exactly the bug this contract fixes.
    static constexpr float BAND_REFERENCE = 32.0f;      // measured band peak -> normalisation reference
    static constexpr float BAND_NORM = 1.0f / BAND_REFERENCE;
    static constexpr float TAU_DECAY = 0.250f;          // seconds; envelope decay time constant
    static constexpr float ENVELOPE_MIN_DT = 0.004f;    // clamp for the per-frame dt handed to the envelope
    static constexpr float ENVELOPE_MAX_DT = 0.100f;

    AudioSystem();
    ~AudioSystem();

    // Initialization and Shutdown
    bool Initialize();
    void Shutdown();

    // Device Enumeration and Control
    void EnumerateCaptureDevices();
    bool InitializeAndStartSelectedCaptureDevice();
    void StopActiveDevice();
    void LoadWavFile(const char* filePath);
    // Reads frameCount frames. Pads a short read with silence. Returns frameCount, or 0
    // without writing when no file is loaded or the decoder is not expectedRate/expectedChannels.
    ma_uint64 ReadOfflineAudio(float* pOutput, ma_uint32 frameCount, ma_uint32 expectedRate, ma_uint32 expectedChannels);

    // Realtime file recording. Opens a second decoder at the current playback cursor so
    // the speakers keep reading the playback decoder. Each saved frame then pulls exactly
    // the samples that belong to that frame. The device callback does not feed the
    // recorder or the FFT while this is active.
    bool BeginRecordPull();
    void EndRecordPull();
    bool IsRecordPullActive() const;
    // Reads frameCount frames at the frozen rate and channel count. A short read is
    // padded with silence. Returns frameCount, or 0 without writing when no pull is
    // active or the decoder shape is not the expected one.
    ma_uint64 ReadRecordPull(float* pOutput, ma_uint32 frameCount, ma_uint32 expectedRate, ma_uint32 expectedChannels);

    // Audio Processing (called from main thread). frameDeltaSeconds is the frame time the
    // main loop already computed; the envelope is advanced with it rather than measuring
    // its own interval (see the band contract above).
    void ProcessAudio(float frameDeltaSeconds);

    // Listener Registration
    void RegisterListener(IAudioListener* listener);
    void UnregisterListener(IAudioListener* listener);

    // Getters
    float GetCurrentAmplitude() const;
    bool IsCaptureDeviceInitialized() const;
    bool IsAudioFileLoaded() const;
    const std::vector<const char*>& GetCaptureDeviceGUINames() const;
    int GetSelectedCaptureDeviceIndex() const;
    bool WereDevicesEnumerated() const;
    bool IsAudioLinkEnabled() const;
    AudioSource GetCurrentAudioSource() const;
    char* GetAudioFilePathBuffer();
    const std::string& GetLastError() const;
    float GetPlaybackProgress();
    float GetPlaybackDuration() const;
    const std::vector<float>& GetFFTData() const;
    // iAudioBands: normalised 0..1, clamped, per frame, no smoothing.
    const std::array<float, 4>& GetAudioBands() const;
    // iAudioBandsAtt: the same components through a snap-attack / TAU_DECAY-decay envelope.
    const std::array<float, 4>& GetAudioBandsAtt() const;
    ma_uint32 GetCurrentInputSampleRate() const;
    ma_uint32 GetCurrentInputChannels() const;
    // Rate and channels of the source that is actually open. Both are 0 when the
    // microphone has not been started or no file is loaded. Unlike the getters above,
    // this does not invent a 48000 Hz mono default.
    void ReadConcreteInputFormat(int& sampleRate, int& channels) const;
    // The open file's rate and channel count, ignoring the live source selector.
    bool ReadLoadedFileFormat(int& sampleRate, int& channels) const;
    uint64_t FileGeneration() const { return m_fileGeneration; }
    uint64_t DeviceGeneration() const { return m_deviceGeneration; }
    // Bumped when the loaded file, the source, or the chosen capture device changes.
    // The spectrum widget drops its bar history when this changes.
    uint64_t VisualGeneration() const { return m_visualGeneration; }
    LoadedMediaView GetLoadedMedia() const;
    const std::vector<const char*>& GetCaptureDeviceSelectableLabels() const;
    // While the session is active, source, file, and capture-device changes are refused.
    void SetRecordingSession(RecordingSession* session) { m_recordingSession = session; }

    // Setters
    void SetSelectedCaptureDeviceIndex(int index);
    void SetAudioLinkEnabled(bool enabled);
    void SetCurrentAudioSource(AudioSource source);
    void SetAudioFilePath(const char* filePath);
    void SetAmplitudeScale(float scale);
    void SetPlaybackProgress(float progress);
    // One seek to an exact PCM frame. Same decoder lock as SetPlaybackProgress.
    // The recording clock uses this once at the start of an offline take.
    void SeekToPcmFrame(ma_uint64 frameIndex);
    void Play();
    void Pause();
    void Stop();
    TransportState GetTransportState() const;

    // Test seams. Production never calls these. They do not open a device.
    void SetSourceForTest(AudioSource source);
    void PushFileSamplesForTest(const float* interleaved, size_t frames, size_t channels);
    void PushMicSamplesForTest(const float* interleaved, size_t frames, size_t channels);
    bool CopyLatestFileWindowForTest(float* dst, size_t count);
    bool CopyLatestMicWindowForTest(float* dst, size_t count);
    // Default is the real miniaudio device. A test installs these and never starts one.
    void SetPlaybackStartOverrideForTest(bool (*fn)(void*), void* ctx);
    void SetCaptureOpenOverrideForTest(bool (*fn)(int index, uint64_t idHash, void*), void* ctx);
    void SetTransportEofBarrierForTest(void (*fn)(void*), void* ctx);
    void RunPlaybackCallbackForTest(void* output, const void* input, ma_uint32 frames);
    void InstallCaptureListForTest(const std::vector<std::string>& names, const std::vector<uint64_t>& idHashes);

    // Graphic EQ. Off leaves the signal untouched. On, the curve is applied to file
    // playback (speakers and recording) and to the samples that feed the spectrum,
    // amplitude, and shader bands. Mic input is included when that source is active.
    static constexpr float kEqualizerMinDb = -12.0f;
    static constexpr float kEqualizerMaxDb = 12.0f;
    struct EqualizerBand {
        float hz;
        const char* label;
    };
    static constexpr int kEqualizerBandCount = 10;
    static constexpr EqualizerBand kEqualizerBands[kEqualizerBandCount] = {
        {70.0f, "70"},
        {180.0f, "180"},
        {320.0f, "320"},
        {600.0f, "600"},
        {1000.0f, "1k"},
        {3000.0f, "3k"},
        {6000.0f, "6k"},
        {12000.0f, "12k"},
        {14000.0f, "14k"},
        {16000.0f, "16k"},
    };
    void SetEqualizerEnabled(bool enabled);
    bool IsEqualizerEnabled() const;
    void SetEqualizerPreampDb(float db);
    float GetEqualizerPreampDb() const;
    void SetEqualizerBandDb(int band, float db);
    float GetEqualizerBandDb(int band) const;
    void ResetEqualizer();

    // Error Handling
    void ClearLastError();
    void AppendToErrorLog(const std::string& message);

private:
    // Fixed-capacity, preallocated sample ring for the FFT feed (P4).
    // The audio callback produces samples into it; the main thread only ever reads back
    // the newest FFT_SIZE of them, which is exactly what the old code did - except that
    // the old buffers were unbounded std::vectors that grew ~17k samples/s while a source
    // was live and were memmoved on every ProcessAudio() call.
    //
    // Invariants: m_count <= CAPACITY, and the valid samples are the m_count samples that
    // end just before m_head (m_head is the next write position, i.e. the window is
    //                    [m_head - m_count, m_head)  modulo CAPACITY).
    // A push that does not fit drops the oldest samples from the front of that window:
    // they can never be read back again, so nothing has to be moved and the write
    // position is only ever advanced. m_count saturates at CAPACITY.
    //
    // Every method requires the caller to hold m_bufferMutex.
    struct SampleRing {
        static constexpr size_t CAPACITY = 4 * static_cast<size_t>(FFT_SIZE);

        SampleRing() : m_data(CAPACITY, 0.0f), m_head(0), m_count(0), m_produced(0) {}

        // Producer: append `count` already-mono samples. Callers hold m_bufferMutex.
        void pushRaw(const float* src, size_t count) {
            if (src == nullptr || count == 0) return;
            if (count >= CAPACITY) {
                // Only the newest CAPACITY samples can ever be observed.
                src += count - CAPACITY;
                count = CAPACITY;
                m_head = 0;
                m_count = 0;
            } else if (m_count + count > CAPACITY) {
                // Drop the oldest samples by shrinking the window; the write position is
                // deliberately left alone (moving it back would overwrite the newest
                // samples instead of the oldest).
                m_count = CAPACITY - count;
            }
            const size_t first = std::min(count, CAPACITY - m_head);
            std::memcpy(&m_data[m_head], src, first * sizeof(float));
            if (count > first) std::memcpy(&m_data[0], src + first, (count - first) * sizeof(float));
            m_head = (m_head + count) % CAPACITY;
            m_count += count;
            m_produced += count;
        }

        // One mono sample per frame, written straight into the ring (no temporary buffer,
        // so the audio callback can call it). Mono is the sample. Two or more channels
        // average the first two, using stride = channels. Later channels are ignored.
        // Stereo is the same expression the file path used to apply with a hard-coded stride of 2.
        void pushDownmix(const float* interleaved, size_t frames, int channels) {
            if (interleaved == nullptr || frames == 0 || channels <= 0) return;
            if (frames > CAPACITY) {
                interleaved += (frames - CAPACITY) * static_cast<size_t>(channels);
                frames = CAPACITY;
            }
            for (size_t i = 0; i < frames; ++i) {
                m_data[m_head] = DownmixFrame(interleaved + i * static_cast<size_t>(channels), channels);
                if (++m_head == CAPACITY) m_head = 0;
                if (m_count < CAPACITY) ++m_count;
            }
            m_produced += frames;
        }

        // Consumer: copy the newest min(count, size()) samples, oldest first.
        // (ProcessAudio() calls this with FFT_SIZE after checking size() >= FFT_SIZE.)
        void copyLatest(float* out, size_t count) const {
            count = std::min(count, m_count);
            const size_t start = (m_head + CAPACITY - count) % CAPACITY;
            const size_t first = std::min(count, CAPACITY - start);
            std::memcpy(out, &m_data[start], first * sizeof(float));
            if (count > first) std::memcpy(out + first, &m_data[0], (count - first) * sizeof(float));
        }

        size_t size() const { return m_count; }
        // Frames accepted since construction. clear() does not reset it: a stop is not
        // a new analysis, and ProcessAudio uses a change here as "new samples arrived".
        uint64_t produced() const { return m_produced; }
        void clear() {
            m_head = 0;
            m_count = 0;
        }

    private:
        std::vector<float> m_data; // preallocated in the constructor, never resized
        size_t m_head;             // next write position
        size_t m_count;            // valid samples (saturates at CAPACITY)
        uint64_t m_produced;       // touched only while m_bufferMutex is held
    };

    // Listeners are called from the audio thread, so they live in a fixed array of
    // atomic slots instead of a std::vector that could be reallocated underneath it.
    static constexpr size_t MAX_LISTENERS = 8;

    // Miniaudio core components
    ma_context miniaudioContext;
    ma_device device;
    ma_device m_playbackDevice; // For audio file playback
    ma_device_config deviceConfig;
    // Two decoder objects at fixed addresses. The resampler inside ma_decoder points
    // into its own struct, so the live decoder is never moved or copied. The idle
    // slot is opened first. Only a validated file replaces the live slot, under
    // m_decoderMutex. m_slotLive / m_liveSlot are written on the main thread under
    // that lock and read by the callback under the same lock.
    ma_decoder m_decoderSlot[2];
    bool m_slotLive[2];
    int m_liveSlot;
    ma_decoder m_recordDecoder; // main thread only; live while m_recordPullActive
    std::atomic<bool> m_recordPullActive;
    std::string m_loadedFilePath; // path actually opened by LoadWavFile, main thread only

    // State flags (touched from the audio thread -> atomic)
    bool contextInitialized;                  // main thread only
    std::atomic<bool> miniaudioDeviceInitialized;
    bool m_playbackDeviceInitialized;         // main thread only
    bool captureDevicesEnumerated;            // main thread only
    std::atomic<bool> audioFileLoaded;
    bool enableAudioShaderLink;               // main thread only
    // The only transport state. Sequence in the high bits, TransportPhase in the low
    // byte. The callback and the main thread both update it with compare-exchange.
    // There is deliberately no separate playing flag: a mirror written after the
    // end-of-file exchange could overwrite a Play that landed in between.
    std::atomic<uint64_t> m_transportWord;
    std::atomic<bool> m_shuttingDown;

    // Audio data and properties
    std::atomic<float> currentAudioAmplitude;
    std::atomic<float> m_amplitudeScale;
    std::atomic<ma_uint64> m_playbackCursorFrames; // mirrors the decoder cursor for the UI
    char audioFilePathInputBuffer[AUDIO_FILE_PATH_BUFFER_SIZE]; // main thread only

    // Capture parameters cached at device start so the audio thread never reads `device`
    // (which ma_device_init/ma_device_uninit rewrite from the main thread).
    std::atomic<ma_uint32> m_captureChannels;
    std::atomic<ma_uint32> m_captureSampleRate;
    // Frame size of the started playback device, used to silence an output block without
    // touching the decoder (which may be mid reload).
    std::atomic<ma_uint32> m_playbackBytesPerFrame;

    // Guards the live decoder slot. Never taken with a blocking lock by the audio thread.
    std::mutex m_decoderMutex;
    // Guards the two FFT sample rings below. Short critical sections on both sides.
    std::mutex m_bufferMutex;

    // FFT related members
    SampleRing m_mic_fft_buffer;  // ring buffer for microphone FFT analysis
    SampleRing m_file_fft_buffer; // ring buffer for audio file FFT analysis
    std::vector<std::complex<float>> m_fft_input; // main thread only
    std::vector<float> m_fftData;                 // main thread only
    std::array<float, 4> m_audioBands;            // main thread only, normalised 0..1 (raw)
    std::array<float, 4> m_audioBandsAtt;         // main thread only, enveloped 0..1
    // Main thread only. Decides whether ProcessAudio analyses, holds, or goes quiet.
    FreshnessClock m_freshness;
    // Bumped on pause, stop, end of file, mic stop, source switch, and a successful
    // load. The callback may fetch_add it. ProcessAudio only loads it.
    std::atomic<uint64_t> m_analysisStopGeneration;

    // Capture device information
    std::vector<ma_device_info> miniaudioAvailableCaptureDevicesInfo; // main thread only
    std::vector<std::string>    miniaudioCaptureDevice_StdString_Names; // display text, no "##"
    std::vector<const char*>    miniaudioCaptureDevice_CString_Names;   // main thread only
    std::vector<std::string>    miniaudioCaptureDevice_SelectableLabels; // "name##index"
    std::vector<const char*>    miniaudioCaptureDevice_SelectableCStrings;
    std::vector<uint64_t>       m_captureDeviceIdHashes;
    int selectedActualCaptureDeviceIndex;                              // main thread only
    std::atomic<AudioSource> currentAudioSource;
    // Bumped when the opened file or the capture device actually changes. A refused
    // mid-take call leaves the value alone. Main thread only.
    uint64_t m_fileGeneration = 0;
    uint64_t m_deviceGeneration = 0;
    uint64_t m_visualGeneration = 0;
    RecordingSession* m_recordingSession = nullptr;
    // Set when a test override accepted the start. Never means ma_device_init ran.
    bool m_playbackUsingOverride = false;
    bool m_captureUsingOverride = false;

    // Audio file playback data (main thread only)
    std::vector<float> audioFileSamples;
    ma_uint64 audioFileTotalFrameCount;
    ma_uint64 audioFileCurrentFrame;
    ma_uint32 audioFileChannels;
    ma_uint32 audioFileSampleRate;

    // Error logging (main thread only)
    std::string lastErrorLog;

    // Listeners for audio data (atomic slots: read from the audio thread)
    std::array<std::atomic<IAudioListener*>, MAX_LISTENERS> m_listeners;

    // Callback
    static void data_callback_static(ma_device* pDevice, void* pOutput, const void* pInput, ma_uint32 frameCount);
    void data_callback_member(void* pOutput, const void* pInput, ma_uint32 frameCount);

    // Private helpers
    bool InitializeAndStartPlaybackDevice();
    void StopPlaybackDevice();
    // Hand one captured / decoded block to its FFT ring. The microphone path and the
    // playback callback use try_lock. A main-thread record pull may block.
    void pushMicFftSamples(const float* pSamples, size_t frameCount, size_t channels);
    void pushFileFftSamples(const float* pSamples, size_t frameCount, size_t channels, bool block);
    // True when a live take refuses this change. The previous device, file, or source stays.
    bool refuseRecordingChange(RecordingSession::ChangeKind kind);
    void PublishTransportState(TransportState state);
    void noteSourceStopped();
    void noteVisualChange();
    void clearSampleRings();
    void publishCaptureEntries(const std::vector<std::string>& names, const std::vector<uint64_t>& idHashes);
    void logOneError(const std::string& message);
    int idleDecoderSlot() const;
    ma_decoder& LiveDecoder();
    using PlaybackStartFn = bool (*)(void*);
    using CaptureOpenFn = bool (*)(int, uint64_t, void*);
    using EofBarrierFn = void (*)(void*);
    std::atomic<PlaybackStartFn> m_playbackStartOverride;
    std::atomic<void*> m_playbackStartOverrideCtx;
    std::atomic<CaptureOpenFn> m_captureOpenOverride;
    std::atomic<void*> m_captureOpenOverrideCtx;
    std::atomic<EofBarrierFn> m_eofBarrier;
    std::atomic<void*> m_eofBarrierCtx;

    // Cascaded peaking filters. m_callbackEq is audio-thread only. m_mainEq is main-thread
    // only (offline read and the record pull, which run while the playback callback is live).
    struct GraphicEq {
        static constexpr int kMaxChannels = 8;
        struct Coeff {
            float b0, b1, b2, a1, a2;
        };
        Coeff coeff[kEqualizerBandCount];
        float z1[kEqualizerBandCount][kMaxChannels];
        float z2[kEqualizerBandCount][kMaxChannels];
        float preamp;
        ma_uint32 sampleRate;
        uint32_t revision;
        int channels;
        void clear();
        void configure(ma_uint32 rate, int channelCount, uint32_t paramRevision, const float* bandDb, float preampDb, bool resetHistory);
        void process(float* interleaved, ma_uint32 frames, int channelCount);
    };
    GraphicEq m_callbackEq;
    GraphicEq m_mainEq;
    std::atomic<bool> m_eqEnabled;
    std::atomic<uint32_t> m_eqRevision;
    std::atomic<float> m_eqPreampDb;
    std::array<std::atomic<float>, kEqualizerBandCount> m_eqBandDb;
    std::vector<float> m_micEqScratch; // audio thread only; filled in the constructor
    void applyEqualizer(GraphicEq& eq, float* samples, ma_uint32 frames, int channels, ma_uint32 sampleRate);
};

#endif // AUDIOSYSTEM_H