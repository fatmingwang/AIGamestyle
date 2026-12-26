#include "TrackParts.h"

#include "TrackPlayer.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

#include <algorithm>
#include <cmath>

#ifdef Q_OS_WIN
#include <windows.h>
#undef min
#undef max
#endif

#ifndef COMFYLIVE_MUSIC_SCRIPT
#define COMFYLIVE_MUSIC_SCRIPT "../MusicCurve/instruments.py"
#endif
#ifndef COMFYLIVE_DEFAULT_COMFY_ROOT
#define COMFYLIVE_DEFAULT_COMFY_ROOT "../_comfyui/ComfyUI"
#endif

namespace {

QString words(const char* text) { return QCoreApplication::translate("Curves", text); }
QString script() { return QStringLiteral(COMFYLIVE_MUSIC_SCRIPT); }
QString python() { return QStringLiteral(COMFYLIVE_DEFAULT_COMFY_ROOT) + QStringLiteral("/.venv-music/Scripts/python.exe"); }

bool run(const QStringList& args, const std::atomic<bool>& cancel, QString* why)
{
    if (!TrackParts::isThere(why))
        return false;
    QProcess p;
#ifdef Q_OS_WIN
    p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* a) { a->flags |= CREATE_NO_WINDOW; });
#endif
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("PYTHONIOENCODING"), QStringLiteral("utf-8"));
    p.setProcessEnvironment(env);
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(python(), QStringList{script()} + args);
    while (!p.waitForFinished(100)) {
        if (p.error() == QProcess::FailedToStart || cancel) {
            p.kill();
            p.waitForFinished(3000);
            *why = cancel ? QString() : p.errorString();
            return false;
        }
    }
    if (p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0)
        return true;
    *why = QString::fromUtf8(p.readAll()).trimmed().section(QLatin1Char('\n'), -1).right(400);
    return false;
}

}  // namespace

namespace TrackParts {

QStringList sounds()   // (instruments.py KINDS)
{
    return QStringLiteral("violin,viola,cello,bass,plucked,flute,oboe,clarinet,bassoon,horn,trumpet,trombone,tuba,piano,organ,harp,marimba,glockenspiel,timpani")
        .split(QLatin1Char(','));
}

bool isThere(QString* why)
{
    for (const QString& file : {script(), python()})
        if (!QFileInfo(file).isFile()) {
            *why = words("instruments are not set up on this PC: %1 is missing").arg(QDir::toNativeSeparators(QDir::cleanPath(file)));
            return false;
        }
    return true;
}

Parts read(const QString& ffmpeg, const TrackSound::Sound& track, const QString& folder, const std::atomic<bool>& cancel, QString* why)
{
    const QString kept = folder + QStringLiteral("/parts.json");
    if (!QFileInfo(kept).isFile()) {
        if (!isThere(why))
            return {};
        QDir().mkpath(folder);
        const QString wav = folder + QStringLiteral("/track.wav");
        const bool ok = TrackSound::write(ffmpeg, track, wav, TrackSound::Format::Wav, why) &&
                        run({QStringLiteral("read"), QStringLiteral("--track"), wav, QStringLiteral("--out"), folder}, cancel, why);
        QFile::remove(wav);
        if (!ok)
            return {};
    }
    QFile f(kept);
    Parts out;
    if (f.open(QIODevice::ReadOnly))
        for (const QJsonValue& v : QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("rows")).toArray()) {
            const QJsonObject row = v.toObject();
            Part part;
            part.sound = row.value(QStringLiteral("sound")).toString();
            part.drums = row.value(QStringLiteral("drums")).toBool();
            for (const QJsonValue& n : row.value(QStringLiteral("notes")).toArray()) {
                const QJsonArray a = n.toArray();
                part.notes.push_back({float(a.at(0).toDouble()), float(a.at(1).toDouble()), a.at(2).toInt(), float(a.at(3).toDouble() / 127)});
            }
            out.push_back(part);
        }
    if (out.empty())
        *why = words("could not read %1").arg(QDir::toNativeSeparators(kept));
    return out;
}

QList<PartCurves> firstCurves(const Parts& parts)
{
    QList<PartCurves> out;
    for (const Part& part : parts) {
        PartCurves row;
        row.sound = part.sound;
        out << row;
    }
    PartCurves recording;
    recording.sound = kRecording;
    recording.muted = true;
    return out << recording;
}

std::shared_ptr<const std::vector<Note>> notesOf(const Parts& heard, const QList<PartCurves>& now, int row)
{
    if (row >= 0 && row < now.size() && now[row].notes)
        return now[row].notes;
    return std::make_shared<std::vector<Note>>(row >= 0 && row < int(heard.size()) ? heard[size_t(row)].notes : std::vector<Note>());
}

QString fileOf(int row, const PartCurves& part, const Playing& how)
{
    QString name = QStringLiteral("r%1_%2_x%3").arg(row).arg(part.sound).arg(part.speed);
    if (part.speed != 1)
        name += QStringLiteral("_%1_%2").arg(how.bpm, 0, 'f', 1).arg(how.beats);
    if (part.notes) {
        QCryptographicHash hash(QCryptographicHash::Sha1);
        for (const Note& n : *part.notes) {   // (by value: a Note has no hidden bytes, but say it plainly)
            hash.addData(QByteArrayView(reinterpret_cast<const char*>(&n.begin), sizeof n.begin));
            hash.addData(QByteArrayView(reinterpret_cast<const char*>(&n.end), sizeof n.end));
            hash.addData(QByteArrayView(reinterpret_cast<const char*>(&n.key), sizeof n.key));
            hash.addData(QByteArrayView(reinterpret_cast<const char*>(&n.loud), sizeof n.loud));
        }
        name += QStringLiteral("_n") + QString::fromLatin1(hash.result().toHex().left(12));
    }
    return name + (how.loop ? QStringLiteral("_loop.flac") : QStringLiteral(".flac"));
}

bool play(const QString& ffmpeg, const QString& folder, const QList<PartCurves>& parts, const Playing& how, const std::atomic<bool>& cancel, Sounds* have,
          QString* why)
{
    QStringList args{QStringLiteral("play"), QStringLiteral("--dir"), folder, QStringLiteral("--bpm"), QString::number(how.bpm), QStringLiteral("--beats"),
                     QString::number(how.beats)};
    if (how.loop)
        args << QStringLiteral("--loop");
    QStringList names, lists;
    bool missing = false;
    for (int i = 0; i < parts.size(); ++i) {
        if (parts[i].sound == kRecording)
            continue;
        const QString name = fileOf(i, parts[i], how), path = folder + QLatin1Char('/') + name;
        names << name;
        if (!have->contains(name) && !QFileInfo(path).isFile()) {
            args << QStringLiteral("--part") << QStringLiteral("%1,%2,%3,%4").arg(i).arg(parts[i].sound).arg(parts[i].speed).arg(path);
            if (parts[i].notes) {
                QJsonArray notes;
                for (const Note& n : *parts[i].notes)
                    notes << QJsonArray{n.begin, n.end, n.key, std::clamp(int(std::lround(n.loud * 127)), 1, 127)};
                const QString list = path + QStringLiteral(".json");
                QFile f(list);
                if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(notes).toJson(QJsonDocument::Compact)) < 0) {
                    *why = f.errorString();
                    return false;
                }
                lists << list;
                args << QStringLiteral("--notes") << QStringLiteral("%1,%2").arg(i).arg(list);
            }
            missing = true;
        }
    }
    const bool played = !missing || (isThere(why) && TrackPlayer::ask(python(), script(), args, cancel, why));
    for (const QString& list : lists)
        QFile::remove(list);
    if (!played)
        return false;
    for (const QString& name : names) {
        if (cancel)
            return false;
        if (!have->contains(name)) {
            const TrackSound::SoundPtr sound = TrackSound::read(ffmpeg, folder + QLatin1Char('/') + name, why);
            if (!sound)
                return false;
            have->insert(name, sound);
        }
    }
    // tried sounds stay for a while, so that going back is quick; not for ever
    QFileInfoList old = QDir(folder).entryInfoList({QStringLiteral("r*.flac")}, QDir::Files, QDir::Time);
    for (int i = 24; i < old.size(); ++i)
        if (!names.contains(old[i].fileName()))
            QFile::remove(old[i].filePath());
    return true;
}

bool isHeard(const QList<PartCurves>& parts, int row)
{
    const bool alone = std::any_of(parts.begin(), parts.end(), [](const PartCurves& p) { return p.alone; });
    return alone ? parts[row].alone : !parts[row].muted;
}

TrackSound::SoundPtr mix(const TrackSound::SoundPtr& recording, const QList<PartCurves>& parts, const Playing& how, const Sounds& sounds)
{
    auto out = std::make_shared<TrackSound::Sound>();
    out->samples.assign(recording->samples.size(), 0.0f);
    for (int i = 0; i < parts.size(); ++i) {
        if (!isHeard(parts, i))
            continue;
        const TrackSound::SoundPtr sound = parts[i].sound == kRecording ? recording : sounds.value(fileOf(i, parts[i], how));
        if (!sound)
            return nullptr;
        TrackSound::add(*out, *sound, parts[i].volume);
    }
    for (float& x : out->samples)
        x = TrackSound::rounded(x);
    return out;
}

std::vector<Note> notesAt(const std::vector<Note>& notes, double speed, double bar)
{
    if (speed == 1 || bar <= 0)
        return notes;
    std::vector<Note> out;
    for (const Note& n : notes) {
        const double number = std::floor((n.begin + 0.02) / bar), first = number * bar, inside = std::max(0.0, n.begin - first), length = n.end - n.begin;
        if (speed == 2) {
            for (int k : {0, 1})
                out.push_back({float(first + inside / 2 + k * bar / 2), float(first + (inside + length) / 2 + k * bar / 2), n.key, n.loud});
        } else if (inside < bar / 2 - 0.02) {
            out.push_back({float(first + inside * 2), float(first + (inside + length) * 2), n.key, n.loud});
        }
    }
    return out;
}

}  // namespace TrackParts
