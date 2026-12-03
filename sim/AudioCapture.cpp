// SPDX-License-Identifier: Apache-2.0
// From the Afterglow wallpaper, adapted for Tidal Encounter.
#include "AudioCapture.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

#include <QtCore/QByteArray>
#include <QtCore/qtenvironmentvariables.h>

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

namespace galaxy {

namespace {

constexpr uint32_t kRingSize = 1u << 16; // samples; ~1.4 s at 48 kHz
constexpr uint32_t kRingMask = kRingSize - 1;
constexpr double kDefaultRate = 48000.0;
// No data for this long means nothing is playing.
constexpr int64_t kStaleNs = 250'000'000;
constexpr int64_t kRetryNs = 5'000'000'000;

int64_t nowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

} // namespace

struct AudioCapture::Impl {
    pw_thread_loop *loop = nullptr;
    pw_stream *stream = nullptr;
    spa_hook listener{};

    std::vector<float> ring = std::vector<float>(kRingSize, 0.0f);

    // Written by the PipeWire thread, read by render threads. 'seq' is odd
    // while the three values below are being updated.
    std::atomic<uint32_t> seq{0};
    std::atomic<uint64_t> totalFrames{0};
    std::atomic<int64_t> blockTimeNs{0};
    std::atomic<uint32_t> blockFrames{0};

    std::atomic<uint32_t> rate{0};
    std::atomic<uint32_t> channels{2};
    std::atomic<bool> failed{false};

    std::mutex restartMutex;
    int64_t lastStartNs = 0;
    bool listening = true;

    void start();
    void stop();

    static void onProcess(void *data);
    static void onParamChanged(void *data, uint32_t id, const spa_pod *param);
    static void onStateChanged(void *data, pw_stream_state old, pw_stream_state state, const char *error);
};

void AudioCapture::Impl::onParamChanged(void *data, uint32_t id, const spa_pod *param)
{
    auto *self = static_cast<Impl *>(data);
    if (!param || id != SPA_PARAM_Format) {
        return;
    }
    spa_audio_info info{};
    if (spa_format_parse(param, &info.media_type, &info.media_subtype) < 0) {
        return;
    }
    if (info.media_type != SPA_MEDIA_TYPE_audio || info.media_subtype != SPA_MEDIA_SUBTYPE_raw) {
        return;
    }
    if (spa_format_audio_raw_parse(param, &info.info.raw) < 0) {
        return;
    }
    self->rate.store(info.info.raw.rate);
    self->channels.store(std::max(1u, info.info.raw.channels));
}

void AudioCapture::Impl::onStateChanged(void *data, pw_stream_state, pw_stream_state state, const char *)
{
    auto *self = static_cast<Impl *>(data);
    // Losing the connection (e.g. PipeWire restarting) is recovered from by
    // read(), which tears everything down and starts again.
    self->failed.store(state == PW_STREAM_STATE_ERROR || state == PW_STREAM_STATE_UNCONNECTED);
}

void AudioCapture::Impl::onProcess(void *data)
{
    auto *self = static_cast<Impl *>(data);
    pw_buffer *b = pw_stream_dequeue_buffer(self->stream);
    if (!b) {
        return;
    }
    const spa_buffer *buf = b->buffer;
    const spa_data &d = buf->datas[0];
    if (d.data && d.chunk) {
        const uint32_t channels = self->channels.load(std::memory_order_relaxed);
        const uint32_t stride = sizeof(float) * channels;
        const uint32_t offset = std::min(d.chunk->offset, d.maxsize);
        const uint32_t size = std::min(d.chunk->size, d.maxsize - offset);
        const uint32_t frames = std::min(size / stride, kRingSize / 2);
        if (frames > 0) {
            const float *in = static_cast<const float *>(SPA_PTROFF(d.data, offset, void));
            const uint64_t total = self->totalFrames.load(std::memory_order_relaxed);
            const float scale = 1.0f / float(channels);
            for (uint32_t i = 0; i < frames; i++) {
                float sum = 0.0f;
                for (uint32_t c = 0; c < channels; c++) {
                    sum += in[i * channels + c];
                }
                // A sample that is not a number would end up in the image.
                const float v = sum * scale;
                self->ring[(total + i) & kRingMask] = std::isfinite(v) ? v : 0.0f;
            }
            self->seq.fetch_add(1, std::memory_order_acq_rel);
            self->totalFrames.store(total + frames, std::memory_order_relaxed);
            self->blockTimeNs.store(nowNs(), std::memory_order_relaxed);
            self->blockFrames.store(frames, std::memory_order_relaxed);
            self->seq.fetch_add(1, std::memory_order_acq_rel);
        }
    }
    pw_stream_queue_buffer(self->stream, b);
}

void AudioCapture::Impl::start()
{
    static const pw_stream_events events = [] {
        pw_stream_events e{};
        e.version = PW_VERSION_STREAM_EVENTS;
        e.state_changed = &Impl::onStateChanged;
        e.param_changed = &Impl::onParamChanged;
        e.process = &Impl::onProcess;
        return e;
    }();

    lastStartNs = nowNs();
    failed.store(false);

    loop = pw_thread_loop_new("galaxy-audio", nullptr);
    if (!loop) {
        failed.store(true);
        return;
    }

    // This stream listens to the *output* (the default sink's monitor), the
    // same way a volume meter does. Plasma's audio applet cannot tell that
    // apart from recording and would report the wallpaper as "using the
    // microphone", permanently, which it is not. The applet skips streams
    // carrying the application id of a known volume control, including its
    // own, so that is the id used here (the applet's own meters, which also
    // live in plasmashell, do the same). The stream is still listed, under
    // its real name, by pavucontrol, qpwgraph, pactl and the like.
    // Set GALAXY_SHOW_CAPTURE_STREAM=1 to show it in Plasma as well.
    const bool showInPlasma = qEnvironmentVariableIntValue("GALAXY_SHOW_CAPTURE_STREAM") != 0;

    pw_properties *props = pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio",
                                             PW_KEY_MEDIA_CATEGORY, "Capture",
                                             PW_KEY_APP_NAME, "Tidal Encounter",
                                             PW_KEY_APP_ID, showInPlasma ? "org.saxon.galaxy" : "org.kde.plasma-pa",
                                             PW_KEY_NODE_NAME, "galaxy-wallpaper",
                                             PW_KEY_NODE_DESCRIPTION, "Tidal Encounter wallpaper (listening to the output)",
                                             // Capture what the default output is playing...
                                             PW_KEY_STREAM_CAPTURE_SINK, "true",
                                             // ...without keeping it running when it otherwise would not be.
                                             PW_KEY_NODE_PASSIVE, "true",
                                             nullptr);

    // GALAXY_AUDIO_TARGET names a different sink to listen to (for testing).
    const QByteArray target = qgetenv("GALAXY_AUDIO_TARGET");
    if (!target.isEmpty()) {
        pw_properties_set(props, PW_KEY_TARGET_OBJECT, target.constData());
    }

    pw_thread_loop_lock(loop);
    stream = pw_stream_new_simple(pw_thread_loop_get_loop(loop), "galaxy-wallpaper", props, &events, this);
    if (!stream) {
        pw_thread_loop_unlock(loop);
        pw_thread_loop_destroy(loop);
        loop = nullptr;
        failed.store(true);
        return;
    }

    uint8_t buffer[1024];
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
    spa_audio_info_raw raw{};
    raw.format = SPA_AUDIO_FORMAT_F32; // any rate, any channel count
    const spa_pod *params[1] = {spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &raw)};

    const int res = pw_stream_connect(stream, PW_DIRECTION_INPUT, PW_ID_ANY,
                                      pw_stream_flags(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS | PW_STREAM_FLAG_RT_PROCESS),
                                      params, 1);
    if (res >= 0 && !listening) {
        pw_stream_set_active(stream, false);
    }
    pw_thread_loop_unlock(loop);
    if (res < 0 || pw_thread_loop_start(loop) < 0) {
        failed.store(true);
    }
}

void AudioCapture::Impl::stop()
{
    if (loop) {
        pw_thread_loop_stop(loop);
    }
    if (stream) {
        pw_stream_destroy(stream);
        stream = nullptr;
    }
    if (loop) {
        pw_thread_loop_destroy(loop);
        loop = nullptr;
    }
}

AudioCapture::AudioCapture()
    : d(std::make_unique<Impl>())
{
    pw_init(nullptr, nullptr);
    d->start();
}

AudioCapture::~AudioCapture()
{
    d->stop();
}

std::shared_ptr<AudioCapture> AudioCapture::instance()
{
    static std::mutex mutex;
    static std::weak_ptr<AudioCapture> weak;
    std::lock_guard<std::mutex> lock(mutex);
    std::shared_ptr<AudioCapture> p = weak.lock();
    if (!p) {
        p.reset(new AudioCapture);
        weak = p;
    }
    return p;
}

void AudioCapture::setListening(bool on)
{
    std::lock_guard<std::mutex> lock(d->restartMutex);
    if (d->listening == on) {
        return;
    }
    d->listening = on;
    if (d->loop && d->stream) {
        pw_thread_loop_lock(d->loop);
        pw_stream_set_active(d->stream, on);
        pw_thread_loop_unlock(d->loop);
    }
}

bool AudioCapture::active() const
{
    return d->totalFrames.load() > 0 && nowNs() - d->blockTimeNs.load() < kStaleNs;
}

double AudioCapture::read(float *out, int count, double delaySeconds)
{
    const int64_t now = nowNs();

    // If the connection was lost, try again every few seconds.
    if (d->failed.load(std::memory_order_relaxed) && now - d->lastStartNs > kRetryNs) {
        std::unique_lock<std::mutex> lock(d->restartMutex, std::try_to_lock);
        if (lock.owns_lock() && d->failed.load() && now - d->lastStartNs > kRetryNs) {
            d->stop();
            d->start();
        }
    }

    const uint32_t r = d->rate.load(std::memory_order_relaxed);
    const double rate = r > 0 ? double(r) : kDefaultRate;

    uint64_t total = 0;
    int64_t blockTime = 0;
    uint32_t blockFrames = 0;
    for (int attempt = 0; attempt < 16; attempt++) {
        const uint32_t s1 = d->seq.load(std::memory_order_acquire);
        total = d->totalFrames.load(std::memory_order_relaxed);
        blockTime = d->blockTimeNs.load(std::memory_order_relaxed);
        blockFrames = d->blockFrames.load(std::memory_order_relaxed);
        const uint32_t s2 = d->seq.load(std::memory_order_acquire);
        if (s1 == s2 && !(s1 & 1)) {
            break;
        }
    }

    if (total == 0 || now - blockTime > kStaleNs) {
        std::memset(out, 0, sizeof(float) * size_t(count));
        return rate;
    }

    // Trail one block behind, advancing with the clock.
    const double elapsed = std::min(double(blockFrames), double(now - blockTime) * 1e-9 * rate);
    double end = double(total) - double(blockFrames) + elapsed - delaySeconds * rate;
    end = std::max(0.0, std::min(double(total), end));
    const int64_t endFrame = int64_t(end);
    const int64_t oldest = std::max<int64_t>(0, int64_t(total) - int64_t(kRingSize) + 2048);

    for (int i = 0; i < count; i++) {
        const int64_t frame = endFrame - count + i;
        out[i] = (frame >= oldest) ? d->ring[uint64_t(frame) & kRingMask] : 0.0f;
    }
    return rate;
}

} // namespace galaxy
