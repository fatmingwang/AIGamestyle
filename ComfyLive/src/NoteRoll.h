#pragma once
#include "CurveView.h"

#include <QPixmap>
#include <QSet>
#include <QWidget>

// One instrument's notes, large: time goes to the right as in the CurveView over it (same zoom, same marker), high notes are
// higher up.
//   drag a note        up and down: another note; sideways: earlier or later (by a quarter of a beat; Alt: anywhere)
//   drag its right end longer or shorter
//   drag beside notes  chooses all notes in the box; Ctrl + press: one more, or one less
//   double click       a new note; on a note: it goes
//   Up, Down           the chosen notes, half a tone (Shift: an octave); Delete: they go; Ctrl+A: all
class NoteRoll : public QWidget
{
    Q_OBJECT
public:
    using Notes = std::vector<PartNote>;
    explicit NoteRoll(QWidget* parent = nullptr);

    void setNotes(const Notes& notes, bool keepChosen);
    void setOthers(const Notes& others) { others_ = others; redraw(); }   // the other instruments, faint
    void setLook(const QColor& colour, bool drums);
    void setWindow(const CurveView::Window& window);
    const Notes& notes() const { return notes_; }
    QList<int> chosen() const;                    // in order
    void removeChosen();
    void shift(int halfTones);
    QRectF noteRect(int index) const;
    static QString keyName(int key, bool drums);

signals:
    void edited();                                // finished: notes() are the new ones
    void chosenChanged();
    void touched(int key);                        // a note was taken or got another pitch: to hear it
    void seekWanted(double seconds);              // the marker's line is dragged

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;

private:
    enum class Drag { None, Move, Length, Box, Time };
    static constexpr int kNames = 44;             // the keys' names at the left
    double xOf(double seconds) const;
    double secondsOf(double x) const;
    double yOf(int key) const;                    // the middle of its line
    int keyOf(double y) const;
    double step() const { return double(height()) / (high_ - low_ + 1); }
    double grid() const { return 15.0 / window_.bpm; }   // a quarter of a beat
    int noteAt(QPointF p) const;
    void fitKeys();
    void finish();
    void redraw() { old_ = true; update(); }
    void drawStill(QPainter& p) const;

    CurveView::Window window_;
    QPixmap still_;                               // all but the marker's line, kept while only that moves
    bool old_ = true;
    Notes notes_, others_, before_;
    QSet<int> chosen_, chosenBefore_;
    QColor colour_{255, 186, 92};
    bool drums_ = false;
    int low_ = 48, high_ = 72;

    Drag drag_ = Drag::None;
    int taken_ = -1, heardKey_ = -1;
    QPointF pressed_, now_;
};
