#include "CurvePlayer.h"

#include <QGuiApplication>

#include <algorithm>
#include <cmath>
#include <mutex>

#define MA_NO_ENCODING
#define MA_NO_DECODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MINIAUDIO_IMPLEMENTATION
#include "../third_party/miniaudio/miniaudio.h"
#undef min
#undef max

struct CurvePlayer::Device {
    struct Voice {
        TrackSound::Rendered music;
        double gain = 1;
        long long at = 0;   // the result's frame
    };
    ma_device device{};
    bool open = false;
    std::mutex lock;        // held for a few microseconds by the window, for one buffer by the sound thread
    Voice now, before;      // before: fading out
    TrackSound::SoundPtr ping;
    size_t pingAt = 0;
    int fade = 0;           // frames of the crossfade left
    double from = 0, to = 0;
    bool repeat = true, playing = false;
    float level = 0, wanted = 0;   // start, stop and the background's silence, without clicks
    static constexpr int kFade = 1440;

    long long frameOf(const Voice& v, double source) const { return std::llround(v.music.map.toResult(source) * TrackSound::kRate); }

    void jump(long long frame)
    {
        if (playing) {   // the old place fades out
            before = now;
            fade = kFade;
        }
        now.at = frame;
    }

    void next(Voice& v, float* left, float* right)
    {
        *left = *right = 0;
        if (!v.music.sound || v.music.sound->frames() == 0)
            return;
        const long long frames = (long long)v.music.sound->frames();
        const bool part = to > from && &v == &now;   // (what fades out just goes on)
        const long long begin = part ? std::min(frameOf(v, from), frames - 1) : 0, end = part ? std::clamp(frameOf(v, to), begin + 1, frames) : frames;
        if (v.at >= end) {
            if (!repeat) {
                if (&v == &now)
                    playing = false;
                return;
            }
            v.at = begin;
        }
        // a part's end does not lead into its start as the whole track's does: 5 ms down and up again, no click
        double gain = v.gain;
        if (part && v.at >= begin)
            gain *= std::min({1.0, double(end - v.at) / 240, double(v.at - begin) / 240});
        else if (!repeat)   // a song cut off in the middle of a sound
            gain *= std::min(1.0, double(end - v.at) / 240);
        *left = float(v.music.sound->samples[size_t(v.at) * 2] * gain);
        *right = float(v.music.sound->samples[size_t(v.at) * 2 + 1] * gain);
        ++v.at;
    }

    void fill(float* out, unsigned frames)
    {
        std::lock_guard<std::mutex> hold(lock);
        for (unsigned i = 0; i < frames; ++i) {
            float l = 0, r = 0;
            const float goal = playing ? wanted : 0.0f;
            level += std::clamp(goal - level, -1.0f / 480, 1.0f / 480);
            if (playing || level > 0) {
                next(now, &l, &r);
                if (fade > 0) {
                    float l2 = 0, r2 = 0;
                    next(before, &l2, &r2);
                    const float t = float(fade--) / kFade;
                    l = l * (1 - t) + l2 * t;
                    r = r * (1 - t) + r2 * t;
                    if (fade == 0)
                        before = {};
                }
            }
            out[i * 2] = l * level;
            out[i * 2 + 1] = r * level;
            if (ping && pingAt < ping->frames()) {
                out[i * 2] += ping->samples[pingAt * 2] * wanted;
                out[i * 2 + 1] += ping->samples[pingAt * 2 + 1] * wanted;
                ++pingAt;
            }
        }
    }
};

CurvePlayer::CurvePlayer(QObject* parent)
    : QObject(parent), d_(std::make_unique<Device>())
{
    auto follow = [this](Qt::ApplicationState state) {
        std::lock_guard<std::mutex> hold(d_->lock);
        d_->wanted = state == Qt::ApplicationActive ? 1.0f : 0.0f;
    };
    follow(QGuiApplication::applicationState());
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, follow);
    tick_.setInterval(30);
    connect(&tick_, &QTimer::timeout, this, [this] {
        const bool playing = isPlaying();
        emit positionChanged(position());
        if (playing != wasPlaying_) {
            wasPlaying_ = playing;
            emit stateChanged(playing);
        }
        if (!playing)
            tick_.stop();
    });
}

CurvePlayer::~CurvePlayer()
{
    if (d_->open)
        ma_device_uninit(&d_->device);
}

void CurvePlayer::setRendered(const TrackSound::Rendered& rendered, double gain)
{
    const double at = position();
    Device::Voice old;   // let go of outside the lock
    std::lock_guard<std::mutex> hold(d_->lock);
    old = std::move(d_->before);
    d_->before = std::move(d_->now);
    d_->now = {rendered, gain, 0};
    d_->now.at = d_->frameOf(d_->now, at);
    d_->fade = d_->playing && d_->before.music.sound ? Device::kFade : 0;
}

void CurvePlayer::setRange(double from, double to)
{
    std::lock_guard<std::mutex> hold(d_->lock);
    d_->from = from;
    d_->to = to;
    if (to > from && d_->now.music.sound) {   // outside the part: to its start
        const double at = d_->now.music.map.toSource(double(d_->now.at) / TrackSound::kRate);
        if (at < from || at > to)
            d_->jump(d_->frameOf(d_->now, from));
    }
}

void CurvePlayer::setRepeat(bool repeat)
{
    std::lock_guard<std::mutex> hold(d_->lock);
    d_->repeat = repeat;
}

bool CurvePlayer::openDevice()
{
    if (!d_->open && QGuiApplication::platformName() != QStringLiteral("offscreen")) {
        ma_device_config config = ma_device_config_init(ma_device_type_playback);
        config.playback.format = ma_format_f32;
        config.playback.channels = 2;
        config.sampleRate = TrackSound::kRate;
        config.pUserData = d_.get();
        config.dataCallback = [](ma_device* device, void* out, const void*, ma_uint32 frames) {
            static_cast<Device*>(device->pUserData)->fill(static_cast<float*>(out), frames);
        };
        if (ma_device_init(nullptr, &config, &d_->device) != MA_SUCCESS)
            return false;
        d_->open = true;
        ma_device_start(&d_->device);
    }
    return true;
}

void CurvePlayer::ping(TrackSound::SoundPtr sound)
{
    if (!openDevice())
        return;
    std::lock_guard<std::mutex> hold(d_->lock);
    d_->ping.swap(sound);   // (the old one goes after the lock)
    d_->pingAt = 0;
}

void CurvePlayer::play()
{
    if (!openDevice())
        return;
    {
        std::lock_guard<std::mutex> hold(d_->lock);
        if (!d_->now.music.sound)
            return;
        if (!d_->repeat && d_->now.at >= (long long)d_->now.music.sound->frames())
            d_->now.at = 0;
        d_->playing = true;
    }
    wasPlaying_ = true;
    emit stateChanged(true);
    tick_.start();
}

void CurvePlayer::fill(float* out, unsigned frames) { d_->fill(out, frames); }

void CurvePlayer::pause()
{
    std::lock_guard<std::mutex> hold(d_->lock);
    d_->playing = false;   // (the tick tells the window)
}

bool CurvePlayer::isPlaying() const
{
    std::lock_guard<std::mutex> hold(d_->lock);
    return d_->playing;
}

double CurvePlayer::position() const
{
    std::lock_guard<std::mutex> hold(d_->lock);
    return d_->now.music.sound ? d_->now.music.map.toSource(double(d_->now.at) / TrackSound::kRate) : 0.0;
}

void CurvePlayer::seek(double sourceSecond)
{
    {
        std::lock_guard<std::mutex> hold(d_->lock);
        if (!d_->now.music.sound)
            return;
        d_->jump(d_->frameOf(d_->now, sourceSecond));
    }
    emit positionChanged(sourceSecond);
}
