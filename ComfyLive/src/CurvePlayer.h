#pragma once
#include "TrackSound.h"

#include <QObject>
#include <QTimer>

#include <memory>

// Plays a TrackSound::Rendered in a loop and takes a new one while it plays (the curves changed): it goes on from the same
// place in the music, with a short crossfade. Positions are the source's seconds.
//
// Quiet while ComfyLive is not the active app, and it opens no sound device in a run without a window.
class CurvePlayer : public QObject
{
    Q_OBJECT
public:
    explicit CurvePlayer(QObject* parent = nullptr);
    ~CurvePlayer() override;

    void setRendered(const TrackSound::Rendered& rendered, double gain = 1.0);
    void setRange(double from, double to);   // plays only this part, round and round; from >= to: the whole track
    void setRepeat(bool repeat);             // off: stops at the end
    void play();
    void pause();
    bool isPlaying() const;
    double position() const;                 // the source's second
    void seek(double sourceSecond);
    void ping(TrackSound::SoundPtr sound);   // a short sound beside the music, at once (a note that is touched)
    void fill(float* out, unsigned frames);  // the next sound, stereo: the device asks for it (a check, without one)

signals:
    void stateChanged(bool playing);
    void positionChanged(double sourceSecond);

private:
    bool openDevice();
    struct Device;
    std::unique_ptr<Device> d_;
    QTimer tick_;
    bool wasPlaying_ = false;
};
