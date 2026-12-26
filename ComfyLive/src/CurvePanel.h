#pragma once
#include "CurvePlayer.h"
#include "TrackParts.h"
#include "TrackSound.h"

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

#include <atomic>
#include <functional>
#include <memory>

class CurveView;
class NoteEditor;
class PartRows;
class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QThread;

// One job at a time on a worker thread; done() runs in the window's thread, unless the job was cancelled.
class CurveWork : public QObject
{
public:
    using Done = std::function<void()>;
    explicit CurveWork(QObject* parent) : QObject(parent) {}
    ~CurveWork() override;
    void start(std::function<Done(const std::atomic<bool>& cancel)> job);   // cancels the one before
    bool isRunning() const { return thread_ != nullptr; }

private:
    void next();
    QThread* thread_ = nullptr;
    std::shared_ptr<std::atomic<bool>> cancel_;
    std::function<Done(const std::atomic<bool>&)> waiting_;
};

// The Curves tab (README.md "Curves"): opens a finished track, shows its melody, lets the user draw how loud and how fast
// it is, plays the result while they do, and writes it to a file. The track itself is never changed. The curves are kept
// in ComfyLive's own folder by the track's content, so opening it again brings them back.
class CurvePanel : public QWidget
{
    Q_OBJECT
public:
    explicit CurvePanel(QWidget* parent = nullptr);
    ~CurvePanel() override;

    void openTrack(const QString& path);
    // New take: the same song made again with another seed. The window makes it, then gives it here; the curves stay.
    void takeReady(const QString& path);
    void takeFailed(const QString& why);
    void setKeeping(bool on) { keeping_ = on; }          // off: a check run writes no curves
    const TrackCurves& curves() const { return curves_; }
    void pressTake();                                    // the New take button, for a check
    void setExampleParts();
    void showExampleNotes();
    NoteEditor* noteEditor() const { return notes_; }
    void setExample();                                   // some curves, for a picture of the window
    static void setReadsParts(bool on) { readsParts_ = on; }   // off: a check without the instruments
    static bool canTake(const QString& path);            // it has its settings beside it, so it can be made again
    static QString keptPath(const QString& track);       // where this track's curves are kept

signals:
    void takeWanted(const QString& settingsPath);
    void opened(bool ok);                                // a track was read (or not), and its first sound is ready
    void logLine(const QString& text);
    void partsReady(bool ok);                            // the instruments' rows are there (or cannot be)
    void heard();                                        // the player has the newest curves

protected:
    void changeEvent(QEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    void retranslate();
    void load(const QString& path, bool keepCurves);
    void setCurves(const TrackCurves& curves, bool step);   // step: one step of Undo
    void applyShape(TrackCurves::Shape shape);
    void go(int step);                                      // Undo -1, Redo +1
    void renderSoon(int ms = 80);                           // 0: a finished change; else it waits for more steps of the mouse
    void showSound();                                       // the original or the curves in the player
    void updateRange();
    void updateButtons();
    void keep();                                            // soon: a file is not written at every step of the mouse
    void keepNow();
    bool soundsMissing() const;                             // the rows cannot all be heard yet
    void readParts();                                       // hears the instruments: some seconds, once for a track
    void playParts();                                       // the rows' sounds that are missing: made, then heard
    void changeNotes(int row, const std::vector<PartNote>& notes);
    void openNotes(int row);
    void useParts(bool on);                                 // the instruments or the recording
    TrackParts::Playing howPlayed() const;
    QString partsFolder() const;
    void onOpen();
    void onExport();
    void say(const QString& text);

    QString path_, kept_, ffmpeg_;
    TrackSound::SoundPtr source_;
    TrackSound::Rendered original_, rendered_;
    double originalGain_ = 1;
    TrackCurves curves_;
    QList<TrackCurves> steps_;
    int step_ = 0;
    static TrackCurves copied_;
    static bool hasCopied_;
    bool keeping_ = true, taking_ = false, exporting_ = false, first_ = false;

    TrackParts::Parts parts_;
    TrackParts::Sounds sounds_;
    QList<PartCurves> keptParts_;                           // the rows' curves from last time, until the rows are there
    bool keptPlay_ = false;
    QString partsWhy_;                                      // why there are no rows
    static bool readsParts_;

    CurveWork loading_{this}, rendering_{this}, writing_{this}, reading_{this}, performing_{this};
    QTimer soon_, keepSoon_;
    CurvePlayer player_;

    CurveView* view_;
    PartRows* rows_;
    NoteEditor* notes_;
    QPushButton *recording_, *instruments_;                 // what is heard: one of the two is pressed in
    QLabel *name_, *time_, *note_, *shapesLabel_, *bpmLabel_, *beatsLabel_;
    QPushButton *open_, *take_, *export_, *play_, *zoomIn_, *zoomOut_, *zoomAll_, *undo_, *redo_, *copy_, *paste_;
    QPushButton* plain_;
    QList<QPushButton*> shapes_;
    QCheckBox* loop_;
    QDoubleSpinBox* bpm_;
    QSpinBox* beats_;
};
