#pragma once
#include "TrackCurves.h"

#include <QString>
#include <QStringList>

#include <atomic>
#include <memory>
#include <vector>

// The sound side of the Curves tab: reads a track (ffmpeg), plays the curves into it, listens to it (its loudness, its
// tune, its tempo) and writes the result. No window; everything here may run on a worker thread.
namespace TrackSound {

constexpr int kRate = 48000;

struct Sound {   // stereo, one float after the other
    std::vector<float> samples;
    double seconds() const { return double(samples.size() / 2) / kRate; }
    size_t frames() const { return samples.size() / 2; }
};
using SoundPtr = std::shared_ptr<const Sound>;

struct Rendered {
    SoundPtr sound;
    TimeMap map;        // its seconds and the source's
};

struct Heard {   // what is drawn, 20 times a second of the source
    static constexpr int kPerSecond = 20;
    std::vector<float> loudness;   // 0..1
    std::vector<float> peak;       // 0..1
    std::vector<float> tune;       // the melody's note (60 = middle C, halves between); 0: none heard
    double bpm = 120;
};

SoundPtr read(const QString& ffmpeg, const QString& path, QString* why);
Heard listen(const Sound& sound);
void add(Sound& to, const Sound& from, const Curve& volume);   // from, as loud as its curve says, on top of what is there
SoundPtr tone(int key);                                         // a short plain note, to hear what is dragged
float rounded(float x);                                         // a peak over the top, without a harsh cut
// The curves played into the sound. Flat curves give the sound itself. The pitch stays when the speed changes. Null when cancelled.
Rendered render(SoundPtr source, const TrackCurves& curves, const std::atomic<bool>* cancel = nullptr);

enum class Format { Game, Ogg, Mp3, Wav };   // Game: OGG, 32 kHz, -18 LUFS (TOMS tools/audio/make_game_music.py)
bool write(const QString& ffmpeg, const Sound& sound, const QString& path, Format format, QString* why);

}  // namespace TrackSound
