#include "CurveView.h"

#include <QEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
constexpr int kTime = 30, kPartLane = 18, kRuler = kTime + kPartLane, kGap = 6, kBar = 16;
constexpr double kMiddle = 0.6;
const QColor kBack(24, 26, 32), kRowBack(32, 35, 43), kText(205, 210, 222), kDim(135, 142, 158), kGrid(52, 56, 67), kGridBar(78, 84, 100);
const QColor kTune(255, 186, 92), kWave(70, 78, 98), kVolume(104, 200, 255), kSpeed(150, 226, 140), kPart(255, 255, 255, 26), kPlay(255, 92, 92), kChosen(255, 224, 120);
const QColor kRows[] = {{235, 150, 190}, {150, 226, 200}, {190, 170, 255}, {255, 170, 120}, {160, 200, 120}, {120, 190, 235}, {225, 205, 120}, {200, 200, 210}, {235, 140, 140}};

bool same(const Curve& a, const Curve& b)
{
    return std::equal(a.points().begin(), a.points().end(), b.points().begin(), b.points().end(),
                      [](const CurvePoint& x, const CurvePoint& y) { return x.at == y.at && x.value == y.value; });
}
}  // namespace

CurveView::CurveView(QWidget* parent)
    : QWidget(parent), bar_(new QScrollBar(Qt::Horizontal, this))
{
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::StrongFocus);
    connect(bar_, &QScrollBar::valueChanged, this, [this](int v) {
        first_ = v / 10000.0;
        redraw();
    });
    layoutBar();
}

void CurveView::setTrack(const TrackSound::Heard& heard, double seconds)
{
    heard_ = heard;
    seconds_ = seconds;
    from_ = to_ = playhead_ = first_ = 0;
    shown_ = 1;
    drag_ = Drag::None;
    hotPoint_ = dragPoint_ = -1;
    layoutBar();
    redraw();
}

void CurveView::setCurves(const TrackCurves& curves)
{
    const TrackCurves was = std::exchange(curves_, curves);
    const bool rows = curves.parts.size() != was.parts.size();
    if (hasCurve(hotRow_) && !rows)
        redrawRow(hotRow_);
    drag_ = Drag::None;
    hotPoint_ = dragPoint_ = -1;
    if (rows) {
        active_ = -1;
        updateGeometry();
        emit rowsMoved();
        redraw();
        return;
    }
    // which rows look different? (muted, alone: that can change every row's colour)
    bool all = curves.playParts != was.playParts;
    for (int i = 0; i < curves.parts.size(); ++i)
        all = all || curves.parts[i].muted != was.parts[i].muted || curves.parts[i].alone != was.parts[i].alone;
    if (all) {
        redraw();
        return;
    }
    if (!same(curves.volume, was.volume))
        redrawRow(Row::Volume);
    if (!same(curves.speed, was.speed))
        redrawRow(Row::Speed);
    for (int i = 0; i < curves.parts.size(); ++i)
        if (curves.parts[i].notes != was.parts[i].notes || curves.parts[i].speed != was.parts[i].speed || !same(curves.parts[i].volume, was.parts[i].volume))
            redrawRow(Row(int(Row::First) + i));
}

void CurveView::redrawRow(Row row)
{
    if (row == Row::Volume || row == Row::Tune)
        dirty_ += rowRect(Row::Tune).united(rowRect(Row::Volume)).adjusted(-8, 0, 8, 1).toAlignedRect();
    else if (row != Row::None)
        dirty_ += rowRect(row).adjusted(-8, 0, 8, 1).toAlignedRect();
    update();
}

QRegion CurveView::markerRegion() const
{
    if (seconds_ <= 0)
        return {};
    const int x = int(xOf(playhead_ / seconds_));
    return QRegion(std::clamp(x - 100, 0, std::max(0, width() - 200)), 0, 200, kTime + 4) + QRect(x - 8, 0, 16, height());
}

void CurveView::setParts(const TrackParts::Parts& parts)
{
    parts_ = parts;
    active_ = -1;
    updateGeometry();
    redraw();
    emit rowsMoved();
}

void CurveView::setActivePart(int row)
{
    row = row >= 0 && row < curves_.parts.size() ? row : -1;
    if (row == active_)
        return;
    if (active_ >= 0)
        redrawRow(Row(int(Row::First) + active_));
    active_ = row;
    if (active_ >= 0)
        redrawRow(Row(int(Row::First) + active_));
    emit activeChanged();
}

QSize CurveView::minimumSizeHint() const { return {640, kRuler + 190 + int(curves_.parts.size()) * (48 + kGap)}; }

QRect CurveView::rowsArea() const { return {0, kRuler, width(), height() - kRuler - kBar}; }

QColor CurveView::rowColour(int row) { return kRows[size_t(row) % std::size(kRows)]; }

QRect CurveView::partHeader(int row) const
{
    const QRectF r = rowRect(Row(int(Row::First) + row));
    return QRect(0, int(r.top()), kLeft - 40, int(r.height()));
}

QList<CurveView::Row> CurveView::curveRows() const
{
    QList<Row> out{Row::Volume, Row::Speed};
    for (int i = 0; i < curves_.parts.size(); ++i)
        out << Row(int(Row::First) + i);
    return out;
}

double CurveView::bottom() const { return rowRect(curveRows().last()).bottom(); }

void CurveView::seekTo(double at, Qt::KeyboardModifiers keys)
{
    at = std::min(snapped(at, keys), 1 - 0.01 / seconds_);
    if (hasSelection() && (at < from_ || at >= to_))   // away from the chosen part: it would jump back there
        setSelection(0, 0);
    playhead_ = at * seconds_;
    update();
    emit windowMoved();
    emit seekWanted(playhead_);
}

bool CurveView::nearMarker(QPointF p) const { return seconds_ > 0 && p.y() < rowRect(Row::Tune).bottom() && std::abs(p.x() - xOf(playhead_ / seconds_)) < 6; }

void CurveView::setBars(double bpm, int beatsPerBar)
{
    bpm_ = std::max(20.0, bpm);
    beats_ = std::max(1, beatsPerBar);
    redraw();
}

void CurveView::setPlayhead(double seconds, bool follow)
{
    const QRegion before = markerRegion();
    playhead_ = seconds;
    if (follow && shown_ < 1 && seconds_ > 0 && drag_ == Drag::None) {
        const double at = seconds / seconds_;
        if (at < first_ || at > first_ + shown_ * 0.95) {
            first_ = std::clamp(at - shown_ * 0.05, 0.0, 1.0 - shown_);
            layoutBar();
            redraw();
        }
    }
    update(before + markerRegion());
    emit windowMoved();
}

void CurveView::setSelection(double from, double to)
{
    from_ = std::clamp(from, 0.0, 1.0);
    to_ = std::clamp(to, 0.0, 1.0);
    if (to_ <= from_)
        from_ = to_ = 0;
    update();
    emit selectionChanged();
}

void CurveView::setEmptyText(const QString& text)
{
    emptyText_ = text;
    redraw();
}

void CurveView::zoomTo(double from, double shown)
{
    shown_ = std::clamp(shown, 0.001, 1.0);
    first_ = std::clamp(from, 0.0, 1.0 - shown_);
    layoutBar();
    redraw();
}

void CurveView::zoom(double factor, double aroundX)
{
    if (seconds_ <= 0)
        return;
    const double x = aroundX < 0 ? kLeft + (width() - kLeft - kRight) / 2.0 : aroundX;
    const double at = atOf(x), part = (at - first_) / shown_;
    shown_ = factor <= 0 ? 1.0 : std::clamp(shown_ / factor, std::min(1.0, 2.0 / seconds_), 1.0);
    first_ = std::clamp(at - part * shown_, 0.0, 1.0 - shown_);
    layoutBar();
    redraw();
}

void CurveView::layoutBar()
{
    const QSignalBlocker quiet(bar_);
    bar_->setGeometry(kLeft, height() - kBar, std::max(10, width() - kLeft - kRight), kBar);
    bar_->setRange(0, int(std::lround((1 - shown_) * 10000)));
    bar_->setPageStep(int(shown_ * 10000));
    bar_->setSingleStep(std::max(1, int(shown_ * 1000)));
    bar_->setValue(int(std::lround(first_ * 10000)));
    bar_->setVisible(seconds_ > 0 && shown_ < 1);
}

QRectF CurveView::rowRect(Row row) const
{
    // the instruments need room for their controls; the three rows of the whole track share the rest
    const int rows = int(curves_.parts.size());
    const double w = std::max(10, width() - kLeft - kRight), all = std::max(90, height() - kRuler - (3 + rows) * kGap - kBar);
    const double each = rows ? std::max(48.0, all * 0.62 / rows) : 0, h = std::max(90.0, all - each * rows);
    const double tune = h * 0.40, volume = h * 0.32, speed = h - tune - volume;
    switch (row) {
    case Row::Time: return {double(kLeft), 0.0, w, double(kTime)};
    case Row::Part: return {double(kLeft), double(kTime), w, double(kPartLane)};
    case Row::Tune: return {double(kLeft), double(kRuler), w, tune};
    case Row::Volume: return {double(kLeft), kRuler + tune + kGap, w, volume};
    case Row::Speed: return {double(kLeft), kRuler + tune + volume + 2 * kGap, w, speed};
    case Row::None: return {};
    default: return {double(kLeft), kRuler + h + 3 * kGap + partOf(row) * (each + kGap), w, each};
    }
}

CurveView::Row CurveView::rowAt(QPointF p) const
{
    for (Row row : QList<Row>{Row::Time, Row::Part, Row::Tune} + curveRows())
        if (rowRect(row).adjusted(-6, 0, 6, kGap / 2.0).contains(p))
            return row;
    return Row::None;
}

double CurveView::xOf(double at) const { return kLeft + (at - first_) / shown_ * (width() - kLeft - kRight); }
double CurveView::atOf(double x) const { return std::clamp(first_ + (x - kLeft) / std::max(1, width() - kLeft - kRight) * shown_, 0.0, 1.0); }

double CurveView::yOf(const Curve& curve, const QRectF& r, double value) const
{
    // "as it was" is always at 60 % of the height: room to drag on both sides, also in a small row
    const double part = value >= curve.neutral() ? kMiddle + (1 - kMiddle) * (value - curve.neutral()) / (curve.highest() - curve.neutral())
                                                 : kMiddle * (value - curve.lowest()) / (curve.neutral() - curve.lowest());
    return r.bottom() - 6 - part * (r.height() - 12);
}

double CurveView::valueOf(const Curve& curve, const QRectF& r, double y) const
{
    if (std::abs(y - yOf(curve, r, curve.neutral())) < 2.5)   // near the middle line: exactly on it, so "as it was" is easy to find again
        return curve.neutral();
    const double part = std::clamp((r.bottom() - 6 - y) / std::max(1.0, r.height() - 12), 0.0, 1.0);
    return part >= kMiddle ? curve.neutral() + (part - kMiddle) / (1 - kMiddle) * (curve.highest() - curve.neutral())
                           : curve.lowest() + part / kMiddle * (curve.neutral() - curve.lowest());
}

int CurveView::pointAt(Row row, QPointF p) const
{
    const QRectF r = rowRect(row);
    const Curve& curve = curveOf(row);
    int best = -1;
    double near = 10;
    for (int i = 0; i < curve.points().size(); ++i) {
        const CurvePoint& c = curve.points()[i];
        const double d = std::hypot(xOf(c.at) - p.x(), yOf(curve, r, c.value) - p.y());
        if (d < near) {
            near = d;
            best = i;
        }
    }
    return best;
}

double CurveView::snapped(double at, Qt::KeyboardModifiers keys) const
{
    if (keys & Qt::AltModifier || seconds_ <= 0)
        return at;
    const double beat = 60.0 / bpm_ / seconds_, to = std::round(at / beat) * beat;
    if (at > 1 - beat / 3)
        return 1.0;
    return std::clamp(to, 0.0, 1.0);
}

QString CurveView::valueText(Row row, double value) const
{
    if (row != Row::Speed)
        return value <= TrackCurves::kSilent + 0.01 ? tr("silent") : QStringLiteral("%1%2 dB").arg(value > 0.05 ? QStringLiteral("+") : QString()).arg(value, 0, 'f', 1);
    return QStringLiteral("%1 %").arg(int(std::lround(value * 100)));
}

void CurveView::changed(Row row, bool finished)
{
    redrawRow(row);
    emit edited(curves_, finished);
}

// ---- drawing ----

void CurveView::drawCurve(QPainter& p, Row row, const QColor& colour) const
{
    const QRectF r = rowRect(row);
    const Curve& curve = curveOf(row);
    const double middle = yOf(curve, r, curve.neutral());
    p.setPen(QPen(kGridBar, 1, Qt::DashLine));
    p.drawLine(QPointF(r.left(), middle), QPointF(r.right(), middle));
    QPainterPath line;
    for (double x = r.left(); x <= r.right() + 0.5; x += 2) {
        const QPointF q(x, yOf(curve, r, curve.valueAt(atOf(x))));
        x == r.left() ? line.moveTo(q) : line.lineTo(q);
    }
    QPainterPath area = line;
    area.lineTo(r.right(), middle);
    area.lineTo(r.left(), middle);
    area.closeSubpath();
    QColor soft = colour;
    soft.setAlpha(48);
    p.save();
    p.setClipRect(r, Qt::IntersectClip);
    p.fillPath(area, soft);
    p.setPen(QPen(colour, 2));
    p.drawPath(line);
    p.restore();
    for (int i = 0; i < curve.points().size(); ++i) {
        const CurvePoint& c = curve.points()[i];
        const double x = xOf(c.at);
        if (x < r.left() - 1 || x > r.right() + 1)
            continue;
        const bool hot = hotRow_ == row && hotPoint_ == i;
        p.setPen(QPen(kBack, 1.5));
        p.setBrush(hot ? QColor(Qt::white) : colour);
        p.drawEllipse(QPointF(x, yOf(curve, r, c.value)), hot ? 6.0 : 4.5, hot ? 6.0 : 4.5);
        p.setBrush(Qt::NoBrush);
    }
}

// What the instrument plays, small, behind its curve: high notes high, strong ones bright.
void CurveView::drawNotes(QPainter& p, int part, const QColor& colour) const
{
    const QRectF r = rowRect(Row(int(Row::First) + part)).adjusted(0, 4, 0, -4);
    p.save();
    p.setClipRect(r, Qt::IntersectClip);
    if (part >= int(parts_.size())) {   // the recording: its loudness
        const int count = int(heard_.peak.size());
        QColor c = colour;
        c.setAlpha(70);
        for (int t = 0; t < count; ++t) {
            const double x = xOf(double(t) / count), h = heard_.peak[size_t(t)] * r.height() / 2;
            if (x > r.left() - 20 && x < r.right() + 1)
                p.fillRect(QRectF(x, r.center().y() - h, xOf(double(t + 1) / count) - x + 0.6, 2 * h), c);
        }
        p.restore();
        return;
    }
    const std::vector<TrackParts::Note> notes = TrackParts::notesAt(*TrackParts::notesOf(parts_, curves_.parts, part), curves_.parts[part].speed, 60 / bpm_ * beats_);
    int low = 127, high = 0;
    for (const TrackParts::Note& n : notes) {
        low = std::min(low, n.key);
        high = std::max(high, n.key);
    }
    const double step = r.height() / std::max(6, high - low + 1), thick = std::clamp(step, 2.0, 5.0);
    for (const TrackParts::Note& n : notes) {
        const double x = xOf(n.begin / seconds_), end = xOf(n.end / seconds_);
        if (end < r.left() || x > r.right())
            continue;
        QColor c = colour;
        c.setAlphaF(float(std::clamp(0.12 + 0.5 * n.loud, 0.1, 0.7)));
        p.fillRect(QRectF(x, r.bottom() - (n.key - low + 0.5) * step - thick / 2, std::max(2.0, end - x - 1), thick), c);
    }
    p.restore();
}

void CurveView::drawStill(QPainter& p, const QRegion& region) const
{
    p.fillRect(rect(), kBack);
    if (seconds_ <= 0) {
        p.setPen(kText);
        p.drawText(rect().adjusted(30, 30, -30, -30), Qt::AlignCenter | Qt::TextWordWrap, emptyText_);
        return;
    }
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF time = rowRect(Row::Time), lane = rowRect(Row::Part), tune = rowRect(Row::Tune);
    QList<Row> rows;
    for (Row row : QList<Row>{Row::Tune} + curveRows())
        if (region.intersects(rowRect(row).toAlignedRect()))
            rows << row;
    for (Row row : rows)
        p.fillRect(rowRect(row), partOf(row) >= 0 && partOf(row) == active_ ? kRowBack.lighter(130) : kRowBack);
    p.fillRect(time, kRowBack);
    p.fillRect(lane, QColor(44, 46, 52));

    // bars and beats
    const double beat = 60.0 / bpm_ / seconds_, pixels = beat / shown_ * tune.width();
    int every = 1;   // a number at each bar, or each 2nd, 4th ...
    const int wide = fontMetrics().horizontalAdvance(QStringLiteral("0000"));
    while (pixels * beats_ * every < wide)
        every *= 2;
    for (int i = int(std::ceil(first_ / beat - 1e-6)); i * beat <= std::min(1.0, first_ + shown_) + 1e-9; ++i) {
        const bool bar = i % beats_ == 0;
        if (!bar && pixels < 9)
            continue;
        if (bar && every > 1 && (i / beats_) % every != 0)
            continue;
        const double x = xOf(i * beat);
        p.setPen(QPen(bar ? kGridBar : kGrid, 1));
        for (Row row : rows)
            p.drawLine(QPointF(x, rowRect(row).top()), QPointF(x, rowRect(row).bottom()));
        if (bar) {
            p.setPen(kDim);
            p.drawText(QRectF(x + 3, 0, 80, time.height()), Qt::AlignLeft | Qt::AlignVCenter, QString::number(i / beats_ + 1));
        }
    }

    // the sound and the tune in it, as loud as the volume curve makes them
    p.save();
    const int count = rows.contains(Row::Tune) ? int(heard_.loudness.size()) : 0;
    auto gain = [this, count](int t) {
        const double db = curves_.volume.valueAt((t + 0.5) / count);
        return db <= TrackCurves::kSilent + 0.01 ? 0.0 : std::pow(10.0, db / 20);
    };
    if (count > 0) {
        const double wide1 = std::max(1.0, tune.width() / (shown_ * count));
        const int begin = std::max(0, int(first_ * count) - 1), end = std::min(count, int((first_ + shown_) * count) + 2);
        for (int t = begin; t < end; ++t) {
            const double h = std::min(1.0, heard_.peak[size_t(t)] * gain(t)) * tune.height() * 0.46;
            p.fillRect(QRectF(xOf(double(t) / count), tune.center().y() - h, wide1 + 0.6, 2 * h), kWave);
        }
        float low = 200, high = 0;
        for (float n : heard_.tune)
            if (n > 0) {
                low = std::min(low, n);
                high = std::max(high, n);
            }
        if (high > 0) {
            low = std::min(low, high - 12) - 1.5f;
            high += 1.5f;
            auto y = [&](double n) { return tune.bottom() - (n - low) / (high - low) * tune.height(); };
            static const char* const names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
            for (int n = int(std::ceil(low)); n <= int(high); ++n)
                if (n % 12 == 0 || n % 12 == 7) {   // C and G
                    p.setPen(QPen(kGrid, 1));
                    p.drawLine(QPointF(tune.left(), y(n)), QPointF(tune.right(), y(n)));
                    p.setPen(kDim);
                    p.drawText(QRectF(0, y(n) - 9, kLeft - 6, 18), Qt::AlignRight | Qt::AlignVCenter, QString::fromLatin1(names[n % 12]) + QString::number(n / 12 - 1));
                }
            p.setClipRect(tune, Qt::IntersectClip);
            for (int t = std::max(1, begin); t < end; ++t) {
                const float a = heard_.tune[size_t(t - 1)], b = heard_.tune[size_t(t)];
                if (a <= 0 || b <= 0 || std::abs(a - b) > 4)   // (a leap is not drawn as a wall)
                    continue;
                const double loud = std::min(1.6, heard_.loudness[size_t(t)] * gain(t));
                QColor c = kTune;
                c.setAlphaF(float(std::clamp(0.25 + loud, 0.15, 1.0)));
                p.setPen(QPen(c, 1.0 + 6.0 * loud, Qt::SolidLine, Qt::RoundCap));
                p.drawLine(QPointF(xOf((t - 0.5) / count), y(a)), QPointF(xOf((t + 0.5) / count), y(b)));
            }
        }
    }
    p.restore();

    for (Row row : {Row::Volume, Row::Speed})
        if (rows.contains(row))
            drawCurve(p, row, row == Row::Volume ? kVolume : kSpeed);
    for (int i = 0; i < curves_.parts.size(); ++i) {
        if (!rows.contains(Row(int(Row::First) + i)))
            continue;
        QColor colour = rowColour(i);
        if (!curves_.playParts || !TrackParts::isHeard(curves_.parts, i))
            colour = QColor::fromHsv(colour.hsvHue(), colour.hsvSaturation() / 3, 140);
        drawNotes(p, i, colour);
        drawCurve(p, Row(int(Row::First) + i), colour);
    }

    // names and scales at the left
    p.setPen(kText);
    p.drawText(QRectF(6, tune.top(), kLeft - 8, 18), Qt::AlignLeft | Qt::AlignVCenter, tr("Melody"));
    p.drawText(QRectF(6, 0, kLeft - 8, kTime), Qt::AlignLeft | Qt::AlignVCenter, tr("Time (drag the marker)"));
    p.drawText(QRectF(6, kTime, kLeft - 8, kPartLane), Qt::AlignLeft | Qt::AlignVCenter, tr("Part"));
    for (auto [row, name, marks] : {std::tuple{Row::Volume, tr("Volume"), QList<double>{0, -12, -24}}, std::tuple{Row::Speed, tr("Speed"), QList<double>{1.0, 0.75, 0.5}}}) {
        const QRectF r = rowRect(row);
        p.setPen(kText);
        p.drawText(QRectF(6, r.top() - 2, kLeft - 8, 18), Qt::AlignLeft | Qt::AlignVCenter, name);
        p.setPen(kDim);
        for (double v : marks) {
            const double y = std::min(yOf(curveOf(row), r, v), r.bottom() - 8);
            if (y > r.top() + 22)
                p.drawText(QRectF(0, y - 9, kLeft - 6, 18), Qt::AlignRight | Qt::AlignVCenter,
                           row == Row::Volume ? QStringLiteral("%1 dB").arg(v) : QStringLiteral("%1 %").arg(int(v * 100)));
        }
    }
}

void CurveView::drawOver(QPainter& p) const
{
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF lane = rowRect(Row::Part), tune = rowRect(Row::Tune);
    if (hasSelection()) {
        const QRectF part(QPointF(std::max(lane.left(), xOf(from_)), lane.top()), QPointF(std::min(lane.right(), xOf(to_)), lane.bottom()));
        if (part.width() > 0) {
            p.fillRect(part, kChosen);
            p.fillRect(QRectF(part.bottomLeft(), QPointF(part.right(), bottom())), kPart);
        }
    } else {
        p.setPen(kDim);
        p.drawText(lane, Qt::AlignCenter, tr("drag here to choose a part"));
    }

    // what the mouse is doing, in numbers
    QString note;
    QPointF at;
    if (drag_ == Drag::Lift) {
        note = valueText(Row::Volume, liftDb_);
        at = {xOf((liftFrom_ + liftTo_) / 2), tune.top() + 14};
        p.fillRect(QRectF(QPointF(std::max(tune.left(), xOf(liftFrom_)), tune.top()), QPointF(std::min(tune.right(), xOf(liftTo_)), tune.bottom())), kPart);
    } else if (hotPoint_ >= 0 && hotPoint_ < curveOf(hotRow_).points().size()) {
        const CurvePoint& c = curveOf(hotRow_).points()[hotPoint_];
        note = valueText(hotRow_, c.value);
        const double y = yOf(curveOf(hotRow_), rowRect(hotRow_), c.value);
        at = {xOf(c.at), y < rowRect(hotRow_).top() + 34 ? y + 22 : y - 22};
    }
    if (!note.isEmpty()) {
        QRectF box(0, 0, fontMetrics().horizontalAdvance(note) + 14, 20);
        box.moveCenter(at);
        box.moveLeft(std::clamp(box.left(), double(kLeft), std::max<double>(kLeft, width() - kRight - box.width())));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 200));
        p.drawRoundedRect(box, 5, 5);
        p.setPen(Qt::white);
        p.drawText(box, Qt::AlignCenter, note);
    }

    const double x = xOf(playhead_ / seconds_), beat = playhead_ * bpm_ / 60 + 0.001;
    if (x < kLeft - 1 || x > width() - kRight + 1)
        return;
    const bool held = drag_ == Drag::Time;
    p.setPen(QPen(kPlay, held ? 3 : 2));
    p.drawLine(QPointF(x, kTime - 6), QPointF(x, bottom()));
    // the handle: big enough to see and to take, with where it is
    const QString place = tr("Bar %1 . %2").arg(int(beat) / beats_ + 1).arg(int(beat) % beats_ + 1);
    QFont bold = font();
    bold.setBold(true);
    p.setFont(bold);
    QRectF box(0, 2, QFontMetrics(bold).horizontalAdvance(place) + 18, 20);
    box.moveLeft(std::clamp(x - box.width() / 2, 0.0, width() - box.width()));
    p.setPen(QPen(Qt::white, held ? 2 : 1));
    p.setBrush(kPlay.darker(held ? 100 : 125));
    QPainterPath shape;
    shape.addRoundedRect(box, 6, 6);
    QPainterPath tip;
    tip.addPolygon(QPolygonF{{x - 6, box.bottom() - 1}, {x + 6, box.bottom() - 1}, {x, box.bottom() + 8}, {x - 6, box.bottom() - 1}});
    p.drawPath(shape.united(tip));
    p.drawText(box, Qt::AlignCenter, place);
}

void CurveView::paintEvent(QPaintEvent* e)
{
    if (still_.isNull() || still_.deviceIndependentSize().toSize() != size() || still_.devicePixelRatio() != devicePixelRatioF()) {
        still_ = QPixmap(size() * devicePixelRatioF());
        still_.setDevicePixelRatio(devicePixelRatioF());
        dirty_ = rect();
    }
    const QRegion now = dirty_ & e->region();   // (what the notes cover waits until it is seen)
    if (!now.isEmpty()) {
        QPainter p(&still_);
        p.setFont(font());
        p.setClipRegion(now);
        drawStill(p, now);
        dirty_ -= now;
    }
    QPainter p(this);
    p.drawPixmap(0, 0, still_);
    if (seconds_ > 0)
        drawOver(p);
}

void CurveView::resizeEvent(QResizeEvent*)
{
    layoutBar();
    redraw();
    emit rowsMoved();
}

void CurveView::changeEvent(QEvent* e)
{
    if (e->type() == QEvent::LanguageChange || e->type() == QEvent::FontChange)
        redraw();
    QWidget::changeEvent(e);
}

// ---- the mouse ----

void CurveView::mousePressEvent(QMouseEvent* e)
{
    if (seconds_ <= 0 || drag_ != Drag::None)
        return;
    const QPointF p = e->position();
    const Row row = rowAt(p);
    pressed_ = p;
    dragRow_ = row;
    before_ = curves_;
    if (e->button() == Qt::LeftButton && (row == Row::Time || nearMarker(p))) {
        drag_ = Drag::Time;
        setCursor(Qt::ClosedHandCursor);
        if (row == Row::Time)
            seekTo(atOf(p.x()), e->modifiers());
        return;
    }
    if (row != Row::None)
        setActivePart(partOf(row));
    if (hasCurve(row)) {
        Curve& curve = curveOf(row);
        const QRectF r = rowRect(row);
        int point = pointAt(row, p);
        if (e->button() == Qt::RightButton) {
            if (point > 0 && point < curve.points().size() - 1) {
                curve.removePoint(point);
                hotPoint_ = -1;
                changed(row, true);
            }
            return;
        }
        if (e->button() != Qt::LeftButton)
            return;
        if (point < 0) {   // a new point: on the curve where the mouse is, or where it was pressed
            const double at = atOf(p.x()), on = curve.valueAt(at);
            point = curve.addPoint(at, std::abs(yOf(curve, r, on) - p.y()) < 8 ? on : valueOf(curve, r, p.y()));
            if (curves_.loop && (point == 0 || point == curve.points().size() - 1))
                curve.tieEnds(point);
        }
        drag_ = Drag::Point;
        dragPoint_ = hotPoint_ = point;
        hotRow_ = row;
        changed(row, false);
    } else if ((row == Row::Part || row == Row::Tune) && e->button() == Qt::LeftButton) {
        drag_ = Drag::Maybe;
    }
}

void CurveView::mouseMoveEvent(QMouseEvent* e)
{
    const QPointF p = e->position();
    if (drag_ == Drag::Maybe) {
        const QPointF d = p - pressed_;
        if (std::hypot(d.x(), d.y()) < 6)
            return;
        if (dragRow_ == Row::Tune && std::abs(d.y()) > std::abs(d.x())) {
            drag_ = Drag::Lift;
            const double at = atOf(pressed_.x());
            if (hasSelection() && at >= from_ && at <= to_) {
                liftFrom_ = from_;
                liftTo_ = to_;
            } else {   // the bar under the mouse
                const double bar = 60.0 / bpm_ * beats_ / seconds_;
                liftFrom_ = std::floor(at / bar) * bar;
                liftTo_ = std::min(1.0, liftFrom_ + bar);
            }
        } else {
            drag_ = Drag::Select;
        }
    }
    switch (drag_) {
    case Drag::Time:
        seekTo(atOf(p.x()), e->modifiers());
        break;
    case Drag::Select: {
        const double a = snapped(atOf(pressed_.x()), e->modifiers()), b = snapped(atOf(p.x()), e->modifiers());
        from_ = std::min(a, b);
        to_ = std::max(a, b);
        update();
        break;
    }
    case Drag::Lift:
        liftDb_ = std::clamp((pressed_.y() - p.y()) * 0.12, -36.0, 18.0);
        curves_ = before_;
        curves_.lift(liftFrom_, liftTo_, liftDb_, seconds_);
        changed(Row::Tune, false);
        break;
    case Drag::Point: {
        Curve& curve = curveOf(dragRow_);
        const bool end = dragPoint_ == 0 || dragPoint_ == curve.points().size() - 1;
        curve.movePoint(dragPoint_, atOf(p.x()), valueOf(curve, rowRect(dragRow_), p.y()));
        if (end && curves_.loop)
            curve.tieEnds(dragPoint_);
        changed(dragRow_, false);
        break;
    }
    default: {
        const Row row = rowAt(p);
        const int hot = seconds_ > 0 && hasCurve(row) ? pointAt(row, p) : -1;
        if (hot != hotPoint_ || row != hotRow_) {
            if (hotPoint_ >= 0)
                redrawRow(hotRow_);
            hotPoint_ = hot;
            hotRow_ = hot >= 0 ? row : Row::None;
            redrawRow(hotRow_);
        }
        setCursor(seconds_ <= 0 || row == Row::None        ? Qt::ArrowCursor
                  : row == Row::Time || nearMarker(p) ? Qt::OpenHandCursor
                  : hot >= 0                        ? Qt::SizeAllCursor
                  : row == Row::Part                ? Qt::SizeHorCursor
                  : row == Row::Tune                ? Qt::SizeVerCursor
                                                    : Qt::CrossCursor);
    }
    }
}

void CurveView::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton || drag_ == Drag::None)
        return;
    const Drag was = drag_;
    drag_ = Drag::None;
    dragPoint_ = -1;
    switch (was) {
    case Drag::Maybe:   // a click
        if (hasSelection())
            setSelection(0, 0);
        if (dragRow_ == Row::Tune)
            seekTo(atOf(pressed_.x()), Qt::AltModifier);
        break;
    case Drag::Time:
        setCursor(Qt::OpenHandCursor);
        update();
        break;
    case Drag::Select:
        setSelection(from_, to_);
        break;
    default:
        changed(dragRow_, true);
    }
}

void CurveView::leaveEvent(QEvent*)
{
    if (drag_ == Drag::None && hotPoint_ >= 0) {
        redrawRow(hotRow_);
        hotPoint_ = -1;
        hotRow_ = Row::None;
    }
}

void CurveView::wheelEvent(QWheelEvent* e)
{
    const int turn = e->angleDelta().y() ? e->angleDelta().y() : e->angleDelta().x();
    if (e->modifiers() & Qt::ControlModifier)
        zoom(std::pow(1.2, turn / 120.0), e->position().x());
    else if (shown_ < 1)
        bar_->setValue(bar_->value() - int(turn / 120.0 * shown_ * 1000));
    e->accept();
}

void CurveView::keyPressEvent(QKeyEvent* e)
{
    if ((e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) && drag_ == Drag::None && hotPoint_ > 0 &&
        hotPoint_ < curveOf(hotRow_).points().size() - 1) {
        curveOf(hotRow_).removePoint(hotPoint_);
        hotPoint_ = -1;
        changed(hotRow_, true);
        return;
    }
    if (seconds_ > 0 && (e->key() == Qt::Key_Left || e->key() == Qt::Key_Right || e->key() == Qt::Key_Home)) {
        const double bar = 60 / bpm_ * beats_, now = playhead_ / bar;
        const double to = e->key() == Qt::Key_Home ? 0 : e->key() == Qt::Key_Right ? std::floor(now + 0.01) + 1 : std::ceil(now - 0.01) - 1;
        if (to * bar < seconds_)
            seekTo(std::max(0.0, to) * bar / seconds_, Qt::AltModifier);
        return;
    }
    if (e->key() == Qt::Key_Escape && hasSelection()) {
        setSelection(0, 0);
        return;
    }
    QWidget::keyPressEvent(e);
}
