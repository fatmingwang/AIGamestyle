#pragma once
#include <QJsonObject>
#include <QList>
#include <QString>

#include <memory>
#include <vector>

// The curves of one track (the Curves tab, README.md "Curves"): how loud and how fast each moment of it is. Positions go
// from 0 to 1 over the track, so a set of curves fits another take of the same music too. Pure data: no sound, no window.

struct CurvePoint {
    double at = 0;      // 0..1 of the track
    double value = 0;
};

// A smooth line through its points; there is always one at 0 and one at 1.
class Curve
{
public:
    Curve(double neutral, double lowest, double highest);
    double valueAt(double at) const;
    double neutral() const { return neutral_; }
    double lowest() const { return lowest_; }
    double highest() const { return highest_; }
    bool isFlat() const;                                  // neutral all over: the track as it is
    const QList<CurvePoint>& points() const { return points_; }
    void setPoints(QList<CurvePoint> points);             // sorted, kept in range, ends added
    int addPoint(double at, double value);                // its index
    void movePoint(int index, double at, double value);   // stays between its neighbours; the two ends only go up and down
    void removePoint(int index);                          // not the two ends
    void replaceRange(double from, double to, const QList<CurvePoint>& points);   // what is inside goes, what is outside stays
    void tieEnds(int source);                             // both ends get the value of point `source` (0 or the last)

private:
    double neutral_, lowest_, highest_;
    QList<CurvePoint> points_;
};

inline constexpr double kSilentDb = -36.0;   // the bottom of a volume curve is no sound at all

struct PartNote {
    float begin = 0, end = 0;   // seconds
    int key = 60;               // 60: middle C; a drum: which one
    float loud = 0;             // 0..1
};

// One instrument's row: what it is played with, and its own volume.
struct PartCurves {
    QString sound;
    double speed = 1;            // 0.5, 1 or 2: on the beat
    bool muted = false, alone = false;
    Curve volume{0.0, kSilentDb, 9.0};
    std::shared_ptr<const std::vector<PartNote>> notes;   // changed by the user; none: as they were heard
};

class TrackCurves
{
public:
    enum class Shape { Swell, Grow, Fade, Stop, SlowDown, SpeedUp, Reset };
    static constexpr double kSilent = kSilentDb;

    Curve volume{0.0, kSilent, 9.0};    // dB
    Curve speed{1.0, 0.5, 1.5};         // times as fast
    bool loop = true;                   // the track repeats: the two ends of each curve are one value

    bool isFlat() const { return volume.isFlat() && speed.isFlat(); }
    QList<PartCurves> parts;            // the instruments' rows, once they are known; the last is the recording itself
    bool playParts = false;             // the rows are heard, not the recording

    Curve& volumeOf(int part) { return part >= 0 && part < parts.size() ? parts[part].volume : volume; }   // part -1: the whole track
    // seconds: the track's length (how short a "sudden" edge is). part: whose volume (the speed is always everybody's).
    void applyShape(Shape shape, double from, double to, double seconds, int part = -1);
    // Louder or quieter by db over a range, with soft edges (dragging the melody).
    void lift(double from, double to, double db, double seconds, int part = -1);
    void tie();   // when loop: both ends of each curve get the first one's value

    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& json, TrackCurves* out);
};

// Which second of the source plays at which second of the result, from the speed curve.
class TimeMap
{
public:
    TimeMap() = default;
    TimeMap(const Curve& speed, double sourceSeconds);
    double sourceSeconds() const { return source_; }
    double resultSeconds() const { return out_.empty() ? 0.0 : out_.back(); }
    double toResult(double source) const;
    double toSource(double result) const;

private:
    double source_ = 0, step_ = 1;
    std::vector<double> out_;   // the result's second at each step of the source
};
