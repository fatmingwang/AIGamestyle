#pragma once
#include "NoteRoll.h"
#include "TrackParts.h"

class QComboBox;
class QLabel;
class QPushButton;

// The notes of one instrument over the rows of the CurveView: the NoteRoll, and its tools at the left. It covers the rows while
// it is open; the bar numbers and the marker over it stay.
class NoteEditor : public QWidget
{
    Q_OBJECT
public:
    explicit NoteEditor(CurveView* view);
    void open(int row);
    void close();
    int row() const { return row_; }                  // -1: closed
    void setParts(const TrackParts::Parts& heard, const QList<PartCurves>& now);   // the newest; closes when its row is gone
    NoteRoll* roll() const { return roll_; }
    void retranslate();

signals:
    void edited(int row, const NoteRoll::Notes& notes);
    void moved(int from, const QList<int>& notes, int to);   // these notes to another instrument
    void asHeard(int row);                                   // every change of this row is taken back
    void touched(int row, int key);
    void closed();

protected:
    void keyPressEvent(QKeyEvent* e) override;
    void paintEvent(QPaintEvent*) override;

private:
    void place();
    void updateTools();

    CurveView* view_;
    NoteRoll* roll_;
    QLabel *name_, *count_;
    QPushButton *back_, *up_, *down_, *delete_, *heardAgain_;
    QComboBox* to_;
    TrackParts::Parts heard_;
    QList<PartCurves> now_;
    int row_ = -1;
};
