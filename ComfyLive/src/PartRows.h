#pragma once
#include "TrackCurves.h"

#include <QList>
#include <QObject>

class CurveView;
class QComboBox;
class QPushButton;
class QWidget;

// The controls at the left of each instrument's row in the CurveView: its sound, mute (M), listen alone (S), half / normal /
// double speed. It says what the user changed; the panel answers with the new curves.
class PartRows : public QObject
{
    Q_OBJECT
public:
    explicit PartRows(CurveView* view);
    void setParts(const QList<PartCurves>& parts);   // makes or updates the rows
    void retranslate();
    static QString soundName(const QString& id);     // in the window's language

signals:
    void changed(int row, const PartCurves& part);
    void notesWanted(int row);                       // its notes, large
    void picked(int row);                            // the user is at this row

private:
    struct Row {
        QWidget* host;
        QComboBox *sound, *speed;
        QPushButton *mute, *alone, *notes;
    };
    void place();
    void showValues();   // what is chosen in each row
    void tell(int row);

    CurveView* view_;
    QList<PartCurves> parts_;
    QList<Row> rows_;
};
