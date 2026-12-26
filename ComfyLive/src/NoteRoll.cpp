#include "NoteRoll.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
const QColor kBack(32, 35, 43), kBlackKey(27, 29, 36), kText(205, 210, 222), kDim(120, 127, 143), kGrid(46, 50, 60), kBeat(58, 63, 76), kBar(92, 99, 118), kPlay(255, 92, 92);
bool isBlack(int key) { return (0b010101001010 >> (key % 12)) & 1; }
}  // namespace

NoteRoll::NoteRoll(QWidget* parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(300, 120);
}

QString NoteRoll::keyName(int key, bool drums)
{
    if (drums)
        switch (key) {
        case 35: case 36: return tr("Bass drum");
        case 37: case 38: case 40: return tr("Snare");
        case 41: case 43: case 45: case 47: case 48: case 50: return tr("Tom");
        case 42: case 44: case 46: return tr("Hi-hat");
        case 49: case 57: return tr("Crash");
        default: return QString::number(key);
        }
    static const char* const names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return QString::fromLatin1(names[key % 12]) + QString::number(key / 12 - 1);
}

void NoteRoll::setNotes(const Notes& notes, bool keepChosen)
{
    if (!keepChosen || notes.size() != notes_.size()) {
        chosen_.clear();
        emit chosenChanged();
    }
    notes_ = notes;
    drag_ = Drag::None;
    if (!keepChosen) {
        low_ = 127;
        high_ = 0;
    }
    fitKeys();
    redraw();
}

void NoteRoll::setLook(const QColor& colour, bool drums)
{
    colour_ = colour;
    drums_ = drums;
    redraw();
}

void NoteRoll::setWindow(const CurveView::Window& window)
{
    const CurveView::Window was = std::exchange(window_, window);
    if (was.first != window.first || was.shown != window.shown || was.seconds != window.seconds || was.bpm != window.bpm || was.beats != window.beats) {
        redraw();
    } else if (was.playhead != window.playhead) {
        for (double at : {was.playhead, window.playhead})
            update(int(xOf(at)) - 4, 0, 8, height());
    }
}

void NoteRoll::fitKeys()   // all notes and some room to drag them; it only grows while the row is open
{
    int low = 127, high = 0;
    for (const PartNote& n : notes_) {
        low = std::min(low, n.key);
        high = std::max(high, n.key);
    }
    if (high < low)
        low = high = 60;
    low_ = std::clamp(std::min(low_, low - 3), 0, 110);
    high_ = std::clamp(std::max(high_, high + 3), low_ + 17, 127);
}

QList<int> NoteRoll::chosen() const
{
    QList<int> out(chosen_.begin(), chosen_.end());
    std::sort(out.begin(), out.end());
    return out;
}

double NoteRoll::xOf(double seconds) const { return kNames + (seconds / window_.seconds - window_.first) / window_.shown * (width() - kNames); }
double NoteRoll::secondsOf(double x) const
{
    return std::clamp(((x - kNames) / std::max(1, width() - kNames) * window_.shown + window_.first) * window_.seconds, 0.0, window_.seconds);
}
double NoteRoll::yOf(int key) const { return (high_ - key + 0.5) * step(); }
int NoteRoll::keyOf(double y) const { return std::clamp(high_ - int(std::floor(y / step())), low_, high_); }

QRectF NoteRoll::noteRect(int index) const
{
    const PartNote& n = notes_[size_t(index)];
    const double h = std::clamp(step() - 1, 3.0, 18.0), x = xOf(n.begin);
    return {x, yOf(n.key) - h / 2, std::max(5.0, xOf(n.end) - x), h};
}

int NoteRoll::noteAt(QPointF p) const
{
    if (p.x() < kNames)
        return -1;
    int best = -1;
    double near = 1e9;
    for (int i = 0; i < int(notes_.size()); ++i) {
        const QRectF r = noteRect(i).adjusted(-2, -2, 2, 2);
        const double d = std::abs(r.center().x() - p.x()) + std::abs(r.center().y() - p.y()) * 4;
        if (r.contains(p) && d < near) {
            near = d;
            best = i;
        }
    }
    return best;
}

void NoteRoll::paintEvent(QPaintEvent*)
{
    if (old_ || still_.deviceIndependentSize().toSize() != size() || still_.devicePixelRatio() != devicePixelRatioF()) {
        if (still_.isNull() || still_.size() != (QSizeF(size()) * devicePixelRatioF()).toSize())
            still_ = QPixmap((QSizeF(size()) * devicePixelRatioF()).toSize());
        still_.setDevicePixelRatio(devicePixelRatioF());
        QPainter p(&still_);
        p.setFont(font());
        drawStill(p);
        old_ = false;
    }
    QPainter p(this);
    p.drawPixmap(0, 0, still_);
    const double play = xOf(window_.playhead);
    if (window_.seconds > 0 && play >= kNames) {
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(kPlay, drag_ == Drag::Time ? 3 : 2));
        p.drawLine(QPointF(play, 0), QPointF(play, height()));
    }
}

void NoteRoll::drawStill(QPainter& p) const
{
    p.fillRect(rect(), kBack);
    if (window_.seconds <= 0)
        return;
    for (int key = low_; key <= high_; ++key) {
        const QRectF line(kNames, yOf(key) - step() / 2, width(), step());
        if (!drums_ && isBlack(key))
            p.fillRect(line, kBlackKey);
        if (!drums_ && key % 12 == 0) {
            p.setPen(kBeat);
            p.drawLine(line.bottomLeft(), line.bottomRight());
        }
    }
    const double beat = 60 / window_.bpm, pixels = beat / window_.seconds / window_.shown * (width() - kNames);
    const double from = window_.first * window_.seconds, to = std::min(window_.seconds, from + window_.shown * window_.seconds);
    const int parts = pixels > 48 ? 4 : 1;
    for (int i = int(std::ceil(from / beat * parts - 1e-6)); i * beat / parts <= to; ++i) {
        const bool onBeat = i % parts == 0, onBar = i % (parts * window_.beats) == 0;
        if (!onBar && pixels < 8)
            continue;
        p.setPen(onBar ? kBar : onBeat ? kBeat : kGrid);
        const double x = xOf(i * beat / parts);
        p.drawLine(QPointF(x, 0), QPointF(x, height()));
    }
    const double thick = std::clamp(step() - 1, 3.0, 18.0);
    if (!drums_)   // (drums' numbers are not pitches)
        for (const PartNote& n : others_)
            if (n.key >= low_ && n.key <= high_ && n.end > from && n.begin < to)
                p.fillRect(QRectF(xOf(n.begin), yOf(n.key) - thick / 2, std::max(2.0, xOf(n.end) - xOf(n.begin) - 1), thick), QColor(150, 156, 172, 38));
    p.setRenderHint(QPainter::Antialiasing);
    for (int i = 0; i < int(notes_.size()); ++i) {
        const QRectF r = noteRect(i);
        if (r.right() < kNames || r.left() > width())
            continue;
        const bool on = chosen_.contains(i);
        QColor c = on ? QColor(255, 224, 120) : colour_;
        if (!on)
            c.setAlphaF(float(std::clamp(0.35 + 0.65 * notes_[size_t(i)].loud, 0.35, 1.0)));
        p.setPen(QPen(on ? QColor(Qt::white) : QColor(15, 16, 20), on ? 1.5 : 1));
        p.setBrush(c);
        p.drawRoundedRect(r, 2.5, 2.5);
        if (r.width() > 30 && r.height() >= 12) {
            p.setPen(QColor(20, 20, 24));
            p.drawText(r.adjusted(4, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, keyName(notes_[size_t(i)].key, drums_));
        }
    }
    if (drag_ == Drag::Box) {
        p.setPen(QPen(QColor(255, 224, 120), 1, Qt::DashLine));
        p.setBrush(QColor(255, 224, 120, 30));
        p.drawRect(QRectF(pressed_, now_).normalized());
    }
    p.fillRect(QRectF(0, 0, kNames, height()), QColor(24, 26, 32));
    const int every = step() >= 13 ? 1 : 12;
    for (int key = low_; key <= high_; ++key)
        if (drums_ ? step() >= 9 && (key == 36 || key == 38 || key == 42 || key == 45 || key == 49) : key % every == 0) {
            p.setPen(isBlack(key) ? kDim : kText);
            p.drawText(QRectF(0, yOf(key) - 10, kNames - 5, 20), Qt::AlignRight | Qt::AlignVCenter, keyName(key, drums_));
        }
    // the note in the hand, by its name
    if (drag_ == Drag::Move && taken_ >= 0) {
        const QString name = keyName(notes_[size_t(taken_)].key, drums_);
        QRectF box(0, 0, fontMetrics().horizontalAdvance(name) + 14, 20);
        box.moveCenter(noteRect(taken_).center() - QPointF(0, noteRect(taken_).top() < 34 ? -26 : 26));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 210));
        p.drawRoundedRect(box, 5, 5);
        p.setPen(Qt::white);
        p.drawText(box, Qt::AlignCenter, name);
    }
}

void NoteRoll::mousePressEvent(QMouseEvent* e)
{
    if (window_.seconds <= 0 || e->button() != Qt::LeftButton)
        return;
    pressed_ = now_ = e->position();
    before_ = notes_;
    taken_ = noteAt(pressed_);
    if (taken_ < 0) {
        if (std::abs(xOf(window_.playhead) - pressed_.x()) < 6) {
            drag_ = Drag::Time;
            return;
        }
        chosenBefore_ = e->modifiers() & Qt::ControlModifier ? chosen_ : QSet<int>();
        chosen_ = chosenBefore_;
        drag_ = Drag::Box;
    } else if (e->modifiers() & Qt::ControlModifier) {
        if (!chosen_.remove(taken_))
            chosen_ << taken_;
    } else {
        if (!chosen_.contains(taken_))
            chosen_ = {taken_};
        const QRectF r = noteRect(taken_);
        drag_ = r.width() > 14 && pressed_.x() > r.right() - 6 ? Drag::Length : Drag::Move;
        heardKey_ = notes_[size_t(taken_)].key;
        emit touched(heardKey_);
    }
    emit chosenChanged();
    redraw();
}

void NoteRoll::mouseMoveEvent(QMouseEvent* e)
{
    now_ = e->position();
    const bool anywhere = e->modifiers() & Qt::AltModifier;
    // the drag goes in whole steps, so that a note a little beside the beat keeps its feeling
    double later = (now_.x() - pressed_.x()) / std::max(1, width() - kNames) * window_.shown * window_.seconds;
    if (!anywhere)
        later = std::round(later / grid()) * grid();
    switch (drag_) {
    case Drag::Move: {
        int higher = int(std::lround((pressed_.y() - now_.y()) / step()));
        for (int i : chosen_) {   // all stay on the paper, and as they were to each other
            const PartNote& n = before_[size_t(i)];
            higher = std::clamp(higher, std::min(0, low_ - n.key), std::max(0, high_ - n.key));
            later = std::clamp(later, -double(n.begin), std::max(0.0, window_.seconds - 0.05 - n.begin));
        }
        for (int i : chosen_) {
            PartNote n = before_[size_t(i)];
            n.key += higher;
            n.begin += float(later);
            n.end = std::min(n.end + float(later), float(window_.seconds));
            notes_[size_t(i)] = n;
        }
        if (notes_[size_t(taken_)].key != heardKey_) {
            heardKey_ = notes_[size_t(taken_)].key;
            emit touched(heardKey_);
        }
        break;
    }
    case Drag::Length:
        for (int i : chosen_) {
            const PartNote& n = before_[size_t(i)];
            notes_[size_t(i)].end = std::clamp(n.end + float(later), n.begin + 0.05f, std::max(n.begin + 0.05f, float(window_.seconds)));
        }
        break;
    case Drag::Box: {
        chosen_ = chosenBefore_;
        const QRectF box = QRectF(pressed_, now_).normalized();
        for (int i = 0; i < int(notes_.size()); ++i)
            if (box.intersects(noteRect(i)))
                chosen_ << i;
        emit chosenChanged();
        break;
    }
    case Drag::Time: {
        const double at = secondsOf(now_.x()), beat = 60 / window_.bpm;
        emit seekWanted(std::min(anywhere ? at : std::round(at / beat) * beat, window_.seconds - 0.01));
        break;
    }
    case Drag::None: {
        const int note = noteAt(now_);
        setCursor(note < 0                                                                                    ? std::abs(xOf(window_.playhead) - now_.x()) < 6 ? Qt::OpenHandCursor : Qt::CrossCursor
                  : noteRect(note).width() > 14 && now_.x() > noteRect(note).right() - 6 ? Qt::SizeHorCursor
                                                                                                              : Qt::SizeAllCursor);
        return;
    }
    }
    redraw();
}

void NoteRoll::finish()
{
    fitKeys();
    redraw();
    emit edited();
}

void NoteRoll::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    const Drag was = drag_;
    drag_ = Drag::None;
    redraw();
    if ((was == Drag::Move || was == Drag::Length) &&
        !std::equal(notes_.begin(), notes_.end(), before_.begin(), before_.end(), [](const PartNote& a, const PartNote& b) { return a.key == b.key && a.begin == b.begin && a.end == b.end; }))
        finish();
}

void NoteRoll::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (window_.seconds <= 0 || e->button() != Qt::LeftButton || e->position().x() < kNames)
        return;
    drag_ = Drag::None;
    const int there = noteAt(e->position());
    if (there >= 0) {
        chosen_ = {there};
        removeChosen();
        return;
    }
    const double at = secondsOf(e->position().x()), begin = e->modifiers() & Qt::AltModifier ? at : std::floor(at / grid()) * grid();
    float loud = 0;   // as strong as the others
    for (const PartNote& n : notes_)
        loud += n.loud / float(notes_.size());
    notes_.push_back({float(begin), float(std::min(window_.seconds, begin + 2 * grid())), keyOf(e->position().y()), notes_.empty() ? 0.7f : loud});
    chosen_ = {int(notes_.size()) - 1};
    emit chosenChanged();
    emit touched(notes_.back().key);
    finish();
}

void NoteRoll::removeChosen()
{
    if (chosen_.isEmpty())
        return;
    Notes left;
    for (int i = 0; i < int(notes_.size()); ++i)
        if (!chosen_.contains(i))
            left.push_back(notes_[size_t(i)]);
    notes_ = left;
    chosen_.clear();
    emit chosenChanged();
    finish();
}

void NoteRoll::shift(int halfTones)
{
    if (chosen_.isEmpty() || drag_ != Drag::None)
        return;
    for (int i : chosen_)
        if (notes_[size_t(i)].key + halfTones < 0 || notes_[size_t(i)].key + halfTones > 127)
            return;
    for (int i : chosen_)
        notes_[size_t(i)].key += halfTones;
    emit touched(notes_[size_t(chosen().first())].key);
    finish();
}

void NoteRoll::keyPressEvent(QKeyEvent* e)
{
    if ((e->key() == Qt::Key_Up || e->key() == Qt::Key_Down) && !chosen_.isEmpty())
        shift((e->key() == Qt::Key_Up ? 1 : -1) * (e->modifiers() & Qt::ShiftModifier && !drums_ ? 12 : 1));
    else if ((e->key() == Qt::Key_Delete || e->key() == Qt::Key_Backspace) && drag_ == Drag::None)
        removeChosen();
    else if (e->matches(QKeySequence::SelectAll)) {
        for (int i = 0; i < int(notes_.size()); ++i)
            chosen_ << i;
        emit chosenChanged();
        redraw();
    } else
        QWidget::keyPressEvent(e);   // Left, Right, Home: the marker (CurveView); Esc: back (NoteEditor)
}
