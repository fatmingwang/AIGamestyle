#include "TrackSound.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>

#include "../third_party/signalsmith-stretch/signalsmith-stretch.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#ifdef Q_OS_WIN
#include <windows.h>
#undef min
#undef max
#endif

namespace {

using TrackSound::kRate;

QString words(const char* text) { return QCoreApplication::translate("Curves", text); }

// ffmpeg, hidden. Its output, or an empty array and why.
bool runFfmpeg(const QString& ffmpeg, const QStringList& args, QByteArray* out, QString* errors, QString* why)
{
    if (ffmpeg.isEmpty()) {
        *why = words("ffmpeg not found: put ffmpeg.exe next to ComfyLive.exe, or on PATH");
        return false;
    }
    QProcess p;
#ifdef Q_OS_WIN
    p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* a) { a->flags |= CREATE_NO_WINDOW; });
#endif
    p.start(ffmpeg, QStringList{QStringLiteral("-nostdin"), QStringLiteral("-hide_banner")} + args);
    if (!p.waitForStarted(10000)) {
        *why = words("could not start ffmpeg");
        return false;
    }
    p.waitForFinished(600000);
    const QString said = QString::fromUtf8(p.readAllStandardError()).trimmed();
    if (out)
        *out = p.readAllStandardOutput();
    if (errors)
        *errors = said;
    if (p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0)
        return true;
    *why = said.isEmpty() ? QStringLiteral("ffmpeg exit %1").arg(p.exitCode()) : said.right(400);
    return false;
}

double loudnessOf(const QString& said)   // ebur128's "I: -18.0 LUFS", the last one (its summary)
{
    const qsizetype at = said.lastIndexOf(QStringLiteral("I:"));
    const QRegularExpressionMatch m = QRegularExpression(QStringLiteral("I:\\s*(-?[\\d.]+) LUFS")).match(said, std::max<qsizetype>(at, 0));
    return m.hasMatch() ? m.captured(1).toDouble() : -70.0;
}

}  // namespace

namespace TrackSound {

SoundPtr read(const QString& ffmpeg, const QString& path, QString* why)
{
    QByteArray bytes;
    if (!runFfmpeg(ffmpeg, {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-i"), path, QStringLiteral("-vn"), QStringLiteral("-f"),
                            QStringLiteral("f32le"), QStringLiteral("-ac"), QStringLiteral("2"), QStringLiteral("-ar"), QString::number(kRate), QStringLiteral("-")},
                   &bytes, nullptr, why))
        return nullptr;
    auto sound = std::make_shared<Sound>();
    sound->samples.resize(size_t(bytes.size()) / 8 * 2);
    std::memcpy(sound->samples.data(), bytes.constData(), sound->samples.size() * sizeof(float));
    if (sound->seconds() < 1.0) {
        *why = words("the track is shorter than a second");
        return nullptr;
    }
    return sound;
}

// A peak over the top is rounded down, never cut flat (that is a harsh sound).
float rounded(float x)
{
    constexpr float knee = 0.7f, top = 0.97f;
    const float size = std::abs(x);
    return size <= knee ? x : std::copysign(knee + (top - knee) * std::tanh((size - knee) / (top - knee)), x);
}

SoundPtr tone(int key)
{
    auto out = std::make_shared<Sound>();
    const int frames = kRate * 2 / 5;
    const double hz = 440 * std::pow(2.0, (key - 69) / 12.0);
    out->samples.resize(size_t(frames) * 2);
    for (int i = 0; i < frames; ++i) {
        const double t = double(i) / kRate, turn = 2 * 3.14159265358979 * hz * t;
        const double x = (std::sin(turn) + 0.4 * std::sin(2 * turn) + 0.15 * std::sin(3 * turn)) * 0.14 * std::min(1.0, t / 0.005) * std::exp(-t * 7) *
                         std::min(1.0, (0.4 - t) / 0.03);
        out->samples[size_t(i) * 2] = out->samples[size_t(i) * 2 + 1] = float(x);
    }
    return out;
}

void add(Sound& to, const Sound& from, const Curve& volume)
{
    constexpr long long step = 64;
    const long long frames = std::min<long long>((long long)to.frames(), (long long)from.frames());
    auto gainAt = [&](long long frame) {
        const double db = volume.valueAt(double(frame) / double(std::max<size_t>(1, to.frames())));
        return db <= kSilentDb + 0.01 ? 0.0f : float(std::pow(10.0, db / 20.0));
    };
    float gain = gainAt(0);
    for (long long i = 0; i < frames; i += step) {
        const float next = gainAt(std::min(frames, i + step));
        for (long long j = i; j < std::min(frames, i + step); ++j) {
            const float g = gain + (next - gain) * float(j - i) / step;
            to.samples[size_t(j) * 2] += from.samples[size_t(j) * 2] * g;
            to.samples[size_t(j) * 2 + 1] += from.samples[size_t(j) * 2 + 1] * g;
        }
        gain = next;
    }
}

Rendered render(SoundPtr source, const TrackCurves& curves, const std::atomic<bool>* cancel)
{
    Rendered out;
    out.map = TimeMap(curves.speed, source->seconds());
    if (curves.isFlat()) {
        out.sound = source;
        return out;
    }
    const long long frames = (long long)source->frames();
    // the volume first, on the source's own time
    auto loud = std::make_shared<Sound>();
    loud->samples.assign(source->samples.size(), 0.0f);
    add(*loud, *source, curves.volume);
    if (cancel && *cancel)
        return {};
    if (!curves.speed.isFlat()) {
        signalsmith::stretch::SignalsmithStretch<float> stretch(1234);   // (one seed: the same curves give the same file)
        stretch.presetDefault(2, float(kRate));
        const long long total = std::llround(out.map.resultSeconds() * kRate);
        const double sourceSeconds = out.map.sourceSeconds(), resultSeconds = out.map.resultSeconds();
        // the source's frame for a frame of the result; a loop goes round, else there is silence outside
        auto sourceFrame = [&](long long result) {
            double t = double(result) / kRate, rounds = 0;
            if (curves.loop) {
                rounds = std::floor(t / resultSeconds);
                t -= rounds * resultSeconds;
            } else if (t < 0 || t > resultSeconds) {
                return (long long)std::llround((t < 0 ? t : sourceSeconds + t - resultSeconds) * kRate);
            }
            return (long long)std::llround((rounds * sourceSeconds + out.map.toSource(t)) * kRate);
        };
        auto sampleAt = [&](long long frame, int channel) {
            if (curves.loop)
                frame = ((frame % frames) + frames) % frames;
            else if (frame < 0 || frame >= frames)
                return 0.0f;
            return loud->samples[size_t(frame) * 2 + size_t(channel)];
        };
        constexpr int block = 512;
        const int late = stretch.outputLatency(), early = stretch.inputLatency();
        long long now = -(long long)(late + stretch.blockSamples() * 2);   // the result's frame being worked on: some before 0, to settle
        long long given = sourceFrame(now) + early;                        // the source's frames it has had
        std::vector<float> in[2], made[2];
        const int before = stretch.seekLength();
        for (int c = 0; c < 2; ++c) {
            in[c].resize(size_t(before));
            for (int i = 0; i < before; ++i)
                in[c][size_t(i)] = sampleAt(given - before + i, c);
            made[c].resize(block);
        }
        stretch.seek(in, before, curves.speed.valueAt(0));
        auto result = std::make_shared<Sound>();
        result->samples.assign(size_t(total) * 2, 0.0f);
        // round and round: a little more than one round is made, and what follows the end fades into the start
        constexpr int seam = kRate / 25;
        const long long all = curves.loop ? total + std::min<long long>(seam, total) : total;
        std::vector<float> after(size_t(all - total) * 2);
        while (now - late < all) {
            if (cancel && *cancel)
                return {};
            const long long need = std::max(given, sourceFrame(now + block) + early);
            const int count = int(need - given);
            for (int c = 0; c < 2; ++c) {
                in[c].resize(size_t(count));
                for (int i = 0; i < count; ++i)
                    in[c][size_t(i)] = sampleAt(given + i, c);
            }
            stretch.process(in, count, made, block);
            for (int i = 0; i < block; ++i) {
                const long long at = now + i - late;   // it comes out this much later
                if (at >= 0 && at < all)
                    for (int c = 0; c < 2; ++c)
                        (at < total ? result->samples[size_t(at) * 2 + size_t(c)] : after[size_t(at - total) * 2 + size_t(c)]) = made[c][size_t(i)];
            }
            given = need;
            now += block;
        }
        for (size_t i = 0; i < after.size(); ++i) {
            const float t = float(i / 2) / float(after.size() / 2);
            result->samples[i] = after[i] * (1 - t) + result->samples[i] * t;
        }
        loud = result;
    }
    for (float& x : loud->samples)
        x = rounded(x);
    out.sound = loud;
    return out;
}

bool write(const QString& ffmpeg, const Sound& sound, const QString& path, Format format, QString* why)
{
    QTemporaryDir folder;
    const QString raw = folder.filePath(QStringLiteral("sound.f32"));
    QFile f(raw);
    const qint64 size = qint64(sound.samples.size() * sizeof(float));
    if (!f.open(QIODevice::WriteOnly) || f.write(reinterpret_cast<const char*>(sound.samples.data()), size) != size) {
        *why = f.errorString();
        return false;
    }
    f.close();
    const QStringList input{QStringLiteral("-f"), QStringLiteral("f32le"), QStringLiteral("-ar"), QString::number(kRate), QStringLiteral("-ac"), QStringLiteral("2"),
                            QStringLiteral("-i"), raw};
    QStringList coding;
    switch (format) {
    case Format::Game: {
        QString said;
        if (!runFfmpeg(ffmpeg, QStringList{QStringLiteral("-nostats")} + input + QStringList{QStringLiteral("-af"), QStringLiteral("ebur128"), QStringLiteral("-f"),
                                                                                         QStringLiteral("null"), QStringLiteral("-")}, nullptr, &said, why))
            return false;
        const double gain = std::clamp(-18.0 - loudnessOf(said), -30.0, 30.0);
        coding = {QStringLiteral("-af"), QStringLiteral("volume=%1dB,alimiter=limit=0.84:level=false").arg(gain, 0, 'f', 2), QStringLiteral("-ar"), QStringLiteral("32000"),
                  QStringLiteral("-c:a"), QStringLiteral("libvorbis"), QStringLiteral("-q:a"), QStringLiteral("3")};
        break;
    }
    case Format::Ogg: coding = {QStringLiteral("-c:a"), QStringLiteral("libvorbis"), QStringLiteral("-q:a"), QStringLiteral("6")}; break;
    case Format::Mp3: coding = {QStringLiteral("-c:a"), QStringLiteral("libmp3lame"), QStringLiteral("-q:a"), QStringLiteral("0")}; break;
    case Format::Wav: coding = {QStringLiteral("-c:a"), QStringLiteral("pcm_s16le")}; break;
    }
    // written beside the target first: a failure never leaves half a file in the place of a good one
    const QString part = path + QStringLiteral(".part.") + QFileInfo(path).suffix();
    if (!runFfmpeg(ffmpeg, QStringList{QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error")} + input + coding + QStringList{part}, nullptr, nullptr, why)) {
        QFile::remove(part);
        return false;
    }
    if (QFile::exists(path) && !QFile::remove(path)) {
        QFile::remove(part);
        *why = words("the file is in use");
        return false;
    }
    if (!QFile::rename(part, path)) {
        *why = words("the file is in use");
        return false;
    }
    return true;
}

}  // namespace TrackSound
