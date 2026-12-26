#pragma once
#include "TrackSound.h"

#include <QHash>
#include <QString>
#include <QStringList>

// The instruments of a track (the Curves tab's rows). ../../MusicCurve/instruments.py does the work, in the ComfyUI folder's
// .venv-music: it hears the notes, sorted by instrument, and plays each row again with recorded instruments, one sound file a
// row. Here they are asked for, kept in a folder of the track, and mixed as their curves say.
namespace TrackParts {

using Note = PartNote;
struct Part {
    QString sound;              // what it is played with until the user chooses
    bool drums = false;
    std::vector<Note> notes;
};
using Parts = std::vector<Part>;

inline const QString kRecording = QStringLiteral("recording");   // the row that is the track itself, as it was recorded
QStringList sounds();                                            // what a row can be played with, but drums and the recording

bool isThere(QString* why);     // the Python, the script
// From folder/parts.json, or heard now (some seconds). Empty: why.
Parts read(const QString& ffmpeg, const TrackSound::Sound& track, const QString& folder, const std::atomic<bool>& cancel, QString* why);
QList<PartCurves> firstCurves(const Parts& parts);               // each row as heard, and the recording, off

// A row's notes: the user's, else as heard. Never null; empty for the recording.
std::shared_ptr<const std::vector<Note>> notesOf(const Parts& heard, const QList<PartCurves>& now, int row);

struct Playing {                // what the rows' sounds depend on, besides themselves
    double bpm = 120;
    int beats = 4;
    bool loop = true;
};
using Sounds = QHash<QString, TrackSound::SoundPtr>;             // by file name
QString fileOf(int row, const PartCurves& part, const Playing& how);
// The rows' sounds that are not in have: from the folder, or played now. False: why.
bool play(const QString& ffmpeg, const QString& folder, const QList<PartCurves>& parts, const Playing& how, const std::atomic<bool>& cancel, Sounds* have,
          QString* why);
bool isHeard(const QList<PartCurves>& parts, int row);           // not muted, and no other row is listened to alone
// All rows together. Null: a sound is missing.
TrackSound::SoundPtr mix(const TrackSound::SoundPtr& recording, const QList<PartCurves>& parts, const Playing& how, const Sounds& sounds);
// The notes where the row's speed puts them (as instruments.py at_speed does), for the picture.
std::vector<Note> notesAt(const std::vector<Note>& notes, double speed, double bar);

}  // namespace TrackParts
