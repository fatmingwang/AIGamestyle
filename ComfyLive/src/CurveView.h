#pragma once
#include "TrackParts.h"
#include "TrackSound.h"

#include <QPixmap>
#include <QRegion>
#include <QWidget>

class QScrollBar;

// The picture of the Curves tab, over the track's own time in bars and beats:
//   time     the red marker with the bar and beat in it: drag it, or press anywhere in this lane (to the beat; Alt: anywhere).
//            Left and Right: a bar back, a bar on; Home: the start
//   part     drag: choose a part (to the beat; Alt: anywhere); click: none
//   melody   the tune as a line over the sound, thick where it is loud. Drag a bar (or the chosen part) up: louder, down: quieter
//   volume   the volume curve    drag a point; press on the curve: a new point; right click or Delete: it goes
//   speed    the speed curve     the same
//   a row for each instrument    its notes, and its own volume curve over them; its controls are PartRows
// Ctrl + wheel zooms, the wheel scrolls.
class CurveView : public QWidget
{
    Q_OBJECT
public:
    explicit CurveView(QWidget* parent = nullptr);

    void setTrack(const TrackSound::Heard& heard, double seconds);   // seconds 0: nothing is open
    void setCurves(const TrackCurves& curves);
    void setParts(const TrackParts::Parts& parts);   // the instruments' notes; the curves have a row for each, and one more
    int activePart() const { return active_; }       // the row the shapes go to; -1: the whole track
    void setActivePart(int row);
    QRect partHeader(int row) const;                 // where that row's controls are
    void setBars(double bpm, int beatsPerBar);
    void setPlayhead(double seconds, bool follow);
    void setSelection(double from, double to);   // 0..1; from >= to: none
    double selectionFrom() const { return from_; }
    double selectionTo() const { return to_; }
    bool hasSelection() const { return to_ > from_; }
    struct Window {                                  // what is on the screen, for the NoteRoll over the rows
        double first = 0, shown = 1;                 // 0..1 of the track
        double seconds = 0, bpm = 120, playhead = 0;
        int beats = 4;
    };
    Window window() const { return {first_, shown_, seconds_, bpm_, playhead_, beats_}; }
    QRect rowsArea() const;                          // all under the time and the part lane, but the scroll bar
    static QColor rowColour(int row);
    static constexpr int kLeft = 176, kRight = 12;   // beside the track
    void setEmptyText(const QString& text);
    void zoomTo(double from, double shown);          // 0..1 of the track
    void zoom(double factor, double aroundX = -1);   // 0: the whole track

signals:
    void edited(const TrackCurves& curves, bool finished);   // finished: the mouse was let go (one step of Undo)
    void selectionChanged();
    void seekWanted(double seconds);
    void rowsMoved();
    void windowMoved();                              // window() changed
    void activeChanged();

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void changeEvent(QEvent*) override;
    QSize minimumSizeHint() const override;
    QSize sizeHint() const override { return {900, 520}; }

private:
    enum class Row { Time, Part, Tune, Volume, Speed, None, First };   // First, First + 1 ...: the instruments
    enum class Drag { None, Maybe, Time, Select, Lift, Point };
    static int partOf(Row row) { return int(row) - int(Row::First); }   // below 0: not an instrument
    static bool hasCurve(Row row) { return row == Row::Volume || row == Row::Speed || row >= Row::First; }
    QList<Row> curveRows() const;
    double bottom() const;
    void seekTo(double at, Qt::KeyboardModifiers keys);
    bool nearMarker(QPointF p) const;
    QRectF rowRect(Row row) const;
    Row rowAt(QPointF p) const;
    double xOf(double at) const;
    double atOf(double x) const;
    double yOf(const Curve& curve, const QRectF& r, double value) const;
    double valueOf(const Curve& curve, const QRectF& r, double y) const;
    Curve& curveOf(Row row) { return row == Row::Speed ? curves_.speed : curves_.volumeOf(partOf(row)); }
    const Curve& curveOf(Row row) const { return const_cast<CurveView*>(this)->curveOf(row); }
    int pointAt(Row row, QPointF p) const;
    double snapped(double at, Qt::KeyboardModifiers keys) const;
    QString valueText(Row row, double value) const;
    void changed(Row row, bool finished);
    void redraw() { dirty_ = rect(); update(); emit windowMoved(); }   // everything
    void redrawRow(Row row);                                           // one row's picture (the melody follows the volume)
    QRegion markerRegion() const;
    void layoutBar();
    void drawStill(QPainter& p, const QRegion& region) const;   // only the rows in the region
    void drawOver(QPainter& p) const;                           // the chosen part, the numbers at the mouse, the marker
    void drawCurve(QPainter& p, Row row, const QColor& colour) const;
    void drawNotes(QPainter& p, int part, const QColor& colour) const;

    TrackSound::Heard heard_;
    double seconds_ = 0, bpm_ = 120, playhead_ = 0;
    int beats_ = 4;
    TrackCurves curves_;
    TrackParts::Parts parts_;
    int active_ = -1;
    double from_ = 0, to_ = 0;       // the chosen part
    double shown_ = 1, first_ = 0;   // how much of the track is on screen (0..1), from where
    QScrollBar* bar_;
    QPixmap still_;                  // all but what drawOver draws; it is kept from picture to picture
    QRegion dirty_;                  // what in it is old
    QString emptyText_;

    Drag drag_ = Drag::None;
    Row dragRow_ = Row::None, hotRow_ = Row::None;
    int dragPoint_ = -1, hotPoint_ = -1;
    QPointF pressed_;
    TrackCurves before_;             // the curves when the mouse went down
    double liftFrom_ = 0, liftTo_ = 0, liftDb_ = 0;
};
