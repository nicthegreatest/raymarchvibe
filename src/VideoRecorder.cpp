#include "VideoRecorder.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>

namespace {

int choose_sample_rate(const AVCodec* codec, int preferred) {
    if (!codec || !codec->supported_samplerates || codec->supported_samplerates[0] == 0)
        return preferred;
    int best = codec->supported_samplerates[0];
    int best_diff = std::abs(best - preferred);
    for (const int* rate = codec->supported_samplerates + 1; *rate != 0; ++rate) {
        const int diff = std::abs(*rate - preferred);
        if (diff < best_diff) {
            best = *rate;
            best_diff = diff;
        }
    }
    return best;
}

// Mono stays mono. A layout the encoder lists for this channel count is kept.
// Anything else is a stereo downmix, which swr performs from the real input layout.
int pick_output_layout(const AVCodec* codec, int input_channels, AVChannelLayout* out) {
    // FFmpeg 5.1's av_channel_layout_default returns void.
    if (input_channels == 1) {
        av_channel_layout_default(out, 1);
        return 0;
    }
    if (codec && codec->ch_layouts) {
        for (const AVChannelLayout* layout = codec->ch_layouts; layout->nb_channels != 0; ++layout) {
            if (layout->nb_channels == input_channels)
                return av_channel_layout_copy(out, layout);
        }
    }
    av_channel_layout_default(out, 2);
    return 0;
}

} // namespace

VideoRecorder::VideoRecorder()
    : m_recordAudio(false)
    , m_pullAudio(false)
    , m_firstAudioTimeSet(false)
    , pbo_index(0)
    , recording(false)
    , m_acceptingAudio(false)
    , m_audioCallbackInside(0)
    , m_droppedAudioFrames(0)
    , m_loggedDropout(false)
    , m_audioRead(0)
    , m_audioWrite(0) {}

VideoRecorder::~VideoRecorder() {
    stop_recording();
}

bool VideoRecorder::is_recording() const {
    return recording.load();
}

const std::string& VideoRecorder::get_last_error() const {
    return last_error;
}

void VideoRecorder::init_pbos() {
    glGenBuffers(PBO_COUNT, pbos);
    for (int i = 0; i < PBO_COUNT; ++i) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pbos[i]);
        glBufferData(GL_PIXEL_PACK_BUFFER, frame_width * frame_height * 4, nullptr, GL_STREAM_READ);
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    m_pbosAllocated = true;
    m_pboHasUnread = false;
    pbo_index = 0;
}

void VideoRecorder::release_pbos() {
    if (!m_pbosAllocated)
        return;
    // The GL context is already gone during static teardown. The driver reclaims the buffers.
    if (glfwGetCurrentContext() != nullptr)
        glDeleteBuffers(PBO_COUNT, pbos);
    m_pbosAllocated = false;
    m_pboHasUnread = false;
}

void VideoRecorder::queue_outstanding_pbo() {
    if (!m_pboHasUnread || !m_pbosAllocated)
        return;
    glBindBuffer(GL_PIXEL_PACK_BUFFER, pbos[m_unreadPbo]);
    GLubyte* ptr = static_cast<GLubyte*>(glMapBuffer(GL_PIXEL_PACK_BUFFER, GL_READ_ONLY));
    if (ptr) {
        QueuedVideoFrame frame;
        frame.tick = m_unreadTick;
        frame.pixels.assign(ptr, ptr + static_cast<size_t>(frame_width) * static_cast<size_t>(frame_height) * 4);
        {
            std::lock_guard<std::mutex> lock(queue_mutex);
            video_queue.push(std::move(frame));
        }
        cv.notify_one();
        glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
    }
    m_pboHasUnread = false;
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
}

void VideoRecorder::add_video_frame_from_pbo(float deltaTime) {
    if (!recording.load())
        return;

    frame_accumulator += deltaTime;
    if (!m_offlineMode && frame_accumulator < frame_duration)
        return;
    if (!m_offlineMode)
        frame_accumulator -= frame_duration;
    else
        frame_accumulator = 0.0;

    if (!m_pbosAllocated || m_terminal.load(std::memory_order_acquire))
        return;

    // The tick belongs to the read that is starting now. The pixels queued below
    // are the previous read, so they keep the tick stored with that buffer.
    const int64_t issuedTick = m_hasExplicitTick ? m_explicitTick : m_autoTick++;
    m_hasExplicitTick = false;

    const int write_pbo = pbo_index;
    glBindBuffer(GL_PIXEL_PACK_BUFFER, pbos[write_pbo]);
    glViewport(0, 0, frame_width, frame_height);
    glReadPixels(0, 0, frame_width, frame_height, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

    if (m_pboHasUnread) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pbos[m_unreadPbo]);
        GLubyte* ptr = static_cast<GLubyte*>(glMapBuffer(GL_PIXEL_PACK_BUFFER, GL_READ_ONLY));
        if (ptr) {
            const size_t nbytes = static_cast<size_t>(frame_width) * static_cast<size_t>(frame_height) * 4;
            std::vector<uint8_t> pixels(ptr, ptr + nbytes);
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
            bool queued = false;
            {
                // Dropping a picture here shortens the video track and leaves the audio,
                // which is kept for every tick, running on alone at the end of the file.
                // A terminal error ends the wait so a dead encoder cannot block the GL thread.
                std::unique_lock<std::mutex> lock(queue_mutex);
                queue_cv.wait(lock, [this] {
                    return video_queue.size() < MAX_QUEUE_SIZE || !recording.load()
                        || m_terminal.load(std::memory_order_acquire);
                });
                if (recording.load() && !m_terminal.load(std::memory_order_acquire)) {
                    video_queue.push(QueuedVideoFrame{std::move(pixels), m_unreadTick});
                    queued = true;
                }
            }
            if (queued)
                cv.notify_one();
        }
    }

    m_unreadTick = issuedTick;
    m_unreadPbo = write_pbo;
    m_pboHasUnread = true;
    pbo_index = (write_pbo + 1) % PBO_COUNT;
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
}

size_t VideoRecorder::audio_ring_used_frames() const {
    if (input_audio_channels <= 0 || m_audioRing.empty())
        return 0;
    const size_t used = m_audioWrite.load(std::memory_order_acquire) - m_audioRead.load(std::memory_order_acquire);
    return used / static_cast<size_t>(input_audio_channels);
}

size_t VideoRecorder::audio_ring_free_frames() const {
    if (input_audio_channels <= 0 || m_audioRing.empty())
        return 0;
    const size_t cap = m_audioRing.size();
    const size_t used = m_audioWrite.load(std::memory_order_acquire) - m_audioRead.load(std::memory_order_acquire);
    if (used >= cap)
        return 0;
    return (cap - used) / static_cast<size_t>(input_audio_channels);
}

size_t VideoRecorder::audio_ring_push(const float* interleaved, size_t frames) {
    if (!interleaved || frames == 0 || input_audio_channels <= 0 || m_audioRing.empty())
        return 0;
    const size_t channels = static_cast<size_t>(input_audio_channels);
    const size_t cap = m_audioRing.size();
    const size_t write = m_audioWrite.load(std::memory_order_relaxed);
    const size_t read = m_audioRead.load(std::memory_order_acquire);
    const size_t used = write - read;
    if (used >= cap)
        return 0;
    const size_t free_frames = (cap - used) / channels;
    const size_t n = std::min(frames, free_frames);
    const size_t floats = n * channels;
    const size_t start = write % cap;
    const size_t first = std::min(floats, cap - start);
    std::memcpy(&m_audioRing[start], interleaved, first * sizeof(float));
    if (floats > first)
        std::memcpy(&m_audioRing[0], interleaved + first, (floats - first) * sizeof(float));
    m_audioWrite.store(write + floats, std::memory_order_release);
    return n;
}

void VideoRecorder::audio_ring_drain_to(std::vector<float>& dst) {
    if (m_audioRing.empty())
        return;
    const size_t cap = m_audioRing.size();
    const size_t read = m_audioRead.load(std::memory_order_relaxed);
    const size_t write = m_audioWrite.load(std::memory_order_acquire);
    const size_t avail = write - read;
    if (avail == 0)
        return;
    const size_t start = read % cap;
    const size_t first = std::min(avail, cap - start);
    const size_t old = dst.size();
    dst.resize(old + avail);
    std::memcpy(dst.data() + old, &m_audioRing[start], first * sizeof(float));
    if (avail > first)
        std::memcpy(dst.data() + old + first, &m_audioRing[0], (avail - first) * sizeof(float));
    m_audioRead.store(read + avail, std::memory_order_release);
    m_audioSpaceCv.notify_one();
}

void VideoRecorder::anchor_audio_origin() {
    if (m_firstAudioTimeSet.load(std::memory_order_relaxed))
        return;
    if (m_offlineMode || m_pullAudio.load(std::memory_order_relaxed)) {
        // The output timeline starts with the first block. The file cursor was seeked
        // once before that block was read, so sample 0 of the file is the opening sound.
        m_audioOriginSamples = 0;
    } else {
        m_firstAudioTime = std::chrono::steady_clock::now();
    }
    // Release before the ring write so a consumer that acquire-loads the write index
    // also sees this origin.
    m_firstAudioTimeSet.store(true, std::memory_order_release);
}

void VideoRecorder::add_audio_frame(const float* samples, int frameCount, int channels, int sampleRate, size_t sampleCount) {
    // Mismatch or a short buffer returns before the ring is touched. The stride below
    // is the take's channel count, which BlockAccepted has already required to match.
    if (!RecordingSession::BlockAccepted(input_audio_sample_rate, input_audio_channels,
                                         m_recordAudio.load() && recording.load(),
                                         frameCount, channels, sampleRate, sampleCount, sampleCount))
        return;
    if (!samples)
        return;
    anchor_audio_origin();
    size_t remaining = static_cast<size_t>(frameCount);
    const float* ptr = samples;
    while (remaining > 0 && recording.load() && !m_terminal.load(std::memory_order_acquire)) {
        const size_t pushed = audio_ring_push(ptr, remaining);
        if (pushed == 0) {
            std::unique_lock<std::mutex> lock(queue_mutex);
            m_audioSpaceCv.wait_for(lock, std::chrono::milliseconds(5), [this] {
                return audio_ring_free_frames() > 0 || !recording.load()
                    || m_terminal.load(std::memory_order_acquire);
            });
            if (!recording.load() || m_terminal.load(std::memory_order_acquire))
                return;
            continue;
        }
        ptr += pushed * static_cast<size_t>(input_audio_channels);
        remaining -= pushed;
        cv.notify_one();
    }
}

void VideoRecorder::onAudioData(const float* samples, uint32_t frameCount, int channels, int sampleRate) {
    // Increment before the accepting check so stop can wait out an in-flight copy
    // without the callback ever blocking.
    m_audioCallbackInside.fetch_add(1, std::memory_order_acq_rel);
    // Atomics only. A terminal error must not take a lock or wait on the callback thread.
    if (m_terminal.load(std::memory_order_acquire)
        || !m_acceptingAudio.load(std::memory_order_acquire)
        || m_pullAudio.load(std::memory_order_relaxed)) {
        m_audioCallbackInside.fetch_sub(1, std::memory_order_acq_rel);
        return;
    }

    if (samples && frameCount > 0) {
        size_t sampleCount = 0;
        if (channels > 0 && static_cast<size_t>(frameCount) <= (static_cast<size_t>(-1) / static_cast<size_t>(channels)))
            sampleCount = static_cast<size_t>(frameCount) * static_cast<size_t>(channels);
        // Same extent rule as add_audio_frame. Compares only; the callback still does not allocate or lock.
        const bool accept = RecordingSession::BlockAccepted(
            input_audio_sample_rate, input_audio_channels, true,
            static_cast<int>(frameCount), channels, sampleRate, sampleCount, sampleCount);
        if (!accept) {
            if (m_firstAudioTimeSet.load(std::memory_order_relaxed))
                m_droppedAudioFrames.fetch_add(frameCount, std::memory_order_relaxed);
        } else {
            anchor_audio_origin();
            const size_t pushed = audio_ring_push(samples, frameCount);
            if (pushed < frameCount)
                m_droppedAudioFrames.fetch_add(static_cast<int64_t>(frameCount) - static_cast<int64_t>(pushed),
                                                std::memory_order_relaxed);
            if (pushed > 0)
                cv.notify_one();
        }
    }

    m_audioCallbackInside.fetch_sub(1, std::memory_order_acq_rel);
}

bool VideoRecorder::start_recording(const std::string& filename, int width, int height, int fps, const std::string& format, bool record_audio, int input_audio_sample_rate, int input_audio_channels, bool offline_mode, VideoQuality video_quality, AudioBitrate audio_bitrate, bool pull_audio, RecordingSession::SourceKind audio_source, uint64_t take_id, bool replace_existing, const std::string& approved_path, bool gl_readback) {
    if (recording.load()) {
        last_error = "Already recording.";
        std::cerr << "VideoRecorder: " << last_error << std::endl;
        return false;
    }
    // Before the framebuffer check, the format guess, and setup_encoder, which opens the file.
    if (const char* reason = RecordingSession::UnsupportedStartReason(audio_source, record_audio, offline_mode)) {
        fail_start(reason);
        return false;
    }
    last_error.clear();

    if (width <= 0 || height <= 0) {
        fail_start("Cannot start recording: invalid framebuffer size " + std::to_string(width) + "x" +
                   std::to_string(height) + " (is the window minimized?).");
        return false;
    }
    // OpenH264 will not encode a picture smaller than 16x16.
    if (width < 16 || height < 16) {
        fail_start("Cannot start recording: the picture is " + std::to_string(width) + "x" +
                   std::to_string(height) + ", and recording needs at least 16x16.");
        return false;
    }
    if (fps <= 0) {
        fail_start("Cannot start recording: invalid frame rate.");
        return false;
    }

    // Guess from the format name only. A filename ending in .mp4 must not make another
    // format look legal; avformat_alloc_output_context2 ignores the filename when the
    // format string is set.
    const AVOutputFormat* output_format = av_guess_format(format.c_str(), nullptr, nullptr);
    if (output_format == nullptr) {
        fail_start("Cannot start recording: unknown container format \"" + format + "\".");
        return false;
    }
    const AVCodec* video_codec = avcodec_find_encoder(AV_CODEC_ID_H264);
    if (!video_codec) {
        fail_start("Cannot start recording: the H.264 encoder is not built.");
        return false;
    }
    if (!avformat_query_codec(output_format, AV_CODEC_ID_H264, FF_COMPLIANCE_NORMAL)) {
        fail_start("Cannot start recording: container format \"" + format + "\" does not support H.264 video.");
        return false;
    }
    if (record_audio) {
        if (input_audio_sample_rate <= 0 || input_audio_channels <= 0 || input_audio_channels > 8) {
            fail_start("Cannot start recording: audio source has no usable rate or channel count.");
            return false;
        }
        const AVCodecID audio_codec_id = (audio_bitrate == AudioBitrate::Lossless) ? AV_CODEC_ID_ALAC : AV_CODEC_ID_AAC;
        const AVCodec* audio_codec = avcodec_find_encoder(audio_codec_id);
        if (!audio_codec) {
            fail_start(std::string("Cannot start recording: the ") +
                       (audio_codec_id == AV_CODEC_ID_ALAC ? "ALAC" : "AAC") + " encoder is not built.");
            return false;
        }
        if (!avformat_query_codec(output_format, audio_codec_id, FF_COMPLIANCE_NORMAL)) {
            fail_start("Cannot start recording: container format \"" + format +
                       "\" does not support the selected audio codec.");
            return false;
        }
    }

    frame_width = width;
    frame_height = height;
    frame_rate = fps;
    frame_duration = 1.0 / static_cast<double>(frame_rate);
    frame_accumulator = 0.0;
    m_recordAudio.store(record_audio);
    m_offlineMode = offline_mode;
    // Published before m_acceptingAudio so the callback never pushes a pulled take.
    m_pullAudio.store(pull_audio, std::memory_order_relaxed);
    m_videoQuality = video_quality;
    m_audioBitrate = audio_bitrate;
    this->input_audio_sample_rate = record_audio ? input_audio_sample_rate : 0;
    this->input_audio_channels = record_audio ? input_audio_channels : 0;

    if (!setup_encoder(filename, format, replace_existing, approved_path))
        return false;

    m_targetPath = filename;
    m_glReadback = gl_readback;
    m_takeId = take_id;
    m_finalized.store(false);
    m_terminal.store(false);
    m_errors.beginTake(take_id);
    m_lastStop = {};
    m_autoTick = 0;
    m_explicitTick = -1;
    m_hasExplicitTick = false;
    m_unreadTick = -1;

    if (m_glReadback)
        init_pbos();
    {
        std::lock_guard<std::mutex> lock(queue_mutex);
        while (!video_queue.empty())
            video_queue.pop();
    }
    m_audioRing.clear();
    if (record_audio) {
        const size_t cap = static_cast<size_t>(input_audio_sample_rate) * static_cast<size_t>(input_audio_channels) * 4;
        m_audioRing.assign(cap, 0.f);
    }
    m_audioRead.store(0);
    m_audioWrite.store(0);
    m_pendingInput.clear();
    for (auto& plane : m_planeAccum)
        plane.clear();
    m_planeReadBytes = 0;
    m_droppedAudioFrames.store(0);
    m_loggedDropout.store(false);
    m_firstAudioTimeSet.store(false);
    m_audioPtsAnchored = false;
    next_video_pts = 0;
    next_audio_pts = 0;
    m_audioOriginSamples = 0;
    if (!record_audio)
        m_outputSampleRate = 0;

    recording_start_time = std::chrono::steady_clock::now();
    m_acceptingAudio.store(record_audio);
    recording.store(true);
    encoding_thread = std::thread(&VideoRecorder::encoding_thread_main, this);
    return true;
}

VideoRecorder::StopReport VideoRecorder::stop_recording() {
    if (!recording.load() && !encoding_thread.joinable() && !m_pbosAllocated && !m_partial.live)
        return m_lastStop;

    if (recording.load()) {
        if (glfwGetCurrentContext() != nullptr)
            queue_outstanding_pbo();
        m_acceptingAudio.store(false);
        while (m_audioCallbackInside.load(std::memory_order_acquire) != 0)
            std::this_thread::yield();
        {
            std::lock_guard<std::mutex> lock(queue_mutex);
            recording.store(false);
        }
        cv.notify_all();
        queue_cv.notify_all();
        m_audioSpaceCv.notify_all();
    }
    if (encoding_thread.joinable())
        encoding_thread.join();
    {
        std::lock_guard<std::mutex> lock(queue_mutex);
        while (!video_queue.empty())
            video_queue.pop();
    }
    m_audioRing.clear();
    m_audioRing.shrink_to_fit();
    m_audioRead.store(0);
    m_audioWrite.store(0);
    m_pendingInput.clear();
    m_droppedAudioFrames.store(0);

    // After the encode thread has finished reading the pull flag for the PTS origin.
    m_pullAudio.store(false, std::memory_order_relaxed);
    release_pbos();

    StopReport report;
    report.takeId = m_takeId;
    const bool finalized = m_finalized.load() && !m_errors.failed();
    if (finalized) {
        if (!m_partial.live) {
            report.ok = true;
            report.published = true;
            report.message = RecordingTarget::SavedMessage(m_targetPath);
        } else {
            const RecordingTarget::PublishResult published = RecordingTarget::Publish(m_partial);
            report.ok = published.ok && published.published;
            report.published = published.published;
            report.message = published.message;
            if (!report.ok) {
                const RecordingTarget::DiscardResult discarded = RecordingTarget::Discard(m_partial);
                const std::string reason = published.message.empty()
                    ? std::string("The recording was not saved.")
                    : published.message;
                report.message = RecordingTarget::FailedMessage(reason, discarded);
            }
        }
    } else {
        const RecordingTarget::DiscardResult discarded = RecordingTarget::Discard(m_partial);
        std::string reason = m_errors.reason();
        if (reason.empty())
            reason = "The recording stopped.";
        report.ok = false;
        report.published = false;
        report.takeId = m_errors.failedTakeId() != 0 ? m_errors.failedTakeId() : m_takeId;
        report.message = RecordingTarget::FailedMessage(reason, discarded);
    }
    if (report.ok)
        last_error.clear();
    else
        last_error = report.message;
    release_encoder();
    m_lastStop = report;
    return report;
}

void VideoRecorder::fail_start(const std::string& message) {
    recording.store(false);
    m_acceptingAudio.store(false);
    m_pullAudio.store(false, std::memory_order_relaxed);
    m_terminal.store(false);
    cv.notify_all();
    queue_cv.notify_all();
    m_audioSpaceCv.notify_all();
    release_encoder();
    if (m_partial.live)
        RecordingTarget::Discard(m_partial);
    last_error = message;
    std::cerr << "VideoRecorder: " << message << std::endl;
}

void VideoRecorder::release_encoder() {
    format_ctx.reset();
    video_codec_ctx.reset();
    audio_codec_ctx.reset();
    video_frame.reset();
    audio_frame.reset();
    sws_ctx.reset();
    swr_ctx.reset();
    video_stream = nullptr;
    audio_stream = nullptr;
}

void VideoRecorder::note_terminal(TerminalStage stage, const std::string& detail) {
    m_errors.noteFailure(m_takeId, stage, detail);
    m_terminal.store(true, std::memory_order_release);
    m_acceptingAudio.store(false, std::memory_order_release);
    cv.notify_all();
    queue_cv.notify_all();
    m_audioSpaceCv.notify_all();
    std::cerr << "VideoRecorder: " << detail << std::endl;
}

void VideoRecorder::set_capture_tick(int64_t tick) {
    m_explicitTick = tick;
    m_hasExplicitTick = true;
}

void VideoRecorder::queue_rgba_frame(const uint8_t* rgba, size_t bytes, int64_t tick) {
    if (rgba == nullptr || !recording.load(std::memory_order_acquire) || m_terminal.load(std::memory_order_acquire))
        return;
    const size_t need = static_cast<size_t>(frame_width) * static_cast<size_t>(frame_height) * 4;
    if (bytes != need)
        return;
    QueuedVideoFrame frame;
    frame.tick = tick;
    frame.pixels.assign(rgba, rgba + bytes);
    bool queued = false;
    {
        std::unique_lock<std::mutex> lock(queue_mutex);
        queue_cv.wait(lock, [this] {
            return video_queue.size() < MAX_QUEUE_SIZE || !recording.load()
                || m_terminal.load(std::memory_order_acquire);
        });
        if (recording.load() && !m_terminal.load(std::memory_order_acquire)) {
            video_queue.push(std::move(frame));
            queued = true;
        }
    }
    if (queued)
        cv.notify_one();
}

void VideoRecorder::finish_container(bool write_trailer) {
    if (write_trailer && !m_terminal.load(std::memory_order_acquire) && format_ctx) {
        const int trailer = av_write_trailer(format_ctx.get());
        if (trailer < 0)
            note_terminal(TerminalStage::Trailer, "encoder trailer failed");
    }
    if (format_ctx && format_ctx->pb) {
        const int closed = avio_closep(&format_ctx->pb);
        if (closed < 0)
            note_terminal(TerminalStage::Close, "encoder close failed");
    }
    if (!m_terminal.load(std::memory_order_acquire))
        m_finalized.store(true);
}

bool VideoRecorder::setup_encoder(const std::string& filename, const std::string& format, bool replace_existing, const std::string& approved_path) {
    AVFormatContext* raw_format_ctx = nullptr;
    avformat_alloc_output_context2(&raw_format_ctx, nullptr, format.c_str(), filename.c_str());
    format_ctx.reset(raw_format_ctx);
    if (!format_ctx) {
        fail_start("Could not create output context for \"" + format + "\".");
        return false;
    }

    const AVCodec* video_codec = avcodec_find_encoder(AV_CODEC_ID_H264);
    if (!video_codec) {
        fail_start("Could not find the H.264 encoder.");
        return false;
    }
    video_stream = avformat_new_stream(format_ctx.get(), video_codec);
    video_codec_ctx.reset(avcodec_alloc_context3(video_codec));
    if (!video_stream || !video_codec_ctx) {
        fail_start("Could not allocate the video stream.");
        return false;
    }
    video_codec_ctx->width = frame_width;
    video_codec_ctx->height = frame_height;
    video_codec_ctx->time_base = {1, frame_rate};
    video_codec_ctx->framerate = {frame_rate, 1};
    video_codec_ctx->pix_fmt = AV_PIX_FMT_YUV420P;

    // OpenH264 has no presets or CRF. Quality is a target bitrate, anchored at
    // 1920x1080 30 fps and scaled by pixel count and frame rate. Simple pictures
    // can come out under the target; busy ones sit near it.
    double mbps_1080p30 = 16.0;
    switch (m_videoQuality) {
        case VideoQuality::Low:
            mbps_1080p30 = 4.0;
            break;
        case VideoQuality::Medium:
            mbps_1080p30 = 8.0;
            break;
        case VideoQuality::High:
            mbps_1080p30 = 16.0;
            break;
        case VideoQuality::Ultra:
            mbps_1080p30 = 30.0;
            break;
    }
    const double reference = 1920.0 * 1080.0 * 30.0;
    const double scale = static_cast<double>(frame_width) * static_cast<double>(frame_height) *
                         static_cast<double>(frame_rate) / reference;
    double bits = mbps_1080p30 * 1000000.0 * scale;
    if (bits < 200000.0)
        bits = 200000.0;
    video_codec_ctx->bit_rate = static_cast<int64_t>(bits + 0.5);
    // The wrapper defaults to OpenH264's quality mode, which does not follow bit_rate.
    av_opt_set(video_codec_ctx->priv_data, "rc_mode", "bitrate", 0);
    // Leave one core for the render thread. OpenH264 uses this as its thread count.
    unsigned cores = std::thread::hardware_concurrency();
    if (cores == 0)
        cores = 2;
    video_codec_ctx->thread_count = static_cast<int>(cores > 1 ? cores - 1 : 1);
    if (format_ctx->oformat->flags & AVFMT_GLOBALHEADER)
        video_codec_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    if (avcodec_open2(video_codec_ctx.get(), video_codec, nullptr) < 0) {
        fail_start("Could not open video codec.");
        return false;
    }
    avcodec_parameters_from_context(video_stream->codecpar, video_codec_ctx.get());
    video_stream->time_base = {1, 90000};

    if (m_recordAudio.load()) {
        const bool lossless = m_audioBitrate == AudioBitrate::Lossless;
        const AVCodecID audio_id = lossless ? AV_CODEC_ID_ALAC : AV_CODEC_ID_AAC;
        const AVCodec* audio_codec = avcodec_find_encoder(audio_id);
        if (!audio_codec) {
            fail_start(std::string("Could not find the ") + (lossless ? "ALAC" : "AAC") + " encoder.");
            return false;
        }

        audio_stream = avformat_new_stream(format_ctx.get(), audio_codec);
        audio_codec_ctx.reset(avcodec_alloc_context3(audio_codec));
        if (!audio_stream || !audio_codec_ctx) {
            fail_start("Could not allocate the audio stream.");
            return false;
        }

        if (lossless) {
            audio_codec_ctx->sample_fmt = AV_SAMPLE_FMT_S32P;
            audio_codec_ctx->bits_per_raw_sample = 24;
        } else {
            audio_codec_ctx->sample_fmt = AV_SAMPLE_FMT_FLTP;
            int64_t bitrate = 192000;
            switch (m_audioBitrate) {
                case AudioBitrate::Kbps128: bitrate = 128000; break;
                case AudioBitrate::Kbps192: bitrate = 192000; break;
                case AudioBitrate::Kbps320: bitrate = 320000; break;
                default: break;
            }
            audio_codec_ctx->bit_rate = bitrate;
        }

        audio_codec_ctx->sample_rate = choose_sample_rate(audio_codec, input_audio_sample_rate);
        m_outputSampleRate = audio_codec_ctx->sample_rate;
        AVChannelLayout out_layout{};
        if (pick_output_layout(audio_codec, input_audio_channels, &out_layout) < 0) {
            fail_start("Could not choose an audio channel layout.");
            return false;
        }
        if (av_channel_layout_copy(&audio_codec_ctx->ch_layout, &out_layout) < 0) {
            av_channel_layout_uninit(&out_layout);
            fail_start("Could not copy the audio channel layout.");
            return false;
        }
        av_channel_layout_uninit(&out_layout);
        audio_codec_ctx->time_base = {1, audio_codec_ctx->sample_rate};
        if (!lossless) {
            // One AAC-LC frame holds 6144 bits per channel. The fast coder stops at 5800,
            // so a higher request (320 kbps mono at 48000 Hz is about 6827) never converges.
            const int channels = audio_codec_ctx->ch_layout.nb_channels;
            const int rate = audio_codec_ctx->sample_rate;
            if (channels > 0 && rate > 0) {
                const int64_t max_rate = static_cast<int64_t>(5800) * rate * channels / 1024;
                if (audio_codec_ctx->bit_rate > max_rate)
                    audio_codec_ctx->bit_rate = max_rate;
            }
            if (av_opt_set(audio_codec_ctx->priv_data, "aac_coder", "fast", 0) < 0) {
                fail_start("Could not select the fast AAC coder.");
                return false;
            }
        }
        if (format_ctx->oformat->flags & AVFMT_GLOBALHEADER)
            audio_codec_ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        if (avcodec_open2(audio_codec_ctx.get(), audio_codec, nullptr) < 0) {
            fail_start("Could not open audio codec.");
            return false;
        }
        avcodec_parameters_from_context(audio_stream->codecpar, audio_codec_ctx.get());
        audio_stream->time_base = {1, 90000};
        m_audioFrameSize = audio_codec_ctx->frame_size > 0 ? audio_codec_ctx->frame_size : 1024;
    }

    if (!(format_ctx->oformat->flags & AVFMT_NOFILE)) {
        // The container is named with the real path so the muxer sees .mp4 or .mov.
        // The bytes go to an exclusively created sibling until the trailer succeeds.
        const RecordingTarget::PartialResult created = RecordingTarget::CreatePartial(filename, replace_existing, approved_path);
        if (!created.ok) {
            fail_start(created.message.empty()
                ? std::string("Could not create the unfinished recording.")
                : created.message);
            return false;
        }
        m_partial = created.partial;
        if (avio_open(&format_ctx->pb, m_partial.partialPath.c_str(), AVIO_FLAG_WRITE) < 0) {
            fail_start("Could not open output file \"" + filename + "\".");
            return false;
        }
    }
    if (avformat_write_header(format_ctx.get(), nullptr) < 0) {
        fail_start("Could not write header to \"" + filename + "\".");
        return false;
    }

    video_frame.reset(av_frame_alloc());
    if (!video_frame) {
        fail_start("Could not allocate a video frame.");
        return false;
    }
    video_frame->format = video_codec_ctx->pix_fmt;
    video_frame->width = frame_width;
    video_frame->height = frame_height;
    if (av_frame_get_buffer(video_frame.get(), 32) < 0) {
        fail_start("Could not allocate the video frame buffer.");
        return false;
    }

    if (m_recordAudio.load()) {
        audio_frame.reset(av_frame_alloc());
        if (!audio_frame) {
            fail_start("Could not allocate an audio frame.");
            return false;
        }
        audio_frame->format = audio_codec_ctx->sample_fmt;
        if (av_channel_layout_copy(&audio_frame->ch_layout, &audio_codec_ctx->ch_layout) < 0) {
            fail_start("Could not copy the audio frame layout.");
            return false;
        }
        audio_frame->sample_rate = audio_codec_ctx->sample_rate;
        audio_frame->nb_samples = m_audioFrameSize;
        if (av_frame_get_buffer(audio_frame.get(), 0) < 0) {
            fail_start("Could not allocate the audio frame buffer.");
            return false;
        }

        SwrContext* swr_ptr = nullptr;
        AVChannelLayout in_layout{};
        av_channel_layout_default(&in_layout, input_audio_channels);
        const int swr_ret = swr_alloc_set_opts2(&swr_ptr,
                                                 &audio_codec_ctx->ch_layout,
                                                 audio_codec_ctx->sample_fmt,
                                                 audio_codec_ctx->sample_rate,
                                                 &in_layout,
                                                 AV_SAMPLE_FMT_FLT,
                                                 input_audio_sample_rate,
                                                 0,
                                                 nullptr);
        av_channel_layout_uninit(&in_layout);
        if (swr_ret < 0 || !swr_ptr || swr_init(swr_ptr) < 0) {
            swr_free(&swr_ptr);
            fail_start("Could not initialise the audio resampler.");
            return false;
        }
        swr_ctx.reset(swr_ptr);
    }

    sws_ctx.reset(sws_getContext(frame_width, frame_height, AV_PIX_FMT_RGBA,
                                 frame_width, frame_height, AV_PIX_FMT_YUV420P,
                                 SWS_BILINEAR, nullptr, nullptr, nullptr));
    if (!sws_ctx) {
        fail_start("Could not create the colour converter.");
        return false;
    }
    return true;
}

bool VideoRecorder::receive_packets(AVCodecContext* ctx, AVStream* stream) {
    AVPacket pkt{};
    while (true) {
        const int ret = avcodec_receive_packet(ctx, &pkt);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
            return true;
        if (ret < 0) {
            note_terminal(TerminalStage::Receive, "encoder receive failed");
            return false;
        }
        av_packet_rescale_ts(&pkt, ctx->time_base, stream->time_base);
        pkt.stream_index = stream->index;
        int write = av_interleaved_write_frame(format_ctx.get(), &pkt);
        int writeTries = 0;
        while (write == AVERROR(EAGAIN) && writeTries < 8) {
            write = av_interleaved_write_frame(format_ctx.get(), &pkt);
            ++writeTries;
        }
        if (write < 0) {
            av_packet_unref(&pkt);
            note_terminal(TerminalStage::Mux, "encoder mux failed");
            return false;
        }
        av_packet_unref(&pkt);
    }
}

bool VideoRecorder::send_and_write(AVCodecContext* ctx, AVStream* stream, AVFrame* frame) {
    if (m_terminal.load(std::memory_order_acquire))
        return false;
    const TerminalStage stage = frame == nullptr ? TerminalStage::Flush : TerminalStage::Send;
    int ret = avcodec_send_frame(ctx, frame);
    int tries = 0;
    while (ret == AVERROR(EAGAIN) && tries < 8) {
        if (!receive_packets(ctx, stream))
            return false;
        ret = avcodec_send_frame(ctx, frame);
        ++tries;
    }
    if (ret == AVERROR(EAGAIN)) {
        note_terminal(stage, frame == nullptr
            ? "encoder flush failed: the encoder stayed busy"
            : "encoder send failed: the encoder stayed busy");
        return false;
    }
    if (ret == AVERROR_EOF) {
        if (frame != nullptr) {
            note_terminal(TerminalStage::Send, "encoder send failed");
            return false;
        }
        return receive_packets(ctx, stream);
    }
    if (ret < 0) {
        note_terminal(stage, frame == nullptr ? "encoder flush failed" : "encoder send failed");
        return false;
    }
    return receive_packets(ctx, stream);
}

bool VideoRecorder::encode_rgba_frame(const uint8_t* rgba, int64_t tick) {
    if (m_terminal.load(std::memory_order_acquire))
        return false;
    if (!rgba || !video_frame || !sws_ctx) {
        note_terminal(TerminalStage::Send, "encoder send failed");
        return false;
    }

    // One output frame per captured picture, at a steady 1/fps. Stamping the wall
    // clock here skips and repeats on common refresh rates (75 Hz against 60 fps
    // does it constantly) while the picture on screen stays smooth.
    if (av_frame_make_writable(video_frame.get()) < 0) {
        note_terminal(TerminalStage::Send, "encoder send failed");
        return false;
    }
    const int src_stride[1] = { -frame_width * 4 };
    const uint8_t* src_slices[1] = { rgba + (static_cast<size_t>(frame_height) - 1) * static_cast<size_t>(frame_width) * 4 };
    if (sws_scale(sws_ctx.get(), src_slices, src_stride, 0, frame_height, video_frame->data, video_frame->linesize) <= 0) {
        note_terminal(TerminalStage::Send, "encoder send failed");
        return false;
    }
    if (tick >= 0)
        video_frame->pts = tick;
    else
        video_frame->pts = next_video_pts++;
    return send_and_write(video_codec_ctx.get(), video_stream, video_frame.get());
}

bool VideoRecorder::encode_available_audio(bool flush) {
    if (m_terminal.load(std::memory_order_acquire))
        return false;
    if (!m_recordAudio.load() || !swr_ctx || !audio_frame || !audio_codec_ctx)
        return true;

    audio_ring_drain_to(m_pendingInput);
    // Overruns drop the newest callback, so the silence belongs after the samples already queued.
    const int64_t dropped = m_droppedAudioFrames.exchange(0);
    if (dropped > 0) {
        if (!m_loggedDropout.exchange(true))
            std::cerr << "VideoRecorder: audio overrun, inserting silence to keep the clock." << std::endl;
        m_pendingInput.insert(m_pendingInput.end(),
                              static_cast<size_t>(dropped) * static_cast<size_t>(input_audio_channels),
                              0.f);
    }

    const int channels = audio_codec_ctx->ch_layout.nb_channels;
    const int bps = av_get_bytes_per_sample(audio_codec_ctx->sample_fmt);
    const int frame_size = m_audioFrameSize;
    if (channels <= 0 || channels > 8 || bps <= 0 || frame_size <= 0 || input_audio_channels <= 0) {
        m_pendingInput.clear();
        note_terminal(TerminalStage::Send, "encoder send failed");
        return false;
    }
    bool audioOk = true;

    auto buffered_samples = [this, bps]() {
        if (m_planeAccum[0].size() < m_planeReadBytes)
            return 0;
        return static_cast<int>((m_planeAccum[0].size() - m_planeReadBytes) / static_cast<size_t>(bps));
    };

    auto append_output = [&](uint8_t* const src_planes[], int samples) {
        if (samples <= 0)
            return;
        if (m_planeReadBytes > 65536) {
            for (int c = 0; c < channels; ++c)
                m_planeAccum[c].erase(m_planeAccum[c].begin(), m_planeAccum[c].begin() + static_cast<std::ptrdiff_t>(m_planeReadBytes));
            m_planeReadBytes = 0;
        }
        const size_t bytes = static_cast<size_t>(samples) * static_cast<size_t>(bps);
        for (int c = 0; c < channels; ++c)
            m_planeAccum[c].insert(m_planeAccum[c].end(), src_planes[c], src_planes[c] + bytes);
    };

    auto send_ready = [&](bool allow_partial) {
        while (audioOk) {
            const int available = buffered_samples();
            if (available <= 0)
                return;
            if (available < frame_size && !allow_partial)
                return;
            const int count = std::min(available, frame_size);
            if (av_frame_make_writable(audio_frame.get()) < 0) {
                note_terminal(TerminalStage::Send, "encoder send failed");
                audioOk = false;
                return;
            }
            av_samples_set_silence(audio_frame->data, 0, frame_size, channels, audio_codec_ctx->sample_fmt);
            for (int c = 0; c < channels; ++c) {
                std::memcpy(audio_frame->data[c],
                            m_planeAccum[c].data() + m_planeReadBytes,
                            static_cast<size_t>(count) * static_cast<size_t>(bps));
            }
            m_planeReadBytes += static_cast<size_t>(count) * static_cast<size_t>(bps);
            audio_frame->nb_samples = count;
            if (!m_audioPtsAnchored) {
                int64_t origin = 0;
                if (m_firstAudioTimeSet.load(std::memory_order_acquire)) {
                    if (m_offlineMode || m_pullAudio.load(std::memory_order_relaxed)) {
                        origin = m_audioOriginSamples;
                    } else {
                        double seconds = std::chrono::duration<double>(m_firstAudioTime - recording_start_time).count();
                        if (seconds < 0.0)
                            seconds = 0.0;
                        origin = std::llround(seconds * static_cast<double>(audio_codec_ctx->sample_rate));
                    }
                }
                if (origin < 0)
                    origin = 0;
                next_audio_pts = origin;
                m_audioPtsAnchored = true;
            }
            audio_frame->pts = next_audio_pts;
            next_audio_pts += count;
            if (!send_and_write(audio_codec_ctx.get(), audio_stream, audio_frame.get())) {
                audioOk = false;
                return;
            }
            if (count < frame_size)
                return;
        }
    };

    if (!m_pendingInput.empty()) {
        const int in_samples = static_cast<int>(m_pendingInput.size() / static_cast<size_t>(input_audio_channels));
        const int out_cap = swr_get_out_samples(swr_ctx.get(), in_samples);
        if (in_samples > 0 && out_cap > 0) {
            std::vector<uint8_t> temp(static_cast<size_t>(channels) * static_cast<size_t>(out_cap) * static_cast<size_t>(bps));
            uint8_t* dst[8] = {};
            for (int c = 0; c < channels; ++c)
                dst[c] = temp.data() + static_cast<size_t>(c) * static_cast<size_t>(out_cap) * static_cast<size_t>(bps);
            const uint8_t* in_data = reinterpret_cast<const uint8_t*>(m_pendingInput.data());
            const int got = swr_convert(swr_ctx.get(), dst, out_cap, &in_data, in_samples);
            if (got < 0) {
                note_terminal(TerminalStage::Send, "encoder send failed");
                return false;
            }
            if (got > 0)
                append_output(dst, got);
        }
        m_pendingInput.clear();
    }
    send_ready(false);
    if (!audioOk)
        return false;

    if (!flush)
        return true;

    const int out_cap = std::max(swr_get_out_samples(swr_ctx.get(), 0), frame_size);
    if (out_cap > 0) {
        std::vector<uint8_t> temp(static_cast<size_t>(channels) * static_cast<size_t>(out_cap) * static_cast<size_t>(bps));
        uint8_t* dst[8] = {};
        for (int c = 0; c < channels; ++c)
            dst[c] = temp.data() + static_cast<size_t>(c) * static_cast<size_t>(out_cap) * static_cast<size_t>(bps);
        const int got = swr_convert(swr_ctx.get(), dst, out_cap, nullptr, 0);
        if (got < 0) {
            note_terminal(TerminalStage::Flush, "encoder flush failed");
            return false;
        }
        if (got > 0)
            append_output(dst, got);
    }
    send_ready(true);
    return audioOk && !m_terminal.load(std::memory_order_acquire);
}

void VideoRecorder::encoding_thread_main() {
    for (;;) {
        if (m_terminal.load(std::memory_order_acquire))
            break;
        std::vector<QueuedVideoFrame> frames;
        bool still_recording = false;
        {
            std::unique_lock<std::mutex> lock(queue_mutex);
            cv.wait_for(lock, std::chrono::milliseconds(5), [this] {
                return !recording.load() || !video_queue.empty() || audio_ring_used_frames() > 0
                    || m_terminal.load(std::memory_order_acquire);
            });
            still_recording = recording.load();
            while (!video_queue.empty()) {
                frames.push_back(std::move(video_queue.front()));
                video_queue.pop();
                queue_cv.notify_one();
            }
        }
        if (m_terminal.load(std::memory_order_acquire))
            break;
        // Drain audio before the video batch. A full second of pictures can take longer
        // than the ring holds, and a dropped block is written back as silence.
        if (!encode_available_audio(false))
            break;
        bool frameFailed = false;
        for (const QueuedVideoFrame& frame : frames) {
            if (!encode_rgba_frame(frame.pixels.data(), frame.tick)) {
                frameFailed = true;
                break;
            }
        }
        if (frameFailed || m_terminal.load(std::memory_order_acquire))
            break;
        // Stop has already waited out the audio callback before clearing `recording`,
        // so an empty ring here cannot gain samples afterwards.
        if (!still_recording && frames.empty() && audio_ring_used_frames() == 0 && m_pendingInput.empty())
            break;
    }

    const bool flush = !m_terminal.load(std::memory_order_acquire);
    bool flushed = flush;
    if (flushed && !encode_available_audio(true))
        flushed = false;
    if (flushed && video_codec_ctx) {
        if (!send_and_write(video_codec_ctx.get(), video_stream, nullptr))
            flushed = false;
    }
    if (flushed && m_recordAudio.load() && audio_codec_ctx) {
        if (!send_and_write(audio_codec_ctx.get(), audio_stream, nullptr))
            flushed = false;
    }
    // A failed encode skips the trailer. The file is still closed so the descriptor
    // is not left open. The first error stays the one that is reported.
    finish_container(flushed && !m_terminal.load(std::memory_order_acquire));
}
