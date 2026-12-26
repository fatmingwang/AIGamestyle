#include "TrackCurves.h"

#include <QJsonArray>

#include <algorithm>
#include <cmath>

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kNear = 1e-6;
}  // namespace

Curve::Curve(double neutral, double lowest, double highest)
    : neutral_(neutral), lowest_(lowest), highest_(highest), points_{{0.0, neutral}, {1.0, neutral}}
{
}

double Curve::valueAt(double at) const
{
    if (at <= points_.first().at)
        return points_.first().value;
    if (at >= points_.last().at)
        return points_.last().value;
    const auto next = std::upper_bound(points_.begin(), points_.end(), at, [](double a, const CurvePoint& p) { return a < p.at; });
    const CurvePoint& b = *next;
    const CurvePoint& a = *(next - 1);
    const double t = b.at - a.at < 1e-12 ? 1.0 : (at - a.at) / (b.at - a.at);
    return a.value + (b.value - a.value) * (0.5 - 0.5 * std::cos(kPi * t));   // flat at each point: no corners to hear
}

bool Curve::isFlat() const
{
    return std::all_of(points_.begin(), points_.end(), [this](const CurvePoint& p) { return std::abs(p.value - neutral_) < 1e-4; });
}

void Curve::setPoints(QList<CurvePoint> points)
{
    QList<CurvePoint> kept;
    for (CurvePoint p : points) {
        if (!std::isfinite(p.at) || !std::isfinite(p.value))
            continue;
        kept << CurvePoint{std::clamp(p.at, 0.0, 1.0), std::clamp(p.value, lowest_, highest_)};
    }
    std::stable_sort(kept.begin(), kept.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.at < b.at; });
    if (kept.isEmpty())
        kept << CurvePoint{0.0, neutral_};
    if (kept.first().at > kNear)
        kept.prepend({0.0, kept.first().value});
    kept.first().at = 0.0;
    if (kept.last().at < 1.0 - kNear)
        kept.append({1.0, kept.last().value});
    kept.last().at = 1.0;
    if (kept.size() == 1)
        kept.append({1.0, kept.first().value});
    points_ = kept;
}

int Curve::addPoint(double at, double value)
{
    at = std::clamp(at, 0.0, 1.0);
    if (at <= kNear || at >= 1.0 - kNear) {   // there is one already
        const int end = at <= kNear ? 0 : int(points_.size()) - 1;
        points_[end].value = std::clamp(value, lowest_, highest_);
        return end;
    }
    int index = 1;
    while (points_[index].at < at)
        ++index;
    points_.insert(index, {at, std::clamp(value, lowest_, highest_)});
    return index;
}

void Curve::movePoint(int index, double at, double value)
{
    if (index < 0 || index >= points_.size())
        return;
    if (index > 0 && index < points_.size() - 1)
        points_[index].at = std::clamp(at, points_[index - 1].at + kNear, std::max(points_[index - 1].at + kNear, points_[index + 1].at - kNear));
    points_[index].value = std::clamp(value, lowest_, highest_);
}

void Curve::removePoint(int index)
{
    if (index > 0 && index < points_.size() - 1)
        points_.removeAt(index);
}

void Curve::replaceRange(double from, double to, const QList<CurvePoint>& points)
{
    from = std::clamp(from, 0.0, 1.0);
    to = std::clamp(to, from, 1.0);
    const CurvePoint before{from, valueAt(from)}, after{to, valueAt(to)};
    QList<CurvePoint> out;
    for (const CurvePoint& p : points_)
        if (p.at < from - kNear)
            out << p;
    if (from > kNear)
        out << before;
    for (const CurvePoint& p : points)
        if (p.at >= from - kNear && p.at <= to + kNear)
            out << p;
    if (to < 1.0 - kNear)
        out << after;
    for (const CurvePoint& p : points_)
        if (p.at > to + kNear)
            out << p;
    setPoints(out);
}

void Curve::tieEnds(int source)
{
    const double value = source == 0 ? points_.first().value : points_.last().value;
    points_.first().value = points_.last().value = value;
}

void TrackCurves::applyShape(Shape shape, double from, double to, double seconds, int part)
{
    Curve& volume = volumeOf(part);
    if (to - from < kNear || seconds <= 0)
        return;
    const double edge = std::min(0.012 / seconds, (to - from) / 8);   // 12 ms: sudden, and no click
    const double soft = std::min(0.15 / seconds, (to - from) / 8);
    const double v0 = volume.valueAt(from), v1 = volume.valueAt(to), s0 = speed.valueAt(from);
    const double middle = (from + to) / 2;
    switch (shape) {
    case Shape::Swell:   // up to the middle and down again
        volume.replaceRange(from, to, {{middle, std::max(v0, v1) + 6}});
        break;
    case Shape::Grow:    // starts quiet, ends loud
        volume.replaceRange(from, to, {{from + soft, v0 - 12}, {to - soft, v1 + 3}});
        break;
    case Shape::Fade:    // ends quiet
        volume.replaceRange(from, to, {{to - soft, v1 - 15}});
        break;
    case Shape::Stop:    // the last quarter is silent
        volume.replaceRange(from, to, {{to - (to - from) / 4, v0}, {to - (to - from) / 4 + edge, kSilent}, {to - edge, kSilent}});
        break;
    case Shape::SlowDown:   // slower and slower, then at once the speed from before
        speed.replaceRange(from, to, {{to - soft, s0 * 0.7}});
        break;
    case Shape::SpeedUp:
        speed.replaceRange(from, to, {{to - soft, s0 * 1.25}});
        break;
    case Shape::Reset:
        volume.replaceRange(from, to, {{from + soft, 0.0}, {to - soft, 0.0}});
        if (part < 0)
            speed.replaceRange(from, to, {{from + soft, 1.0}, {to - soft, 1.0}});
        if (from <= kNear && to >= 1 - kNear) {   // the whole track: nothing is left of the curves
            volume.setPoints({{0.0, 0.0}, {1.0, 0.0}});
            if (part < 0)
                speed.setPoints({{0.0, 1.0}, {1.0, 1.0}});
        }
        break;
    }
    tie();
}

void TrackCurves::lift(double from, double to, double db, double seconds, int part)
{
    Curve& volume = volumeOf(part);
    if (to - from < kNear || seconds <= 0)
        return;
    const double soft = std::min(0.12 / seconds, (to - from) / 4);
    QList<CurvePoint> inside{{from + soft, volume.valueAt(from + soft) + db}};
    for (const CurvePoint& p : volume.points())
        if (p.at > from + soft + kNear && p.at < to - soft - kNear)
            inside << CurvePoint{p.at, p.value + db};
    inside << CurvePoint{to - soft, volume.valueAt(to - soft) + db};
    volume.replaceRange(from, to, inside);
    tie();
}

void TrackCurves::tie()
{
    if (!loop)
        return;
    volume.tieEnds(0);
    speed.tieEnds(0);
    for (PartCurves& part : parts)
        part.volume.tieEnds(0);
}

QJsonObject TrackCurves::toJson() const
{
    auto list = [](const Curve& curve) {
        QJsonArray out;
        for (const CurvePoint& p : curve.points())
            out << QJsonArray{std::round(p.at * 1e7) / 1e7, std::round(p.value * 1e4) / 1e4};
        return out;
    };
    QJsonArray rows;
    for (const PartCurves& part : parts) {
        QJsonObject row{{QStringLiteral("sound"), part.sound}, {QStringLiteral("speed"), part.speed}, {QStringLiteral("muted"), part.muted},
                            {QStringLiteral("alone"), part.alone}, {QStringLiteral("volume"), list(part.volume)}};
        if (part.notes) {
            QJsonArray notes;
            for (const PartNote& n : *part.notes)
                notes << QJsonArray{std::round(n.begin * 1e4) / 1e4, std::round(n.end * 1e4) / 1e4, n.key, std::round(n.loud * 1e3) / 1e3};
            row.insert(QStringLiteral("notes"), notes);
        }
        rows << row;
    }
    return {{QStringLiteral("parts"), rows}, {QStringLiteral("playParts"), playParts}, {QStringLiteral("kind"), QStringLiteral("ComfyLive curves")}, {QStringLiteral("loop"), loop},
            {QStringLiteral("volume"), list(volume)}, {QStringLiteral("speed"), list(speed)}};
}

bool TrackCurves::fromJson(const QJsonObject& json, TrackCurves* out)
{
    if (json.value(QStringLiteral("kind")).toString() != QStringLiteral("ComfyLive curves"))
        return false;
    TrackCurves made;
    made.loop = json.value(QStringLiteral("loop")).toBool(true);
    auto points = [](const QJsonValue& list) {
        QList<CurvePoint> out;
        for (const QJsonValue& p : list.toArray())
            if (p.toArray().size() == 2)
                out << CurvePoint{p.toArray().at(0).toDouble(), p.toArray().at(1).toDouble()};
        return out;
    };
    for (const QJsonValue& v : json.value(QStringLiteral("parts")).toArray()) {
        const QJsonObject row = v.toObject();
        PartCurves part;
        part.sound = row.value(QStringLiteral("sound")).toString();
        const double speed = row.value(QStringLiteral("speed")).toDouble(1);
        part.speed = speed == 0.5 || speed == 2 ? speed : 1;
        part.muted = row.value(QStringLiteral("muted")).toBool();
        part.alone = row.value(QStringLiteral("alone")).toBool();
        part.volume.setPoints(points(row.value(QStringLiteral("volume"))));
        if (row.value(QStringLiteral("notes")).isArray()) {
            auto notes = std::make_shared<std::vector<PartNote>>();
            for (const QJsonValue& n : row.value(QStringLiteral("notes")).toArray()) {
                const QJsonArray a = n.toArray();
                if (a.size() == 4)
                    notes->push_back({float(a.at(0).toDouble()), float(a.at(1).toDouble()), std::clamp(a.at(2).toInt(), 0, 127), float(a.at(3).toDouble())});
            }
            part.notes = notes;
        }
        made.parts << part;
    }
    made.playParts = !made.parts.isEmpty() && json.value(QStringLiteral("playParts")).toBool();
    for (auto [name, curve] : {std::pair{QStringLiteral("volume"), &made.volume}, std::pair{QStringLiteral("speed"), &made.speed}}) {
        const QList<CurvePoint> read = points(json.value(name));
        if (!read.isEmpty())
            curve->setPoints(read);
    }
    made.tie();
    *out = made;
    return true;
}

TimeMap::TimeMap(const Curve& speed, double sourceSeconds)
    : source_(sourceSeconds)
{
    const int steps = std::max(64, int(sourceSeconds * 200));   // 5 ms
    step_ = sourceSeconds / steps;
    out_.resize(size_t(steps) + 1);
    for (int i = 0; i < steps; ++i)
        out_[size_t(i) + 1] = out_[size_t(i)] + step_ / std::max(0.05, speed.valueAt((i + 0.5) / steps));
}

double TimeMap::toResult(double source) const
{
    if (out_.empty())
        return 0;
    const double at = std::clamp(source / step_, 0.0, double(out_.size() - 1));
    const size_t i = std::min(size_t(at), out_.size() - 2);
    return out_[i] + (out_[i + 1] - out_[i]) * (at - double(i));
}

double TimeMap::toSource(double result) const
{
    if (out_.empty())
        return 0;
    result = std::clamp(result, 0.0, out_.back());
    const size_t next = std::clamp<size_t>(size_t(std::upper_bound(out_.begin(), out_.end(), result) - out_.begin()), 1, out_.size() - 1);
    return (double(next - 1) + (result - out_[next - 1]) / (out_[next] - out_[next - 1])) * step_;
}
