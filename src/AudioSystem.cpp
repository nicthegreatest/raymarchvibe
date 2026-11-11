#define MINIAUDIO_IMPLEMENTATION
#include "AudioSystem.h"
#include "CaptureDeviceList.h"
#include "IAudioListener.h"
#include <iostream>
#include <string>
#include <vector>
#include <cstring>
#include <cmath>
#include <algorithm>

// --- Constructor ---
AudioSystem::AudioSystem() {
    strncpy(audioFilePathInputBuffer, "audio/example.wav", AUDIO_FILE_PATH_BUFFER_SIZE - 1);
    audioFilePathInputBuffer[AUDIO_FILE_PATH_BUFFER_SIZE - 1] = '\0';
    contextInitialized = false;
    miniaudioDeviceInitialized = false;
    m_playbackDeviceInitialized = false;
    captureDevicesEnumerated = false;
    audioFileLoaded = false;
    currentAudioAmplitude = 0.0f;
    selectedActualCaptureDeviceIndex = 0;
    currentAudioSource = AudioSource::Microphone;
    enableAudioShaderLink = false;
    m_amplitudeScale = 1.0f;
    m_eqEnabled = false;
    m_eqRevision = 0;
    m_eqPreampDb = 0.0f;
    for (auto& band : m_eqBandDb) band.store(0.0f, std::memory_order_relaxed);
    m_callbackEq.clear();
    m_mainEq.clear();
    m_micEqScratch.assign(16384, 0.0f);
    m_shuttingDown = false;
    m_playbackCursorFrames = 0;
    m_recordPullActive = false;
    m_captureChannels = 0;
    m_captureSampleRate = 0;
    m_playbackBytesPerFrame = 0;
    std::memset(m_decoderSlot, 0, sizeof(m_decoderSlot));
    m_slotLive[0] = false;
    m_slotLive[1] = false;
    m_liveSlot = 0;
    m_transportWord.store(PackTransport(0, TransportPhase::Stopped), std::memory_order_relaxed);
    m_analysisStopGeneration.store(0, std::memory_order_relaxed);
    m_freshness = FreshnessClock{};
    m_playbackStartOverride.store(nullptr, std::memory_order_relaxed);
    m_playbackStartOverrideCtx.store(nullptr, std::memory_order_relaxed);
    m_captureOpenOverride.store(nullptr, std::memory_order_relaxed);
    m_captureOpenOverrideCtx.store(nullptr, std::memory_order_relaxed);
    m_eofBarrier.store(nullptr, std::memory_order_relaxed);
    m_eofBarrierCtx.store(nullptr, std::memory_order_relaxed);
    for (auto& slot : m_listeners) slot.store(nullptr, std::memory_order_relaxed);

    m_fft_input.resize(FFT_SIZE);
    m_fftData.resize(FFT_SIZE / 2, 0.0f);
    m_audioBands.fill(0.0f);
    m_audioBandsAtt.fill(0.0f);
    // The FFT rings (m_mic_fft_buffer / m_file_fft_buffer) preallocate themselves.
}

// --- Destructor ---
AudioSystem::~AudioSystem() {
    Shutdown();
}

// --- Public Methods ---
bool AudioSystem::Initialize() {
    if (ma_context_init(NULL, 0, NULL, &miniaudioContext) != MA_SUCCESS) {
        AppendToErrorLog("AUDIO ERROR: Failed to initialize Miniaudio context.");
        contextInitialized = false;
        return false;
    }
    contextInitialized = true;
    m_shuttingDown.store(false, std::memory_order_release);
    EnumerateCaptureDevices();
    return true;
}

void AudioSystem::Shutdown() {
    // Teardown order (H1/M3), and it matters:
    //  1. tell the audio callback to stop touching shared state,
    //  2. stop both devices - ma_device_uninit() waits for the device thread, so no
    //     callback is running once it returns,
    //  3. only then destroy the decoder that callback was reading from
    //     (previously Shutdown() leaked it and LoadWavFile() uninit'ed it underneath a
    //     live callback),
    //  4. finally the miniaudio context.
    m_shuttingDown.store(true, std::memory_order_release);
    EndRecordPull();
    StopActiveDevice();
    {
        std::lock_guard<std::mutex> decoderLock(m_decoderMutex);
        for (int slot = 0; slot < 2; ++slot) {
            if (!m_slotLive[slot]) continue;
            ma_decoder_uninit(&m_decoderSlot[slot]);
            m_slotLive[slot] = false;
        }
        audioFileLoaded.store(false, std::memory_order_relaxed);
        m_transportWord.store(PackTransport(TransportSequenceOf(m_transportWord.load(std::memory_order_relaxed)) + 1u, TransportPhase::Stopped), std::memory_order_relaxed);
        m_playbackCursorFrames.store(0, std::memory_order_relaxed);
        m_loadedFilePath.clear();
    }
    if (contextInitialized) {
        ma_context_uninit(&miniaudioContext);
        contextInitialized = false;
        std::cout << "Miniaudio context uninitialized." << std::endl;
    }
}

void AudioSystem::EnumerateCaptureDevices() {
    if (!contextInitialized) return;

    ma_device_info* pPlaybackDeviceInfos;
    ma_uint32 playbackDeviceCount;
    ma_device_info* pCaptureDeviceInfos;
    ma_uint32 captureDeviceCount;

    if (ma_context_get_devices(&miniaudioContext, &pPlaybackDeviceInfos, &playbackDeviceCount, &pCaptureDeviceInfos, &captureDeviceCount) != MA_SUCCESS) {
        return;
    }

    miniaudioAvailableCaptureDevicesInfo.assign(pCaptureDeviceInfos, pCaptureDeviceInfos + captureDeviceCount);
    std::vector<std::string> names;
    std::vector<uint64_t> hashes;
    names.reserve(miniaudioAvailableCaptureDevicesInfo.size());
    hashes.reserve(miniaudioAvailableCaptureDevicesInfo.size());
    for (const auto& dev : miniaudioAvailableCaptureDevicesInfo) {
        names.push_back(dev.name);
        hashes.push_back(HashDeviceId(&dev.id, sizeof(dev.id)));
    }
    publishCaptureEntries(names, hashes);

    if (captureDeviceCount > 0) {
        selectedActualCaptureDeviceIndex = 0;
        for(ma_uint32 i = 0; i < captureDeviceCount; ++i) {
            if(pCaptureDeviceInfos[i].isDefault) {
                selectedActualCaptureDeviceIndex = i;
                break;
            }
        }
    } else {
        selectedActualCaptureDeviceIndex = -1;
    }
    captureDevicesEnumerated = true;
}

bool AudioSystem::InitializeAndStartSelectedCaptureDevice() {
    if (refuseRecordingChange(RecordingSession::ChangeKind::Device)) return false;
    CaptureOpenFn openOverride = m_captureOpenOverride.load(std::memory_order_acquire);
    if (openOverride != nullptr) {
        if (!captureDevicesEnumerated || selectedActualCaptureDeviceIndex < 0) return false;
        if (selectedActualCaptureDeviceIndex >= (int)m_captureDeviceIdHashes.size()) return false;
        if (miniaudioDeviceInitialized.load(std::memory_order_relaxed)) {
            ma_device_uninit(&device);
            miniaudioDeviceInitialized.store(false, std::memory_order_release);
        }
        if (m_captureUsingOverride) {
            m_captureUsingOverride = false;
            noteSourceStopped();
        }
        ++m_deviceGeneration;
        noteVisualChange();
        const uint64_t idHash = m_captureDeviceIdHashes[static_cast<size_t>(selectedActualCaptureDeviceIndex)];
        const bool opened = openOverride(selectedActualCaptureDeviceIndex, idHash, m_captureOpenOverrideCtx.load(std::memory_order_acquire));
        m_captureUsingOverride = opened;
        return opened;
    }
    if (!contextInitialized || !captureDevicesEnumerated || selectedActualCaptureDeviceIndex < 0) return false;
    if (miniaudioDeviceInitialized) StopActiveDevice();
    // The running device is about to be replaced, including when the new open fails.
    ++m_deviceGeneration;
    noteVisualChange();

    deviceConfig = ma_device_config_init(ma_device_type_capture);
    deviceConfig.capture.format   = ma_format_f32;
    deviceConfig.capture.channels = 1;
    deviceConfig.sampleRate       = 48000;
    deviceConfig.dataCallback     = data_callback_static;
    deviceConfig.pUserData        = this;
    deviceConfig.capture.pDeviceID = &miniaudioAvailableCaptureDevicesInfo[selectedActualCaptureDeviceIndex].id;

    if (ma_device_init(&miniaudioContext, &deviceConfig, &device) != MA_SUCCESS) return false;
    // Publish the capture parameters before the device can call back into us: the audio
    // thread reads these atomics instead of `device`, which the main thread rewrites here
    // and in ma_device_uninit().
    m_captureChannels.store(device.capture.channels, std::memory_order_relaxed);
    m_captureSampleRate.store(device.sampleRate, std::memory_order_relaxed);
    if (ma_device_start(&device) != MA_SUCCESS) {
        ma_device_uninit(&device);
        return false;
    }
    miniaudioDeviceInitialized.store(true, std::memory_order_release);
    return true;
}

void AudioSystem::StopActiveDevice() {
    const bool captureWasRunning = miniaudioDeviceInitialized.load(std::memory_order_relaxed) || m_captureUsingOverride;
    if (miniaudioDeviceInitialized.load(std::memory_order_relaxed)) {
        ma_device_uninit(&device);
        miniaudioDeviceInitialized.store(false, std::memory_order_release);
    }
    m_captureUsingOverride = false;
    StopPlaybackDevice();
    currentAudioAmplitude.store(0.0f, std::memory_order_relaxed);
    // A playback-device restart calls this too. Only a capture device that was
    // actually running counts as the microphone stopping.
    if (captureWasRunning) noteSourceStopped();
}

// Stops only the playback device. LoadWavFile() needs this: the playback callback reads
// the decoder, so it must be gone before the decoder is uninit'ed/re-initialised (M3),
// and stopping the capture device at the same time would kill a live microphone.
void AudioSystem::StopPlaybackDevice() {
    if (m_playbackDeviceInitialized) {
        ma_device_uninit(&m_playbackDevice);
        m_playbackDeviceInitialized = false;
    }
    // An override never called ma_device_init, so there is nothing to uninit.
    m_playbackUsingOverride = false;
}

void AudioSystem::LoadWavFile(const char* filePath) {
    if (refuseRecordingChange(RecordingSession::ChangeKind::File)) return;

    // Open the new file into the idle slot before stopping or destroying anything.
    // A failure leaves the live decoder, cursor, path, and transport untouched.
    if (filePath == nullptr || filePath[0] == '\0') {
        logOneError("Could not load audio: the path is empty.");
        return;
    }

    const int incoming = idleDecoderSlot();
    if (m_slotLive[incoming]) {
        logOneError(std::string("Could not load \"") + filePath + "\": the file is missing or is not a supported audio file.");
        return;
    }

    ma_decoder_config decoderConfig = ma_decoder_config_init(ma_format_f32, 0, 0);
    if (ma_decoder_init_file(filePath, &decoderConfig, &m_decoderSlot[incoming]) != MA_SUCCESS) {
        logOneError(std::string("Could not load \"") + filePath + "\": the file is missing or is not a supported audio file.");
        return;
    }

    ma_uint64 length = 0;
    const ma_result lengthResult = ma_decoder_get_length_in_pcm_frames(&m_decoderSlot[incoming], &length);
    const ma_uint32 channels = m_decoderSlot[incoming].outputChannels;
    const ma_uint32 sampleRate = m_decoderSlot[incoming].outputSampleRate;
    if (lengthResult != MA_SUCCESS || length == 0 || channels == 0 || sampleRate == 0) {
        ma_decoder_uninit(&m_decoderSlot[incoming]);
        logOneError(std::string("Could not load \"") + filePath + "\": the file has no audio frames.");
        return;
    }

    // The new decoder is valid. Stop the playback callback (ma_device_uninit joins
    // that thread) and only then retire the previous slot.
    EndRecordPull();
    StopPlaybackDevice();
    {
        std::lock_guard<std::mutex> decoderLock(m_decoderMutex);
        const int previous = m_liveSlot;
        if (previous != incoming && m_slotLive[previous]) {
            ma_decoder_uninit(&m_decoderSlot[previous]);
            m_slotLive[previous] = false;
        }
        m_slotLive[incoming] = true;
        m_liveSlot = incoming;
        audioFileChannels = channels;
        audioFileSampleRate = sampleRate;
        audioFileTotalFrameCount = length;
        m_loadedFilePath = filePath;
        m_playbackCursorFrames.store(0, std::memory_order_relaxed);
        audioFileLoaded.store(true, std::memory_order_release);
        ++m_fileGeneration;
        BumpTransportSequence(m_transportWord);
    }

    noteSourceStopped();
    noteVisualChange();
    clearSampleRings();
    ClearLastError();

    if (currentAudioSource.load(std::memory_order_relaxed) != AudioSource::AudioFile) {
        return;
    }
    if (InitializeAndStartPlaybackDevice()) {
        PublishTransportState(TransportState::Playing);
        return;
    }
    PublishTransportState(TransportState::Stopped);
    AppendToErrorLog(std::string("Could not play \"") + filePath + "\": the playback device did not start.");
}

ma_uint64 AudioSystem::ReadOfflineAudio(float* pOutput, ma_uint32 frameCount, ma_uint32 expectedRate, ma_uint32 expectedChannels) {
    if (pOutput == nullptr || frameCount == 0 || expectedRate == 0 || expectedChannels == 0) return 0;
    if (!audioFileLoaded.load(std::memory_order_acquire)) return 0;

    ma_uint64 framesRead = 0;
    {
        // Main-thread read of the decoder; the audio thread takes this lock with try_lock
        // only, so it can never be blocked by this. The shape is checked before the read
        // so a stereo decoder cannot write into a buffer sized for a later mono selector.
        std::lock_guard<std::mutex> decoderLock(m_decoderMutex);
        if (!audioFileLoaded.load(std::memory_order_relaxed) || !m_slotLive[m_liveSlot]) return 0;
        ma_decoder& decoder = LiveDecoder();
        if (decoder.outputChannels != expectedChannels || decoder.outputSampleRate != expectedRate)
            return 0;
        ma_decoder_read_pcm_frames(&decoder, pOutput, frameCount, &framesRead);
        ma_uint64 cursor = 0;
        ma_decoder_get_cursor_in_pcm_frames(&decoder, &cursor);
        m_playbackCursorFrames.store(cursor, std::memory_order_relaxed);
    }

    if (framesRead < frameCount) {
        const size_t written = static_cast<size_t>(framesRead) * static_cast<size_t>(expectedChannels);
        const size_t total = static_cast<size_t>(frameCount) * static_cast<size_t>(expectedChannels);
        std::memset(pOutput + written, 0, (total - written) * sizeof(float));
    }

    // Process for visualization (FFT). EQ sees the decoded frames; the pad stays silence.
    float* pSamples = static_cast<float*>(pOutput);
    applyEqualizer(m_mainEq, pSamples, static_cast<ma_uint32>(framesRead), static_cast<int>(expectedChannels), expectedRate);

    // Feed the FFT ring, including the silence after the file ends.
    pushFileFftSamples(pSamples, (size_t)frameCount, (size_t)expectedChannels, false);

    // Calculate amplitude (M12: no m_amplitudeScale here - GetCurrentAmplitude() applies it)
    const size_t totalSamples = static_cast<size_t>(frameCount) * static_cast<size_t>(expectedChannels);
    float sumOfAbsoluteSamples = 0.0f;
    for (size_t i = 0; i < totalSamples; ++i) sumOfAbsoluteSamples += fabsf(pSamples[i]);
    currentAudioAmplitude.store(totalSamples > 0 ? (sumOfAbsoluteSamples / totalSamples) : 0.0f,
                                std::memory_order_relaxed);

    return frameCount;
}

// Microphone path. Same downmix as the file path: mono is the sample, and two or
// more channels average the first two with stride = channels. A stereo mic used to
// push the raw interleaved samples. It now pushes one (L + R) * 0.5 per frame.
// Called from the audio thread, so this uses try_lock: if the main thread is mid copy the
// block is simply skipped rather than stalling the device.
void AudioSystem::pushMicFftSamples(const float* pSamples, size_t frameCount, size_t channels) {
    if (pSamples == nullptr || frameCount == 0 || channels == 0) return;
    std::unique_lock<std::mutex> bufferLock(m_bufferMutex, std::try_to_lock);
    if (!bufferLock.owns_lock()) return;
    m_mic_fft_buffer.pushDownmix(pSamples, frameCount, static_cast<int>(channels));
}

// Playback path. Mono copies the sample (byte-identical to the old push). Anything
// with more channels averages the first two of each frame. For stereo that expression
// is `(s[i * 2] + s[i * 2 + 1]) * 0.5f`. try_lock when this runs on the audio thread.
void AudioSystem::pushFileFftSamples(const float* pSamples, size_t frameCount, size_t channels, bool block) {
    if (pSamples == nullptr || frameCount == 0 || channels == 0) return;
    std::unique_lock<std::mutex> bufferLock(m_bufferMutex, std::defer_lock);
    if (block) {
        bufferLock.lock();
    } else if (!bufferLock.try_lock()) {
        return;
    }
    if (channels == 1) m_file_fft_buffer.pushRaw(pSamples, frameCount);
    else               m_file_fft_buffer.pushDownmix(pSamples, frameCount, static_cast<int>(channels));
}

bool AudioSystem::BeginRecordPull() {
    EndRecordPull();
    if (!audioFileLoaded.load(std::memory_order_acquire) || m_loadedFilePath.empty())
        return false;

    ma_decoder_config decoderConfig = ma_decoder_config_init(ma_format_f32, 0, 0);
    if (ma_decoder_init_file(m_loadedFilePath.c_str(), &decoderConfig, &m_recordDecoder) != MA_SUCCESS)
        return false;
    if (m_recordDecoder.outputChannels == 0 ||
        m_recordDecoder.outputChannels != audioFileChannels ||
        m_recordDecoder.outputSampleRate != audioFileSampleRate) {
        ma_decoder_uninit(&m_recordDecoder);
        return false;
    }

    // Start where the speakers are. After this the two decoders advance on their own.
    const ma_uint64 cursor = m_playbackCursorFrames.load(std::memory_order_relaxed);
    if (cursor > 0 && ma_decoder_seek_to_pcm_frame(&m_recordDecoder, cursor) != MA_SUCCESS) {
        ma_decoder_uninit(&m_recordDecoder);
        return false;
    }
    m_recordPullActive.store(true, std::memory_order_release);
    return true;
}

void AudioSystem::EndRecordPull() {
    if (!m_recordPullActive.exchange(false, std::memory_order_acq_rel))
        return;
    ma_decoder_uninit(&m_recordDecoder);
}

bool AudioSystem::IsRecordPullActive() const {
    return m_recordPullActive.load(std::memory_order_acquire);
}

ma_uint64 AudioSystem::ReadRecordPull(float* pOutput, ma_uint32 frameCount, ma_uint32 expectedRate, ma_uint32 expectedChannels) {
    if (!m_recordPullActive.load(std::memory_order_relaxed) || pOutput == nullptr || frameCount == 0)
        return 0;
    if (expectedRate == 0 || expectedChannels == 0)
        return 0;
    // The pull decoder is main-thread only. Refuse before the read when it is not the
    // shape the take froze, so the scratch buffer cannot be overrun.
    if (m_recordDecoder.outputChannels != expectedChannels || m_recordDecoder.outputSampleRate != expectedRate)
        return 0;

    ma_uint64 framesRead = 0;
    const ma_uint32 channels = expectedChannels;
    ma_decoder_read_pcm_frames(&m_recordDecoder, pOutput, frameCount, &framesRead);
    if (framesRead < frameCount) {
        std::memset(pOutput + framesRead * channels, 0,
                    (static_cast<size_t>(frameCount) - static_cast<size_t>(framesRead)) * channels * sizeof(float));
    }

    // Same curve as the speakers. This stream has its own filter history (m_mainEq).
    applyEqualizer(m_mainEq, pOutput, frameCount, static_cast<int>(channels), expectedRate);

    // The picture for this frame has to react to these samples, including the silence
    // after the file ends, so the blocking push cannot drop the block.
    pushFileFftSamples(pOutput, frameCount, channels, true);

    const ma_uint32 totalSamples = frameCount * channels;
    float sumOfAbsoluteSamples = 0.0f;
    for (ma_uint32 i = 0; i < totalSamples; ++i) sumOfAbsoluteSamples += fabsf(pOutput[i]);
    currentAudioAmplitude.store(totalSamples > 0 ? (sumOfAbsoluteSamples / totalSamples) : 0.0f,
                                std::memory_order_relaxed);
    return frameCount;
}

void AudioSystem::RegisterListener(IAudioListener* listener) {
    if (!listener) return;
    for (auto& slot : m_listeners) {
        IAudioListener* expected = nullptr;
        if (slot.compare_exchange_strong(expected, listener, std::memory_order_release, std::memory_order_relaxed)) return;
        if (expected == listener) return; // already registered
    }
    AppendToErrorLog("AUDIO WARNING: listener table full (max " + std::to_string(MAX_LISTENERS) + "); listener not registered.");
}

void AudioSystem::UnregisterListener(IAudioListener* listener) {
    if (!listener) return;
    for (auto& slot : m_listeners) {
        IAudioListener* expected = listener;
        slot.compare_exchange_strong(expected, nullptr, std::memory_order_release, std::memory_order_relaxed);
    }
}

// --- Getters ---
// The amplitude scale is applied HERE and only here (M12): the three sites that store
// currentAudioAmplitude previously multiplied the scale in as well, so the scale was
// applied twice and any non-default SetAmplitudeScale() was squared. The stored atomic is
// now always the plain mean magnitude of the block.
float AudioSystem::GetCurrentAmplitude() const {
    return currentAudioAmplitude.load(std::memory_order_relaxed) * m_amplitudeScale.load(std::memory_order_relaxed);
}
bool AudioSystem::IsCaptureDeviceInitialized() const { return miniaudioDeviceInitialized.load(std::memory_order_relaxed); }
bool AudioSystem::IsAudioFileLoaded() const { return audioFileLoaded.load(std::memory_order_relaxed); }
const std::vector<const char*>& AudioSystem::GetCaptureDeviceGUINames() const { return miniaudioCaptureDevice_CString_Names; }
const std::vector<const char*>& AudioSystem::GetCaptureDeviceSelectableLabels() const { return miniaudioCaptureDevice_SelectableCStrings; }

LoadedMediaView AudioSystem::GetLoadedMedia() const {
    LoadedMediaView view;
    if (!audioFileLoaded.load(std::memory_order_acquire)) return view;
    view.loaded = true;
    view.path = m_loadedFilePath;
    view.displayName = AudioDisplayName(m_loadedFilePath);
    view.sampleRate = static_cast<int>(audioFileSampleRate);
    view.channels = static_cast<int>(audioFileChannels);
    view.frameCount = audioFileTotalFrameCount;
    view.durationSeconds = audioFileSampleRate == 0 ? 0.0f
        : static_cast<float>(audioFileTotalFrameCount) / static_cast<float>(audioFileSampleRate);
    return view;
}
int AudioSystem::GetSelectedCaptureDeviceIndex() const { return selectedActualCaptureDeviceIndex; }
bool AudioSystem::WereDevicesEnumerated() const { return captureDevicesEnumerated; }
bool AudioSystem::IsAudioLinkEnabled() const { return enableAudioShaderLink; }
AudioSystem::AudioSource AudioSystem::GetCurrentAudioSource() const { return currentAudioSource.load(std::memory_order_relaxed); }
char* AudioSystem::GetAudioFilePathBuffer() { return audioFilePathInputBuffer; }
const std::string& AudioSystem::GetLastError() const { return lastErrorLog; }

float AudioSystem::GetPlaybackProgress() {
    if (!audioFileLoaded.load(std::memory_order_relaxed) || audioFileTotalFrameCount == 0) return 0.0f;
    // The cursor is mirrored into an atomic by whoever last read the decoder (the audio
    // callback, ReadOfflineAudio or a seek) instead of querying the decoder from here,
    // which raced with the callback's own reads.
    return (float)m_playbackCursorFrames.load(std::memory_order_relaxed) / (float)audioFileTotalFrameCount;
}

float AudioSystem::GetPlaybackDuration() const {
    if (!audioFileLoaded.load(std::memory_order_relaxed) || audioFileSampleRate == 0) return 0.0f;
    return (float)audioFileTotalFrameCount / (float)audioFileSampleRate;
}

const std::vector<float>& AudioSystem::GetFFTData() const { return m_fftData; }

const std::array<float, 4>& AudioSystem::GetAudioBands() const { return m_audioBands; }

const std::array<float, 4>& AudioSystem::GetAudioBandsAtt() const { return m_audioBandsAtt; }

ma_uint32 AudioSystem::GetCurrentInputSampleRate() const {
    if (currentAudioSource.load(std::memory_order_relaxed) == AudioSource::Microphone) {
        // If the device is not yet initialized, it has no sample rate. Return a sensible default.
        if (!miniaudioDeviceInitialized.load(std::memory_order_relaxed)) return 48000;
        // Same value as device.sampleRate, published when the device was started.
        return m_captureSampleRate.load(std::memory_order_relaxed);
    }
    if (currentAudioSource.load(std::memory_order_relaxed) == AudioSource::AudioFile) {
        if (!audioFileLoaded.load(std::memory_order_relaxed)) return 48000; // Default if no file is loaded
        return audioFileSampleRate;
    }
    return 48000; // Fallback default
}

ma_uint32 AudioSystem::GetCurrentInputChannels() const {
    if (currentAudioSource.load(std::memory_order_relaxed) == AudioSource::Microphone) {
        if (!miniaudioDeviceInitialized.load(std::memory_order_relaxed)) return 1; // Default to mono
        // Same value as device.capture.channels, published when the device was started.
        return m_captureChannels.load(std::memory_order_relaxed);
    }
    if (currentAudioSource.load(std::memory_order_relaxed) == AudioSource::AudioFile) {
        if (!audioFileLoaded.load(std::memory_order_relaxed)) return 1; // Default to mono
        return audioFileChannels;
    }
    return 1; // Fallback default
}

void AudioSystem::ReadConcreteInputFormat(int& sampleRate, int& channels) const {
    sampleRate = 0;
    channels = 0;
    if (currentAudioSource.load(std::memory_order_relaxed) == AudioSource::Microphone) {
        if (!miniaudioDeviceInitialized.load(std::memory_order_relaxed)) return;
        sampleRate = static_cast<int>(m_captureSampleRate.load(std::memory_order_relaxed));
        channels = static_cast<int>(m_captureChannels.load(std::memory_order_relaxed));
        return;
    }
    if (currentAudioSource.load(std::memory_order_relaxed) == AudioSource::AudioFile) {
        if (!audioFileLoaded.load(std::memory_order_relaxed)) return;
        sampleRate = static_cast<int>(audioFileSampleRate);
        channels = static_cast<int>(audioFileChannels);
    }
}

bool AudioSystem::ReadLoadedFileFormat(int& sampleRate, int& channels) const {
    sampleRate = 0;
    channels = 0;
    if (!audioFileLoaded.load(std::memory_order_acquire))
        return false;
    sampleRate = static_cast<int>(audioFileSampleRate);
    channels = static_cast<int>(audioFileChannels);
    return sampleRate > 0 && channels > 0;
}

bool AudioSystem::refuseRecordingChange(RecordingSession::ChangeKind kind) {
    if (m_recordingSession == nullptr) return false;
    const RecordingSession::Decision decision = m_recordingSession->EvaluateChange(kind);
    if (decision.allowed) return false;
    if (decision.reason != nullptr && decision.reason[0] != '\0')
        AppendToErrorLog(decision.reason);
    return true;
}

void AudioSystem::PublishTransportState(TransportState state) {
    PublishTransport(m_transportWord, static_cast<TransportPhase>(static_cast<uint32_t>(state)));
}

void AudioSystem::noteSourceStopped() {
    m_analysisStopGeneration.fetch_add(1, std::memory_order_acq_rel);
}

void AudioSystem::noteVisualChange() {
    ++m_visualGeneration;
}

void AudioSystem::clearSampleRings() {
    std::lock_guard<std::mutex> bufferLock(m_bufferMutex);
    m_mic_fft_buffer.clear();
    m_file_fft_buffer.clear();
}

void AudioSystem::publishCaptureEntries(const std::vector<std::string>& names, const std::vector<uint64_t>& idHashes) {
    const std::vector<CaptureDeviceEntry> entries = BuildCaptureDeviceEntries(names, idHashes);
    miniaudioCaptureDevice_StdString_Names.clear();
    miniaudioCaptureDevice_SelectableLabels.clear();
    m_captureDeviceIdHashes.clear();
    miniaudioCaptureDevice_StdString_Names.reserve(entries.size());
    miniaudioCaptureDevice_SelectableLabels.reserve(entries.size());
    m_captureDeviceIdHashes.reserve(entries.size());
    for (const CaptureDeviceEntry& entry : entries) {
        miniaudioCaptureDevice_StdString_Names.push_back(entry.display);
        miniaudioCaptureDevice_SelectableLabels.push_back(entry.selectable);
        m_captureDeviceIdHashes.push_back(entry.idHash);
    }
    miniaudioCaptureDevice_CString_Names.clear();
    miniaudioCaptureDevice_SelectableCStrings.clear();
    miniaudioCaptureDevice_CString_Names.reserve(entries.size());
    miniaudioCaptureDevice_SelectableCStrings.reserve(entries.size());
    for (const std::string& name : miniaudioCaptureDevice_StdString_Names)
        miniaudioCaptureDevice_CString_Names.push_back(name.c_str());
    for (const std::string& label : miniaudioCaptureDevice_SelectableLabels)
        miniaudioCaptureDevice_SelectableCStrings.push_back(label.c_str());
}

void AudioSystem::logOneError(const std::string& message) {
    ClearLastError();
    AppendToErrorLog(message);
}

int AudioSystem::idleDecoderSlot() const {
    return m_slotLive[0] ? 1 : 0;
}

ma_decoder& AudioSystem::LiveDecoder() {
    return m_decoderSlot[m_liveSlot];
}

// --- Setters ---
void AudioSystem::SetSelectedCaptureDeviceIndex(int index) {
    if (refuseRecordingChange(RecordingSession::ChangeKind::Device)) return;
    int next = -1;
    if (captureDevicesEnumerated && index >= 0 && index < (int)miniaudioCaptureDevice_StdString_Names.size()) {
        next = index;
    } else if (captureDevicesEnumerated && !miniaudioCaptureDevice_StdString_Names.empty()) {
        next = 0;
    }
    if (next != selectedActualCaptureDeviceIndex) {
        ++m_deviceGeneration;
        noteVisualChange();
    }
    selectedActualCaptureDeviceIndex = next;
}

void AudioSystem::SetAudioLinkEnabled(bool enabled) { enableAudioShaderLink = enabled; }

void AudioSystem::SetCurrentAudioSource(AudioSource source) {
    if (currentAudioSource.load(std::memory_order_relaxed) == source) return;
    if (refuseRecordingChange(RecordingSession::ChangeKind::Source)) return;
    currentAudioSource.store(source, std::memory_order_release);
    currentAudioAmplitude.store(0.0f, std::memory_order_relaxed);
    StopActiveDevice();
    if (source == AudioSource::Microphone) {
        InitializeAndStartSelectedCaptureDevice();
    } else if (source == AudioSource::AudioFile) {
        if (audioFileLoaded.load(std::memory_order_relaxed)) InitializeAndStartPlaybackDevice();
    }
    noteSourceStopped();
    noteVisualChange();
}

void AudioSystem::SetAudioFilePath(const char* filePath) {
    if (filePath) {
        strncpy(audioFilePathInputBuffer, filePath, AUDIO_FILE_PATH_BUFFER_SIZE - 1);
        audioFilePathInputBuffer[AUDIO_FILE_PATH_BUFFER_SIZE - 1] = '\0';
    }
}

void AudioSystem::SetAmplitudeScale(float scale) { m_amplitudeScale.store(scale, std::memory_order_relaxed); }

void AudioSystem::SetPlaybackProgress(float progress) {
    if (!audioFileLoaded.load(std::memory_order_acquire)) return;
    // Seek under the decoder lock: the playback callback reads the same decoder from the
    // audio thread and takes this lock with try_lock, so it can never be left mid-seek.
    // The sequence bump is inside the lock so it cannot land between the callback's
    // captured word and this seek.
    std::lock_guard<std::mutex> decoderLock(m_decoderMutex);
    if (!m_slotLive[m_liveSlot]) return;
    BumpTransportSequence(m_transportWord);
    ma_uint64 frameIndex = (ma_uint64)(progress * audioFileTotalFrameCount);
    ma_decoder_seek_to_pcm_frame(&LiveDecoder(), frameIndex);
    ma_uint64 cursor = 0;
    ma_decoder_get_cursor_in_pcm_frames(&LiveDecoder(), &cursor);
    m_playbackCursorFrames.store(cursor, std::memory_order_relaxed);
}

void AudioSystem::SeekToPcmFrame(ma_uint64 frameIndex) {
    if (!audioFileLoaded.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> decoderLock(m_decoderMutex);
    if (!m_slotLive[m_liveSlot]) return;
    BumpTransportSequence(m_transportWord);
    ma_decoder_seek_to_pcm_frame(&LiveDecoder(), frameIndex);
    ma_uint64 cursor = 0;
    ma_decoder_get_cursor_in_pcm_frames(&LiveDecoder(), &cursor);
    m_playbackCursorFrames.store(cursor, std::memory_order_relaxed);
}

void AudioSystem::Play() {
    const bool fileSource = currentAudioSource.load(std::memory_order_relaxed) == AudioSource::AudioFile;
    const bool loaded = audioFileLoaded.load(std::memory_order_acquire);
    if (fileSource && !loaded) {
        logOneError("Could not play: no audio file is loaded.");
        return;
    }
    if (fileSource && loaded) {
        if (!InitializeAndStartPlaybackDevice()) {
            PublishTransportState(TransportState::Stopped);
            logOneError(std::string("Could not play \"") + m_loadedFilePath + "\": the playback device did not start.");
            return;
        }
        ClearLastError();
    }
    PublishTransportState(TransportState::Playing);
}

void AudioSystem::Pause() {
    PublishTransportState(TransportState::Paused);
    noteSourceStopped();
}

void AudioSystem::Stop() {
    // Transport stop uninits the capture device. That would drop the microphone
    // producer out from under a take, so it waits until recording itself stops.
    if (m_recordingSession != nullptr && m_recordingSession->active()
        && m_recordingSession->frozen().producer == RecordingSession::ProducerKind::MicrophoneCallback) {
        const RecordingSession::Decision decision = m_recordingSession->EvaluateChange(RecordingSession::ChangeKind::Device);
        if (decision.reason != nullptr && decision.reason[0] != '\0')
            AppendToErrorLog(decision.reason);
        return;
    }
    PublishTransportState(TransportState::Stopped);
    {
        std::lock_guard<std::mutex> decoderLock(m_decoderMutex);
        if (audioFileLoaded.load(std::memory_order_relaxed) && m_slotLive[m_liveSlot])
            ma_decoder_seek_to_pcm_frame(&LiveDecoder(), 0);
        m_playbackCursorFrames.store(0, std::memory_order_relaxed);
    }
    StopActiveDevice();
    noteSourceStopped();
}

AudioSystem::TransportState AudioSystem::GetTransportState() const {
    return static_cast<TransportState>(static_cast<uint32_t>(TransportPhaseOf(LoadTransportWord(m_transportWord))));
}

void AudioSystem::SetSourceForTest(AudioSource source) {
    currentAudioSource.store(source, std::memory_order_release);
}

void AudioSystem::PushFileSamplesForTest(const float* interleaved, size_t frames, size_t channels) {
    pushFileFftSamples(interleaved, frames, channels, true);
}

void AudioSystem::PushMicSamplesForTest(const float* interleaved, size_t frames, size_t channels) {
    pushMicFftSamples(interleaved, frames, channels);
}

bool AudioSystem::CopyLatestFileWindowForTest(float* dst, size_t count) {
    if (dst == nullptr || count == 0) return false;
    std::lock_guard<std::mutex> bufferLock(m_bufferMutex);
    if (m_file_fft_buffer.size() < count) return false;
    m_file_fft_buffer.copyLatest(dst, count);
    return true;
}

bool AudioSystem::CopyLatestMicWindowForTest(float* dst, size_t count) {
    if (dst == nullptr || count == 0) return false;
    std::lock_guard<std::mutex> bufferLock(m_bufferMutex);
    if (m_mic_fft_buffer.size() < count) return false;
    m_mic_fft_buffer.copyLatest(dst, count);
    return true;
}

void AudioSystem::SetPlaybackStartOverrideForTest(bool (*fn)(void*), void* ctx) {
    m_playbackStartOverride.store(fn, std::memory_order_release);
    m_playbackStartOverrideCtx.store(ctx, std::memory_order_release);
}

void AudioSystem::SetCaptureOpenOverrideForTest(bool (*fn)(int, uint64_t, void*), void* ctx) {
    m_captureOpenOverride.store(fn, std::memory_order_release);
    m_captureOpenOverrideCtx.store(ctx, std::memory_order_release);
}

void AudioSystem::SetTransportEofBarrierForTest(void (*fn)(void*), void* ctx) {
    m_eofBarrier.store(fn, std::memory_order_release);
    m_eofBarrierCtx.store(ctx, std::memory_order_release);
}

void AudioSystem::RunPlaybackCallbackForTest(void* output, const void* input, ma_uint32 frames) {
    data_callback_member(output, input, frames);
}

void AudioSystem::InstallCaptureListForTest(const std::vector<std::string>& names, const std::vector<uint64_t>& idHashes) {
    publishCaptureEntries(names, idHashes);
    captureDevicesEnumerated = true;
    selectedActualCaptureDeviceIndex = names.empty() ? -1 : 0;
}

namespace {

float clampEqualizerDb(float db) {
    if (!std::isfinite(db)) return 0.0f;
    return std::min(std::max(db, AudioSystem::kEqualizerMinDb), AudioSystem::kEqualizerMaxDb);
}

// Octave width reaching halfway to the neighbouring band centres, so the uneven
// Winamp spacing (especially 12k/14k/16k) does not stack into one wide boost.
float equalizerBandwidthOctaves(int index) {
    const float f = AudioSystem::kEqualizerBands[index].hz;
    const float prev = index == 0
        ? (f * f / AudioSystem::kEqualizerBands[1].hz)
        : AudioSystem::kEqualizerBands[index - 1].hz;
    const float next = index + 1 == AudioSystem::kEqualizerBandCount
        ? (f * f / AudioSystem::kEqualizerBands[index - 1].hz)
        : AudioSystem::kEqualizerBands[index + 1].hz;
    const float lower = std::sqrt(std::max(prev, 1.0f) * f);
    const float upper = std::sqrt(f * std::max(next, 1.0f));
    float bw = std::log2(upper / std::max(lower, 1.0f));
    if (!std::isfinite(bw) || bw <= 0.0f) bw = 1.0f;
    return std::min(std::max(bw, 0.20f), 2.0f);
}

} // namespace

void AudioSystem::GraphicEq::clear() {
    for (auto& c : coeff) c = Coeff{1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    std::memset(z1, 0, sizeof(z1));
    std::memset(z2, 0, sizeof(z2));
    preamp = 1.0f;
    sampleRate = 0;
    revision = 0;
    channels = 0;
}

void AudioSystem::GraphicEq::configure(ma_uint32 rate, int channelCount, uint32_t paramRevision, const float* bandDb, float preampDb, bool resetHistory) {
    const float pi = 3.14159265358979323846f;
    preamp = std::pow(10.0f, clampEqualizerDb(preampDb) / 20.0f);
    if (!std::isfinite(preamp) || preamp < 0.0f) preamp = 1.0f;

    for (int i = 0; i < kEqualizerBandCount; ++i) {
        Coeff bypass{1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        const float hz = kEqualizerBands[i].hz;
        const float db = clampEqualizerDb(bandDb[i]);
        if (rate < 2 || hz <= 0.0f || hz >= static_cast<float>(rate) * 0.45f) {
            coeff[i] = bypass;
            continue;
        }
        // RBJ peaking EQ. A = 10^(dB/40) so the centre-frequency gain is 10^(dB/20).
        const float A = std::pow(10.0f, db / 40.0f);
        const float w0 = 2.0f * pi * hz / static_cast<float>(rate);
        const float sinW = std::sin(w0);
        const float cosW = std::cos(w0);
        if (!(sinW > 0.0f)) {
            coeff[i] = bypass;
            continue;
        }
        const float bw = equalizerBandwidthOctaves(i);
        const float alpha = sinW * std::sinh((std::log(2.0f) * 0.5f) * bw * w0 / sinW);
        const float a0 = 1.0f + alpha / A;
        if (!std::isfinite(alpha) || !std::isfinite(a0) || a0 == 0.0f) {
            coeff[i] = bypass;
            continue;
        }
        coeff[i].b0 = (1.0f + alpha * A) / a0;
        coeff[i].b1 = (-2.0f * cosW) / a0;
        coeff[i].b2 = (1.0f - alpha * A) / a0;
        coeff[i].a1 = (-2.0f * cosW) / a0;
        coeff[i].a2 = (1.0f - alpha / A) / a0;
    }

    if (resetHistory) {
        std::memset(z1, 0, sizeof(z1));
        std::memset(z2, 0, sizeof(z2));
    }
    sampleRate = rate;
    channels = channelCount;
    revision = paramRevision;
}

void AudioSystem::GraphicEq::process(float* interleaved, ma_uint32 frames, int channelCount) {
    if (interleaved == nullptr || frames == 0 || channelCount <= 0 || channelCount > kMaxChannels) return;
    const float gain = preamp;
    for (ma_uint32 i = 0; i < frames; ++i) {
        for (int c = 0; c < channelCount; ++c) {
            float x = interleaved[i * channelCount + c] * gain;
            for (int b = 0; b < kEqualizerBandCount; ++b) {
                const Coeff& k = coeff[b];
                const float y = k.b0 * x + z1[b][c];
                z1[b][c] = k.b1 * x - k.a1 * y + z2[b][c];
                z2[b][c] = k.b2 * x - k.a2 * y;
                if (std::fabs(z1[b][c]) < 1.0e-20f) z1[b][c] = 0.0f;
                if (std::fabs(z2[b][c]) < 1.0e-20f) z2[b][c] = 0.0f;
                x = y;
            }
            interleaved[i * channelCount + c] = x;
        }
    }
}

void AudioSystem::applyEqualizer(GraphicEq& eq, float* samples, ma_uint32 frames, int channels, ma_uint32 sampleRate) {
    if (samples == nullptr || frames == 0 || channels <= 0 || channels > GraphicEq::kMaxChannels || sampleRate == 0) return;
    if (!m_eqEnabled.load(std::memory_order_relaxed)) {
        if (eq.revision != 0 || eq.sampleRate != 0) eq.clear();
        return;
    }
    const uint32_t revision = m_eqRevision.load(std::memory_order_acquire);
    if (eq.revision != revision || eq.sampleRate != sampleRate || eq.channels != channels) {
        float bandDb[kEqualizerBandCount];
        for (int i = 0; i < kEqualizerBandCount; ++i)
            bandDb[i] = m_eqBandDb[i].load(std::memory_order_relaxed);
        const bool resetHistory = eq.sampleRate != sampleRate || eq.channels != channels;
        eq.configure(sampleRate, channels, revision, bandDb, m_eqPreampDb.load(std::memory_order_relaxed), resetHistory);
    }
    eq.process(samples, frames, channels);
}

void AudioSystem::SetEqualizerEnabled(bool enabled) {
    m_eqEnabled.store(enabled, std::memory_order_relaxed);
    m_eqRevision.fetch_add(1, std::memory_order_release);
}

bool AudioSystem::IsEqualizerEnabled() const {
    return m_eqEnabled.load(std::memory_order_relaxed);
}

void AudioSystem::SetEqualizerPreampDb(float db) {
    m_eqPreampDb.store(clampEqualizerDb(db), std::memory_order_relaxed);
    m_eqRevision.fetch_add(1, std::memory_order_release);
}

float AudioSystem::GetEqualizerPreampDb() const {
    return m_eqPreampDb.load(std::memory_order_relaxed);
}

void AudioSystem::SetEqualizerBandDb(int band, float db) {
    if (band < 0 || band >= kEqualizerBandCount) return;
    m_eqBandDb[band].store(clampEqualizerDb(db), std::memory_order_relaxed);
    m_eqRevision.fetch_add(1, std::memory_order_release);
}

float AudioSystem::GetEqualizerBandDb(int band) const {
    if (band < 0 || band >= kEqualizerBandCount) return 0.0f;
    return m_eqBandDb[band].load(std::memory_order_relaxed);
}

void AudioSystem::ResetEqualizer() {
    m_eqPreampDb.store(0.0f, std::memory_order_relaxed);
    for (auto& band : m_eqBandDb) band.store(0.0f, std::memory_order_relaxed);
    m_eqRevision.fetch_add(1, std::memory_order_release);
}

// --- Error Handling ---
void AudioSystem::ClearLastError() { lastErrorLog.clear(); }
void AudioSystem::AppendToErrorLog(const std::string& message) { lastErrorLog += message + "\n"; }

// --- Private Static Callback and Member Handler ---
void AudioSystem::data_callback_static(ma_device* pDevice, void* pOutput, const void* pInput, ma_uint32 frameCount) {
    static_cast<AudioSystem*>(pDevice->pUserData)->data_callback_member(pOutput, pInput, frameCount);
}

void AudioSystem::data_callback_member(void* pOutput, const void* pInput, ma_uint32 frameCount) {
    // Runs on the miniaudio device thread (H1). No allocation, no blocking lock, and
    // every member read here is atomic or protected by a lock this function only ever
    // takes with try_lock. See the threading contract in AudioSystem.h.
    if (frameCount == 0) return;

    // Emit one block of silence without touching the decoder (which may be mid reload) by
    // using the frame size cached when the playback device was started.
    auto silenceOutput = [&]() {
        const ma_uint32 bytesPerFrame = m_playbackBytesPerFrame.load(std::memory_order_relaxed);
        memset(pOutput, 0, (size_t)frameCount * (bytesPerFrame ? bytesPerFrame : (ma_uint32)sizeof(float)));
    };

    // Set first by Shutdown(); the playback output must still be filled (an unwritten
    // miniaudio output block is garbage, which would click on the way out).
    if (m_shuttingDown.load(std::memory_order_acquire)) {
        if (pOutput != nullptr) silenceOutput();
        return;
    }

    const AudioSource source = currentAudioSource.load(std::memory_order_acquire);

    // Playback Logic
    if (pOutput != nullptr && source == AudioSource::AudioFile) {
        if (audioFileLoaded.load(std::memory_order_acquire)) {
            ma_uint64 framesRead = 0;
            ma_uint32 channels = 0;
            ma_uint32 sampleRate = 0;
            bool readOk = false;
            uint64_t capturedTransport = 0;
            {
                // try_lock: never wait on the decoder from the audio thread. On contention
                // the main thread is loading/seeking, so this block becomes silence.
                std::unique_lock<std::mutex> decoderLock(m_decoderMutex, std::try_to_lock);
                if (decoderLock.owns_lock() &&
                    audioFileLoaded.load(std::memory_order_relaxed) &&
                    m_slotLive[m_liveSlot]) {
                    capturedTransport = LoadTransportWord(m_transportWord);
                    if (TransportPhaseOf(capturedTransport) == TransportPhase::Playing) {
                        channels = LiveDecoder().outputChannels;
                        sampleRate = LiveDecoder().outputSampleRate;
                        ma_decoder_read_pcm_frames(&LiveDecoder(), pOutput, frameCount, &framesRead);
                        ma_uint64 cursor = 0;
                        ma_decoder_get_cursor_in_pcm_frames(&LiveDecoder(), &cursor);
                        m_playbackCursorFrames.store(cursor, std::memory_order_relaxed);
                        readOk = true;
                    }
                }
            }

            if (!readOk) {
                silenceOutput();
                currentAudioAmplitude.store(0.0f, std::memory_order_relaxed);
                return;
            }

            float* pSamples = static_cast<float*>(pOutput);
            applyEqualizer(m_callbackEq, pSamples, static_cast<ma_uint32>(framesRead), static_cast<int>(channels), sampleRate);
            // A realtime file take reads a second decoder on the main thread. The speakers
            // still play this buffer; the recorder and the FFT must not also take it, or
            // the file mixes wall-clock audio with the 1/60 blocks.
            if (!m_recordPullActive.load(std::memory_order_acquire)) {
                for (auto& slot : m_listeners) {
                    IAudioListener* listener = slot.load(std::memory_order_acquire);
                    if (listener) listener->onAudioData(pSamples, (uint32_t)framesRead, (int)channels, (int)sampleRate);
                }

                // Feed the FFT ring (mono for mono, first-two average for anything wider).
                pushFileFftSamples(pSamples, (size_t)framesRead, (size_t)channels, false);

                ma_uint32 totalSamples = (ma_uint32)framesRead * channels;
                float sumOfAbsoluteSamples = 0.0f;
                for (ma_uint32 i = 0; i < totalSamples; ++i) sumOfAbsoluteSamples += fabsf(pSamples[i]);
                // M12: scaled in GetCurrentAmplitude() only.
                currentAudioAmplitude.store(totalSamples > 0 ? (sumOfAbsoluteSamples / totalSamples) : 0.0f,
                                            std::memory_order_relaxed);
            }

            if (framesRead < frameCount) {
                // The barrier is test-only. Production stores a null pointer, so this is
                // a load and a compare. It runs after the decoder lock is released.
                EofBarrierFn barrier = m_eofBarrier.load(std::memory_order_acquire);
                if (barrier != nullptr) barrier(m_eofBarrierCtx.load(std::memory_order_acquire));
                // A play, pause, stop, seek, or load that landed after the capture wins.
                if (TryApplyEndOfFile(m_transportWord, capturedTransport)) {
                    // The exchange already stored Stopped in the word. Nothing else is
                    // written here, so a Play that lands right after cannot be undone.
                    const uint64_t applied = PackTransport(TransportSequenceOf(capturedTransport), TransportPhase::Stopped);
                    {
                        std::unique_lock<std::mutex> decoderLock(m_decoderMutex, std::try_to_lock);
                        if (decoderLock.owns_lock() &&
                            LoadTransportWord(m_transportWord) == applied &&
                            m_slotLive[m_liveSlot]) {
                            ma_decoder_seek_to_pcm_frame(&LiveDecoder(), 0);
                            m_playbackCursorFrames.store(0, std::memory_order_relaxed);
                        }
                    }
                    m_analysisStopGeneration.fetch_add(1, std::memory_order_acq_rel);
                }
            }
        } else {
            silenceOutput();
            currentAudioAmplitude.store(0.0f, std::memory_order_relaxed);
        }
    }

    // Capture Logic
    if (pInput != nullptr && source == AudioSource::Microphone) {
        if (!miniaudioDeviceInitialized.load(std::memory_order_acquire)) { currentAudioAmplitude.store(0.0f, std::memory_order_relaxed); return; }

        // Capture parameters are cached at device start; the audio thread must not read
        // `device`, which the main thread rewrites across init/uninit.
        const ma_uint32 captureChannels = m_captureChannels.load(std::memory_order_relaxed);
        const ma_uint32 captureSampleRate = m_captureSampleRate.load(std::memory_order_relaxed);
        if (captureChannels == 0) {
            // Nothing was published (device start did not happen / is mid teardown):
            // there is no frame layout to interpret pInput with.
            currentAudioAmplitude.store(0.0f, std::memory_order_relaxed);
            return;
        }

        const float* inputFrames = static_cast<const float*>(pInput);
        ma_uint32 samplesToProcess = frameCount * captureChannels;
        const size_t sampleCount = static_cast<size_t>(samplesToProcess);
        if (!m_eqEnabled.load(std::memory_order_relaxed)) {
            // The capture buffer is const, so the disabled path cannot go through applyEqualizer.
            if (m_callbackEq.revision != 0 || m_callbackEq.sampleRate != 0) m_callbackEq.clear();
        } else if (sampleCount > 0 && sampleCount <= m_micEqScratch.size()) {
            std::memcpy(m_micEqScratch.data(), inputFrames, sampleCount * sizeof(float));
            applyEqualizer(m_callbackEq, m_micEqScratch.data(), frameCount, static_cast<int>(captureChannels), captureSampleRate);
            inputFrames = m_micEqScratch.data();
        }

        for (auto& slot : m_listeners) {
            IAudioListener* listener = slot.load(std::memory_order_acquire);
            if (listener) listener->onAudioData(inputFrames, frameCount, (int)captureChannels, (int)captureSampleRate);
        }
        pushMicFftSamples(inputFrames, (size_t)frameCount, (size_t)captureChannels);

        float sumOfAbsoluteSamples = 0.0f;
        for (ma_uint32 i = 0; i < samplesToProcess; ++i) sumOfAbsoluteSamples += fabsf(inputFrames[i]);
        // M12: scaled in GetCurrentAmplitude() only.
        currentAudioAmplitude.store(samplesToProcess > 0 ? (sumOfAbsoluteSamples / samplesToProcess) : 0.0f,
                                    std::memory_order_relaxed);
    }
}

void AudioSystem::ProcessAudio(float frameDeltaSeconds) {
    // Freshness: a stop, pause, end of file, mic stop, source switch, or successful
    // load zeroes the raw FFT on the next call and lets both band vectors decay
    // toward 0 through EnvelopeFollow (same attack/release as a live frame). They
    // are not snapped. While the source still says it is live, a gap under
    // kPlayingStaleSeconds (100 ms) holds the last spectrum. A new full window
    // analyses immediately, including the first window after playback resumes.
    SampleRing* buffer_to_process = nullptr;
    bool sourceLive = false;

    const AudioSource source = currentAudioSource.load(std::memory_order_acquire);
    if (source == AudioSource::Microphone) {
        buffer_to_process = &m_mic_fft_buffer;
        sourceLive = miniaudioDeviceInitialized.load(std::memory_order_acquire) || m_captureUsingOverride;
    } else if (source == AudioSource::AudioFile) {
        buffer_to_process = &m_file_fft_buffer;
        sourceLive = TransportPhaseOf(LoadTransportWord(m_transportWord)) == TransportPhase::Playing;
    } else {
        // No source at all: silence. Zero the bands and reset the envelope, so a hot band
        // cannot hang after playback stops.
        std::fill(m_fftData.begin(), m_fftData.end(), 0.0f);
        m_audioBands.fill(0.0f);
        m_audioBandsAtt.fill(0.0f);
        return;
    }

    // Copy just the newest FFT_SIZE samples out of the ring under a short lock and do the
    // FFT outside it. The ring is capped (4 x FFT_SIZE) and drained by index, so there is
    // no unbounded growth and no per-frame memmove any more (P4). The samples we read are
    // the newest ones, exactly what the old `end() - FFT_SIZE` copy produced.
    bool haveWindow = false;
    uint64_t produced = 0;
    float window[FFT_SIZE];
    {
        std::lock_guard<std::mutex> bufferLock(m_bufferMutex);
        produced = buffer_to_process->produced();
        if (buffer_to_process->size() >= (size_t)FFT_SIZE) {
            buffer_to_process->copyLatest(window, (size_t)FFT_SIZE);
            haveWindow = true;
        }
    }

    FreshnessObservation observation;
    observation.produced = produced;
    observation.stopGeneration = m_analysisStopGeneration.load(std::memory_order_acquire);
    observation.sourceLive = sourceLive;
    observation.frameSeconds = frameDeltaSeconds;
    observation.haveFullWindow = haveWindow;
    const FreshnessAction action = DecideFreshness(m_freshness, observation);

    if (action == FreshnessAction::Hold) return;

    if (action == FreshnessAction::Silence) {
        clearSampleRings();
        std::fill(m_fftData.begin(), m_fftData.end(), 0.0f);
        if (!m_freshness.haveAnalysis) {
            m_audioBands.fill(0.0f);
            m_audioBandsAtt.fill(0.0f);
            return;
        }
        for (size_t c = 0; c < m_audioBands.size(); ++c) {
            m_audioBands[c] = EnvelopeFollow(m_audioBands[c], 0.0f, frameDeltaSeconds, TAU_DECAY, ENVELOPE_MIN_DT, ENVELOPE_MAX_DT);
            m_audioBandsAtt[c] = EnvelopeFollow(m_audioBandsAtt[c], 0.0f, frameDeltaSeconds, TAU_DECAY, ENVELOPE_MIN_DT, ENVELOPE_MAX_DT);
        }
        return;
    }

    if (haveWindow) {
        // Same conversion std::copy did into the complex input vector.
        for (int i = 0; i < FFT_SIZE; ++i) m_fft_input[i] = std::complex<float>(window[i], 0.0f);

        // Perform FFT
        auto fft_output = dj::fft1d(m_fft_input, dj::fft_dir::DIR_FWD);
        for (int i = 0; i < FFT_SIZE / 2; ++i) {
            m_fftData[i] = std::abs(fft_output[i]);
        }

        // Frequency band means (owner-approved audio band contract).
        // The metric is unchanged: the mean of the bin *magnitudes* over the band - NOT a
        // per-band energy sum. Every shader gain in the set is tuned against this metric.
        //
        //   .x bass   bins [1, BASS_BINS_END)   - DC bin 0 excluded: the mic path has no DC
        //              blocking and the FFT no window, so an input offset lands in bin 0 and
        //              would permanently inflate .x and .w.
        //   .y mids   bins [BASS_BINS_END, HIGH_MIDS_BINS_END) - the old low_mids (37 bins)
        //              and high_mids (128 bins) merged and bin-weighted, i.e.
        //              (37*low + 128*high)/165. NOT the average of the two old bands.
        //   .z treble bins [HIGH_MIDS_BINS_END, HIGHS_BINS_END) - what the old .w held.
        //   .w        (x + y + z) / 3 of the normalised components. Deliberately not a mean
        //              over all bins: the split is 5 / 165 / 256 bins, so a bin-weighted
        //              overall mean is ~60 % treble by construction and would quietly
        //              re-introduce exactly the bug this contract fixes.
        float bass = 0.0f, mids = 0.0f, treble = 0.0f;
        for (int i = 1; i < BASS_BINS_END; ++i) bass += m_fftData[i];  // DC bin skipped
        for (int i = BASS_BINS_END; i < HIGH_MIDS_BINS_END; ++i) mids += m_fftData[i];
        for (int i = HIGH_MIDS_BINS_END; i < HIGHS_BINS_END; ++i) treble += m_fftData[i];

        // One normalisation constant in one place: BAND_REFERENCE = 32.0f (the measured
        // band peak) via BAND_NORM, clamped at BOTH ends. The top clamp takes the hot /
        // clipped input and the (excluded) DC bin's excess; the non-finite guard takes a NaN
        // that survived the FFT, which would otherwise poison the vector and - through the
        // envelope below - every later frame too.
        // A full-scale sine confined to one band reads low here (~0.1) because a band mean
        // divides by its bin count; music spreads over the bins and reads much higher. That
        // is expected: do not "fix" it by switching to a per-band energy sum.
        const auto normalise = [](float bandMean) {
            if (!std::isfinite(bandMean)) return 0.0f;
            return std::min(std::max(bandMean * BAND_NORM, 0.0f), 1.0f);
        };

        m_audioBands[0] = normalise(bass / (BASS_BINS_END - 1));
        m_audioBands[1] = normalise(mids / (HIGH_MIDS_BINS_END - BASS_BINS_END));
        m_audioBands[2] = normalise(treble / (HIGHS_BINS_END - HIGH_MIDS_BINS_END));
        m_audioBands[3] = (m_audioBands[0] + m_audioBands[1] + m_audioBands[2]) / 3.0f;

        // iAudioBandsAtt: snap attack, exponential decay. Advanced once per frame with the
        // dt the main loop hands in, clamped so a stalled or resumed frame cannot jump the
        // envelope. .w is enveloped on its own input rather than derived from the enveloped
        // x/y/z, so the master stays self-consistent under a sub-frame attack.
        // EnvelopeFollow is that same step.
        for (size_t c = 0; c < m_audioBands.size(); ++c) {
            m_audioBandsAtt[c] = EnvelopeFollow(m_audioBandsAtt[c], m_audioBands[c], frameDeltaSeconds, TAU_DECAY, ENVELOPE_MIN_DT, ENVELOPE_MAX_DT);
        }
    } else {
        // Not enough data and DecideFreshness still asked for an analysis: zero the bands.
        // A live gap that is not yet stale returns Hold above and keeps the previous frame.
        m_audioBands.fill(0.0f);
        m_audioBandsAtt.fill(0.0f);
    }
}

bool AudioSystem::InitializeAndStartPlaybackDevice() {
    if (!audioFileLoaded.load(std::memory_order_acquire)) return false;
    if (m_playbackDeviceInitialized || m_playbackUsingOverride) StopActiveDevice();

    // Snapshot the decoder properties under the lock: the audio callback reads the same
    // decoder and LoadWavFile() can retire it, and these values decide the output
    // format of the new device.
    ma_format decoderFormat;
    ma_uint32 decoderChannels;
    ma_uint32 decoderSampleRate;
    {
        std::lock_guard<std::mutex> decoderLock(m_decoderMutex);
        if (!m_slotLive[m_liveSlot]) return false;
        decoderFormat     = LiveDecoder().outputFormat;
        decoderChannels   = LiveDecoder().outputChannels;
        decoderSampleRate = LiveDecoder().outputSampleRate;
    }

    PlaybackStartFn startOverride = m_playbackStartOverride.load(std::memory_order_acquire);
    if (startOverride != nullptr) {
        if (!startOverride(m_playbackStartOverrideCtx.load(std::memory_order_acquire))) return false;
        m_playbackUsingOverride = true;
        m_playbackBytesPerFrame.store(ma_get_bytes_per_frame(decoderFormat, decoderChannels), std::memory_order_relaxed);
        return true;
    }

    ma_device_config playbackConfig = ma_device_config_init(ma_device_type_playback);
    playbackConfig.playback.format   = decoderFormat;
    playbackConfig.playback.channels = decoderChannels;
    playbackConfig.sampleRate        = decoderSampleRate;
    playbackConfig.dataCallback      = data_callback_static;
    playbackConfig.pUserData         = this;

    if (ma_device_init(&miniaudioContext, &playbackConfig, &m_playbackDevice) != MA_SUCCESS) return false;
    // Cached before ma_device_start, so the callback can silence an output block without
    // reading the decoder (which may be mid reload).
    m_playbackBytesPerFrame.store(ma_get_bytes_per_frame(decoderFormat, decoderChannels), std::memory_order_relaxed);
    if (ma_device_start(&m_playbackDevice) != MA_SUCCESS) {
        ma_device_uninit(&m_playbackDevice);
        return false;
    }
    m_playbackDeviceInitialized = true;
    return true;
}
