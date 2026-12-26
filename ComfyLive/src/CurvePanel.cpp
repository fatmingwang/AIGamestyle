#include "CurvePanel.h"

#include "CurveView.h"
#include "NoteEditor.h"
#include "PartRows.h"
#include "SongTools.h"
#include "Workflow.h"

#include <QCheckBox>
#include <QCryptographicHash>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QShortcut>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStyle>
#include <QThread>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {

const QStringList& soundEndings()
{
    static const QStringList list{QStringLiteral("ogg"), QStringLiteral("mp3"), QStringLiteral("wav"), QStringLiteral("flac"),
                                  QStringLiteral("opus"), QStringLiteral("m4a")};
    return list;
}

// How loud it sounds: the power of its half seconds, the quiet ones left out (they do not make a track softer to the ear).
double loudnessOf(const TrackSound::Sound& s)
{
    constexpr size_t step = TrackSound::kRate;   // half a second, both sides
    std::vector<double> powers;
    for (size_t i = 0; i + step <= s.samples.size(); i += step) {
        double sum = 0;
        for (size_t k = i; k < i + step; ++k)
            sum += double(s.samples[k]) * s.samples[k];
        powers.push_back(sum / double(step));
    }
    double mean = 0;
    for (double p : powers)
        mean += p / double(powers.size());
    double sum = 0;
    int count = 0;
    for (double p : powers)
        if (p >= mean * 0.1) {
            sum += p;
            ++count;
        }
    return count ? std::sqrt(sum / count) : 0.0;
}

QString clockText(double s)
{
    return QStringLiteral("%1:%2").arg(int(s) / 60).arg(int(s) % 60, 2, 10, QLatin1Char('0'));
}

double bpmInSettings(const QString& track)   // a song made here says its tempo
{
    Workflow w;
    QString why;
    if (!CurvePanel::canTake(track) || !w.load(Workflow::settingsPathFor(track), &why))
        return 0;
    const QJsonObject graph = w.graph();
    for (const QJsonValue& node : graph) {
        const double bpm = node.toObject().value(QStringLiteral("inputs")).toObject().value(QStringLiteral("bpm")).toDouble();
        if (bpm > 0)
            return bpm;
    }
    return 0;
}

}  // namespace

// ---- CurveWork ----

CurveWork::~CurveWork()
{
    waiting_ = nullptr;
    if (thread_) {
        *cancel_ = true;
        thread_->disconnect(this);
        thread_->wait();
        delete thread_;
    }
}

void CurveWork::start(std::function<Done(const std::atomic<bool>&)> job)
{
    waiting_ = std::move(job);
    if (thread_)
        *cancel_ = true;   // the next one starts when this one has stopped
    else
        next();
}

void CurveWork::next()
{
    auto job = std::move(waiting_);
    waiting_ = nullptr;
    auto cancel = cancel_ = std::make_shared<std::atomic<bool>>(false);
    auto done = std::make_shared<Done>();
    thread_ = QThread::create([job, cancel, done] { *done = job(*cancel); });
    connect(thread_, &QThread::finished, this, [this, cancel, done] {
        thread_->deleteLater();
        thread_ = nullptr;
        if (waiting_)
            next();
        else if (!*cancel && *done)
            (*done)();
    });
    thread_->start();
}

// ---- CurvePanel ----

TrackCurves CurvePanel::copied_;
bool CurvePanel::hasCopied_ = false;
bool CurvePanel::readsParts_ = true;

CurvePanel::CurvePanel(QWidget* parent)
    : QWidget(parent), ffmpeg_(SongTools::findFfmpeg())
{
    setAcceptDrops(true);
    auto button = [this](QStyle::StandardPixmap icon = QStyle::SP_CustomBase) {
        auto* b = new QPushButton(this);
        b->setFocusPolicy(Qt::TabFocus);   // a click leaves the keys (Space, Ctrl+Z) with the picture
        if (icon != QStyle::SP_CustomBase)
            b->setIcon(style()->standardIcon(icon));
        return b;
    };
    auto* v = new QVBoxLayout(this);
    auto row = [v] {
        auto* h = new QHBoxLayout;
        v->addLayout(h);
        return h;
    };

    auto* files = row();
    open_ = button(QStyle::SP_DialogOpenButton);
    name_ = new QLabel(this);
    name_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    name_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    take_ = button(QStyle::SP_BrowserReload);
    export_ = button(QStyle::SP_DialogSaveButton);
    files->addWidget(open_);
    files->addWidget(name_, 1);
    files->addWidget(take_);
    files->addWidget(export_);

    auto* playing = row();
    play_ = button(QStyle::SP_MediaPlay);
    recording_ = button();
    instruments_ = button();
    recording_->setCheckable(true);
    instruments_->setCheckable(true);
    recording_->setChecked(true);
    plain_ = button();
    plain_->setCheckable(true);
    loop_ = new QCheckBox(this);
    loop_->setChecked(true);
    bpmLabel_ = new QLabel(this);
    bpm_ = new QDoubleSpinBox(this);
    bpm_->setRange(30, 300);
    bpm_->setDecimals(1);
    bpm_->setValue(120);
    beatsLabel_ = new QLabel(this);
    beats_ = new QSpinBox(this);
    beats_->setRange(2, 12);
    beats_->setValue(4);
    time_ = new QLabel(this);
    zoomOut_ = button();
    zoomIn_ = button();
    zoomAll_ = button();
    zoomOut_->setText(QStringLiteral("\u2212"));
    zoomIn_->setText(QStringLiteral("+"));
    zoomOut_->setFixedWidth(32);
    zoomIn_->setFixedWidth(32);
    for (QWidget* w : std::initializer_list<QWidget*>{play_, recording_, instruments_, plain_, loop_, bpmLabel_, bpm_, beatsLabel_, beats_})
        playing->addWidget(w);
    playing->addWidget(time_);
    playing->addStretch(1);
    for (QWidget* w : {zoomOut_, zoomAll_, zoomIn_})
        playing->addWidget(w);

    auto* shaping = row();
    shapesLabel_ = new QLabel(this);
    shaping->addWidget(shapesLabel_);
    using S = TrackCurves::Shape;
    for (S shape : {S::Swell, S::Grow, S::Fade, S::Stop, S::SlowDown, S::SpeedUp, S::Reset}) {
        auto* b = button();
        shapes_ << b;
        shaping->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, shape] { applyShape(shape); });
    }
    shaping->addStretch(1);
    undo_ = button(QStyle::SP_ArrowBack);
    redo_ = button(QStyle::SP_ArrowForward);
    copy_ = button();
    paste_ = button();
    for (QWidget* w : {undo_, redo_, copy_, paste_})
        shaping->addWidget(w);

    view_ = new CurveView(this);
    rows_ = new PartRows(view_);
    notes_ = new NoteEditor(view_);
    v->addWidget(view_, 1);
    note_ = new QLabel(this);
    note_->setWordWrap(true);
    v->addWidget(note_);

    soon_.setSingleShot(true);
    keepSoon_.setSingleShot(true);
    keepSoon_.setInterval(500);
    connect(&keepSoon_, &QTimer::timeout, this, &CurvePanel::keepNow);
    connect(&soon_, &QTimer::timeout, this, [this] {
        if (!source_)
            return;
        if (rendering_.isRunning()) {   // it is heard first: a long drag is heard on its way
            soon_.start(20);
            return;
        }
        if (curves_.playParts && soundsMissing()) {
            playParts();   // (then this again)
            return;
        }
        rendering_.start([source = source_, curves = curves_, sounds = sounds_, how = howPlayed(), this](const std::atomic<bool>& cancel) -> CurveWork::Done {
            const TrackSound::SoundPtr base = curves.playParts ? TrackParts::mix(source, curves.parts, how, sounds) : source;
            const TrackSound::Rendered made = base ? TrackSound::render(base, curves, &cancel) : TrackSound::Rendered();
            if (!made.sound)
                return {};
            const double was = loudnessOf(*source), now = loudnessOf(*made.sound);
            return [this, source, made, gain = was > 0 ? std::clamp(now / was, 0.05, 2.0) : 1.0] {
                if (source != source_)
                    return;   // another track was opened meanwhile
                rendered_ = made;
                originalGain_ = gain;
                showSound();
                updateButtons();
                emit heard();
                if (first_) {
                    first_ = false;
                    emit opened(true);
                    readParts();
                }
            };
        });
    });

    connect(open_, &QPushButton::clicked, this, &CurvePanel::onOpen);
    connect(export_, &QPushButton::clicked, this, &CurvePanel::onExport);
    connect(take_, &QPushButton::clicked, this, [this] {
        taking_ = true;
        player_.pause();
        updateButtons();
        say(tr("Making the song again with a new seed; the curves stay. Its progress is in the first tab."));
        emit takeWanted(Workflow::settingsPathFor(path_));
    });
    connect(play_, &QPushButton::clicked, this, [this] { player_.isPlaying() ? player_.pause() : player_.play(); });
    connect(recording_, &QPushButton::clicked, this, [this] { useParts(false); });
    connect(instruments_, &QPushButton::clicked, this, [this] { useParts(true); });
    connect(rows_, &PartRows::picked, view_, &CurveView::setActivePart);
    connect(rows_, &PartRows::changed, this, [this](int row, const PartCurves& part) {
        if (row >= curves_.parts.size())
            return;
        TrackCurves c = curves_;
        c.parts[row] = part;
        c.playParts = true;   // a change is heard
        setCurves(c, true);
    });
    connect(rows_, &PartRows::notesWanted, this, &CurvePanel::openNotes);
    connect(notes_, &NoteEditor::edited, this, &CurvePanel::changeNotes);
    connect(notes_, &NoteEditor::closed, this, &CurvePanel::retranslate);
    connect(notes_, &NoteEditor::asHeard, this, [this](int row) {
        TrackCurves c = curves_;
        c.parts[row].notes = nullptr;
        setCurves(c, true);
    });
    connect(notes_, &NoteEditor::moved, this, [this](int from, const QList<int>& which, int to) {
        TrackCurves c = curves_;
        auto left = std::make_shared<std::vector<PartNote>>(), there = std::make_shared<std::vector<PartNote>>(*TrackParts::notesOf(parts_, c.parts, to));
        const auto all = TrackParts::notesOf(parts_, c.parts, from);
        for (int i = 0; i < int(all->size()); ++i)
            (which.contains(i) ? there : left)->push_back((*all)[size_t(i)]);
        c.parts[from].notes = left;
        c.parts[to].notes = there;
        c.playParts = true;
        setCurves(c, true);
        say(tr("%1 notes went to: %2").arg(which.size()).arg(PartRows::soundName(c.parts[to].sound)));
    });
    connect(notes_, &NoteEditor::touched, this, [this](int row, int key) {
        if (row < int(parts_.size()) && !parts_[size_t(row)].drums)
            player_.ping(TrackSound::tone(key));
    });
    connect(view_, &CurveView::activeChanged, this, &CurvePanel::updateRange);
    connect(plain_, &QPushButton::toggled, this, &CurvePanel::showSound);
    connect(loop_, &QCheckBox::toggled, this, [this](bool on) {
        if (curves_.loop == on || !source_)
            return;
        TrackCurves c = curves_;
        c.loop = on;
        c.tie();
        setCurves(c, true);
        updateRange();
    });
    auto bars = [this] {
        view_->setBars(bpm_->value(), beats_->value());
        updateRange();
        keep();
        if (curves_.playParts)
            renderSoon();   // (half and double speed follow the bars)
    };
    connect(bpm_, &QDoubleSpinBox::valueChanged, this, bars);
    connect(beats_, &QSpinBox::valueChanged, this, bars);
    connect(zoomIn_, &QPushButton::clicked, this, [this] { view_->zoom(1.5); });
    connect(zoomOut_, &QPushButton::clicked, this, [this] { view_->zoom(1 / 1.5); });
    connect(zoomAll_, &QPushButton::clicked, this, [this] { view_->zoom(0); });
    connect(undo_, &QPushButton::clicked, this, [this] { go(-1); });
    connect(redo_, &QPushButton::clicked, this, [this] { go(+1); });
    connect(copy_, &QPushButton::clicked, this, [this] {
        copied_ = curves_;
        hasCopied_ = true;
        updateButtons();
        say(tr("The curves are copied: open another track and paste them there."));
    });
    connect(paste_, &QPushButton::clicked, this, [this] {
        TrackCurves c = copied_;
        c.loop = curves_.loop;
        c.parts = curves_.parts;   // another track has other instruments
        c.playParts = curves_.playParts;
        c.tie();
        setCurves(c, true);
    });
    connect(view_, &CurveView::edited, this, [this](const TrackCurves& c, bool finished) {
        const bool instrument = view_->activePart() >= 0;
        curves_ = c;
        if (instrument)
            curves_.playParts = true;   // an instrument's curve is changed: so it is heard
        if (finished)
            setCurves(TrackCurves(curves_), true);
        else
            renderSoon();
    });
    connect(view_, &CurveView::selectionChanged, this, &CurvePanel::updateRange);
    connect(view_, &CurveView::seekWanted, this, [this](double s) { player_.seek(s); });
    connect(&player_, &CurvePlayer::positionChanged, this, [this](double s) {
        view_->setPlayhead(s, player_.isPlaying());
        const TimeMap& map = (plain_->isChecked() ? original_ : rendered_).map;
        time_->setText(QStringLiteral("   %1 / %2").arg(clockText(map.toResult(s)), clockText(map.resultSeconds())));
    });
    connect(&player_, &CurvePlayer::stateChanged, this, [this](bool on) {
        play_->setIcon(style()->standardIcon(on ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay));
        play_->setText(on ? tr("Pause") : tr("Play"));
    });
    auto key = [this](const QKeySequence& keys, QPushButton* b) {
        auto* s = new QShortcut(keys, this);
        s->setContext(Qt::WidgetWithChildrenShortcut);
        connect(s, &QShortcut::activated, b, &QPushButton::click);
    };
    key(QKeySequence(Qt::Key_Space), play_);
    key(QKeySequence::Undo, undo_);
    key(QKeySequence::Redo, redo_);

    retranslate();
    updateButtons();
}

CurvePanel::~CurvePanel()
{
    if (keepSoon_.isActive())
        keepNow();
}

bool CurvePanel::soundsMissing() const
{
    for (int i = 0; i < curves_.parts.size(); ++i)
        if (curves_.parts[i].sound != TrackParts::kRecording && !sounds_.contains(TrackParts::fileOf(i, curves_.parts[i], howPlayed())))
            return true;
    return false;
}

void CurvePanel::changeEvent(QEvent* e)
{
    if (e->type() == QEvent::LanguageChange)
        retranslate();
    QWidget::changeEvent(e);
}

void CurvePanel::retranslate()
{
    open_->setText(tr("Open a track..."));
    take_->setText(tr("New take"));
    take_->setToolTip(tr("Makes this song again with a new seed and keeps the curves you drew. Only for a song made with ComfyLive (its settings .json is beside it)."));
    export_->setText(tr("Export..."));
    export_->setToolTip(tr("Writes the track with the curves to a new file: for the game (OGG, -18 LUFS), or OGG, MP3, WAV"));
    play_->setText(player_.isPlaying() ? tr("Pause") : tr("Play"));
    play_->setToolTip(tr("Space. With a part chosen, only that part, round and round"));
    plain_->setText(tr("Original"));
    plain_->setToolTip(tr("Pressed in: the track without the curves, just as loud, to compare"));
    recording_->setText(tr("AI recording"));
    recording_->setToolTip(tr("Hear the track as the AI made it, with the curves of the whole track"));
    instruments_->setText(tr("Instruments"));
    rows_->retranslate();
    notes_->retranslate();
    loop_->setText(tr("Repeats"));
    loop_->setToolTip(tr("Music that plays round and round (battle, places): both ends of each curve stay the same, so no jump is heard. Off for a song with an end"));
    bpmLabel_->setText(tr("BPM"));
    bpm_->setToolTip(tr("Beats a minute, for the bar lines. Heard from the track; correct it when the lines do not fit"));
    beatsLabel_->setText(tr("Beats in a bar"));
    zoomAll_->setText(tr("Whole track"));
    zoomIn_->setToolTip(tr("Zoom (Ctrl + mouse wheel)"));
    zoomOut_->setToolTip(zoomIn_->toolTip());
    const QString names[] = {tr("Swell"), tr("Grow louder"), tr("Fade away"), tr("Sudden stop"), tr("Slow down"), tr("Speed up"), tr("Reset")};
    const QString tips[] = {tr("Louder up to the middle, then back"), tr("Starts quiet, ends loud"), tr("Becomes quiet at the end"),
                            tr("The last quarter is silent: what comes next hits harder"), tr("Slower and slower, then the old speed again"),
                            tr("Faster and faster, then the old speed again"), tr("The track as it was")};
    for (int i = 0; i < shapes_.size(); ++i) {
        shapes_[i]->setText(names[i]);
        shapes_[i]->setToolTip(tips[i]);
    }
    undo_->setText(tr("Undo"));
    redo_->setText(tr("Redo"));
    copy_->setText(tr("Copy curves"));
    paste_->setText(tr("Paste curves"));
    paste_->setToolTip(tr("The curves copied from another track, for example a boss's first half on its second"));
    view_->setEmptyText(tr("Open a finished track (or drop one here) to see its melody and draw how loud and how fast each part is.\n"
                           "A song made in the first tab comes here with its \"Curves...\" button."));
    if (path_.isEmpty())
        name_->setText(tr("No track open"));
    updateRange();
    if (!source_)
        note_->clear();
    else if (notes_->row() >= 0)
        say(tr("Drag a note up or down: another note. Sideways: earlier or later. Its right end: longer. Double click: a new note, or takes one away. "
               "Drag beside the notes to choose several. The instrument plays the change after a moment."));
    else
        say(tr("Drag a bar of the melody up or down: louder or quieter. Drag the points of the curves; press on a curve for a new point, "
               "right click takes one away. Drag the red marker to go to a bar. "
               "The melody is what the computer hears: a guess where many instruments or voices play."));
}

void CurvePanel::say(const QString& text) { note_->setText(text); }

void CurvePanel::updateButtons()
{
    const bool on = source_ != nullptr && !loading_.isRunning();
    for (QWidget* w : std::initializer_list<QWidget*>{play_, plain_, loop_, bpm_, beats_, zoomIn_, zoomOut_, zoomAll_, copy_})
        w->setEnabled(on);
    for (QPushButton* b : shapes_)
        b->setEnabled(on);
    recording_->setEnabled(on);
    recording_->setChecked(!curves_.playParts);
    instruments_->setChecked(curves_.playParts);
    instruments_->setEnabled(on && !parts_.empty());
    instruments_->setToolTip(parts_.empty() ? partsWhy_.isEmpty() ? tr("The instruments are still being heard") : partsWhy_
                                            : tr("Hear the track played again by recorded instruments, each with its own row: volume, mute, speed, sound"));
    export_->setEnabled(on && !exporting_ && !performing_.isRunning());
    take_->setEnabled(on && !taking_ && canTake(path_));
    paste_->setEnabled(on && hasCopied_);
    undo_->setEnabled(on && step_ > 0);
    redo_->setEnabled(on && step_ + 1 < steps_.size());
}

bool CurvePanel::canTake(const QString& path)
{
    return !path.isEmpty() && QFileInfo(Workflow::settingsPathFor(path)).isFile();
}

QString CurvePanel::keptPath(const QString& track)
{
    QFile f(track);
    QCryptographicHash hash(QCryptographicHash::Sha1);
    if (!f.open(QIODevice::ReadOnly) || !hash.addData(&f))
        return {};
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/curves/") +
           QString::fromLatin1(hash.result().toHex()) + QStringLiteral(".json");
}

void CurvePanel::openTrack(const QString& path) { load(path, false); }

void CurvePanel::takeReady(const QString& path)
{
    if (!taking_)
        return;
    taking_ = false;
    load(path, true);
}

void CurvePanel::takeFailed(const QString& why)
{
    if (!taking_)
        return;
    taking_ = false;
    updateButtons();
    say(tr("No new take: %1").arg(why));
}

void CurvePanel::load(const QString& path, bool keepCurves)
{
    player_.pause();
    soon_.stop();
    say(tr("Reading %1 and listening for its melody ...").arg(QFileInfo(path).fileName()));
    loading_.start([this, path, keepCurves, ffmpeg = ffmpeg_](const std::atomic<bool>&) -> CurveWork::Done {
        QString why;
        const TrackSound::SoundPtr sound = TrackSound::read(ffmpeg, path, &why);
        if (!sound)
            return [this, path, why] {
                updateButtons();
                say(tr("Could not open %1:\n%2").arg(QDir::toNativeSeparators(path), why));
                emit opened(false);
            };
        const TrackSound::Heard heard = TrackSound::listen(*sound);
        const TrackSound::Rendered plain = TrackSound::render(sound, TrackCurves());
        const QString kept = keptPath(path);
        return [this, path, kept, keepCurves, sound, heard, plain] {
            if (keepSoon_.isActive()) {   // the track before: its last change
                keepSoon_.stop();
                keepNow();
            }
            path_ = path;
            kept_.clear();   // (nothing is kept while the boxes below are being set)
            source_ = sound;
            parts_.clear();
            sounds_.clear();
            partsWhy_.clear();
            original_ = rendered_ = plain;
            originalGain_ = 1;
            name_->setText(QStringLiteral("%1   (%2)").arg(QFileInfo(path).fileName(), clockText(sound->seconds())));
            name_->setToolTip(QDir::toNativeSeparators(path));
            view_->setTrack(heard, sound->seconds());
            view_->setParts({});
            double bpm = bpmInSettings(path);
            bpm = bpm > 0 ? bpm : heard.bpm;
            int beats = keepCurves ? beats_->value() : 4;
            TrackCurves curves = keepCurves ? curves_ : TrackCurves();
            QFile f(kept);
            if (!keepCurves && f.open(QIODevice::ReadOnly)) {
                const QJsonObject json = QJsonDocument::fromJson(f.readAll()).object();
                if (TrackCurves::fromJson(json, &curves)) {
                    bpm = json.value(QStringLiteral("bpm")).toDouble(bpm);
                    beats = json.value(QStringLiteral("beats")).toInt(beats);
                }
            }
            keptParts_ = keepCurves ? QList<PartCurves>() : curves.parts;   // a new take has other notes
            keptPlay_ = curves.playParts;
            curves.parts.clear();   // they come when the instruments are heard (readParts)
            curves.playParts = false;
            bpm_->setValue(bpm);
            beats_->setValue(beats);
            view_->setBars(bpm_->value(), beats_->value());
            plain_->setChecked(false);
            steps_.clear();
            kept_ = kept;
            first_ = true;
            setCurves(curves, true);
            player_.setRendered(rendered_);
            player_.seek(0);
            updateRange();
            retranslate();
            emit logLine(tr("curves: %1").arg(QDir::toNativeSeparators(path)));
        };
    });
    updateButtons();
}

void CurvePanel::setCurves(const TrackCurves& curves, bool step)
{
    curves_ = curves;
    if (step) {
        if (!steps_.isEmpty())
            steps_.resize(step_ + 1);   // what was undone is gone
        steps_ << curves;
        if (steps_.size() > 200)
            steps_.removeFirst();
        step_ = int(steps_.size()) - 1;
    }
    view_->setCurves(curves);
    rows_->setParts(curves.parts);
    notes_->setParts(parts_, curves.parts);
    {
        const QSignalBlocker quiet(loop_);
        loop_->setChecked(curves.loop);
    }
    keep();
    updateButtons();
    renderSoon(0);
}

TrackParts::Playing CurvePanel::howPlayed() const { return {bpm_->value(), beats_->value(), curves_.loop}; }

QString CurvePanel::partsFolder() const { return QFileInfo(kept_).absolutePath() + QLatin1Char('/') + QFileInfo(kept_).completeBaseName() + QStringLiteral("_parts"); }

void CurvePanel::readParts()
{
    if (!readsParts_ || !source_)
        return;
    if (!TrackParts::isThere(&partsWhy_)) {
        updateButtons();
        say(partsWhy_);
        emit partsReady(false);
        return;
    }
    say(tr("Hearing the instruments: their rows come in about 10 seconds. You can already play and draw."));
    reading_.start([this, source = source_, folder = partsFolder(), ffmpeg = ffmpeg_](const std::atomic<bool>& cancel) -> CurveWork::Done {
        QString why;
        const TrackParts::Parts parts = TrackParts::read(ffmpeg, *source, folder, cancel, &why);
        return [this, source, parts, why] {
            if (source != source_)
                return;   // another track was opened meanwhile
            parts_ = parts;
            partsWhy_ = parts.empty() ? tr("No instruments: %1").arg(why) : QString();
            if (parts.empty()) {
                updateButtons();
                say(partsWhy_);
                emit partsReady(false);
                return;
            }
            // the rows as they were kept, if they are this track's; every step of Undo gets them, so that Undo never takes them away
            QList<PartCurves> rows = TrackParts::firstCurves(parts);
            bool on = false;
            if (keptParts_.size() == rows.size()) {
                rows = keptParts_;
                on = keptPlay_;
            }
            for (TrackCurves& step : steps_) {
                step.parts = rows;
                step.playParts = on;
            }
            TrackCurves c = curves_;
            c.parts = rows;
            c.playParts = on;
            view_->setParts(parts);
            setCurves(c, false);
            retranslate();
            emit partsReady(true);
        };
    });
}

void CurvePanel::playParts()
{
    if (performing_.isRunning())
        return;
    say(tr("The instruments play their rows: some seconds ..."));
    performing_.start([this, source = source_, folder = partsFolder(), parts = curves_.parts, how = howPlayed(), sounds = sounds_,
                       ffmpeg = ffmpeg_](const std::atomic<bool>& cancel) mutable -> CurveWork::Done {
        QString why;
        const bool ok = TrackParts::play(ffmpeg, folder, parts, how, cancel, &sounds, &why);
        return [this, source, ok, why, sounds] {
            if (source != source_)
                return;
            if (ok) {
                sounds_ = sounds;
                retranslate();
            } else {   // back to what can be heard
                curves_.playParts = false;
                say(tr("The instruments could not play: %1").arg(why));
            }
            updateButtons();
            renderSoon(0);
        };
    });
    updateButtons();
}

void CurvePanel::openNotes(int row)
{
    notes_->open(row);
    if (notes_->row() < 0)
        return;
    view_->setActivePart(row);
    const double bar = 60 / bpm_->value() * beats_->value(), seconds = source_->seconds();
    if (view_->window().shown * seconds > 9 * bar && seconds > 9 * bar)   // eight bars: notes big enough to take
        view_->zoomTo(player_.position() / seconds, 8 * bar / seconds);
    retranslate();
    if (soundsMissing())   // made ready while the user looks: the first change is heard soon
        playParts();
}

void CurvePanel::changeNotes(int row, const std::vector<PartNote>& notes)
{
    TrackCurves c = curves_;
    c.parts[row].notes = std::make_shared<std::vector<PartNote>>(notes);
    c.playParts = true;
    setCurves(c, true);
}

void CurvePanel::useParts(bool on)
{
    TrackCurves c = curves_;
    c.playParts = on && !c.parts.isEmpty();
    plain_->setChecked(false);
    setCurves(c, true);
}

void CurvePanel::go(int step)
{
    if (step_ + step < 0 || step_ + step >= steps_.size())
        return;
    step_ += step;
    setCurves(steps_[step_], false);
    updateRange();
}

void CurvePanel::applyShape(TrackCurves::Shape shape)
{
    const bool part = view_->hasSelection();
    if (!part && shape != TrackCurves::Shape::Reset) {
        say(tr("First choose a part: drag along the lane under the bar numbers."));
        return;
    }
    TrackCurves c = curves_;
    const int row = shape == TrackCurves::Shape::SlowDown || shape == TrackCurves::Shape::SpeedUp ? -1 : view_->activePart();
    c.applyShape(shape, part ? view_->selectionFrom() : 0.0, part ? view_->selectionTo() : 1.0, source_->seconds(), row);
    c.playParts = c.playParts || row >= 0;
    setCurves(c, true);
}

void CurvePanel::renderSoon(int ms)
{
    if (!soon_.isActive() || ms < soon_.remainingTime())
        soon_.start(ms);
}

void CurvePanel::showSound()
{
    if (!source_)
        return;
    if (plain_->isChecked())
        player_.setRendered(original_, originalGain_);
    else
        player_.setRendered(rendered_);
    emit player_.positionChanged(player_.position());
}

void CurvePanel::updateRange()
{
    const double seconds = source_ ? source_->seconds() : 0;
    const bool part = source_ && view_->hasSelection();
    player_.setRange(part ? view_->selectionFrom() * seconds : 0, part ? view_->selectionTo() * seconds : 0);
    player_.setRepeat(part || curves_.loop);
    if (!part) {
        shapesLabel_->setText(tr("Shape a part (none chosen):"));
        shapesLabel_->setToolTip(tr("Drag along the lane under the bar numbers"));
        return;
    }
    const double bar = 60.0 / bpm_->value() * beats_->value();
    const int first = int(view_->selectionFrom() * seconds / bar + 0.001) + 1;
    const int last = std::max(first, int(std::ceil(view_->selectionTo() * seconds / bar - 0.001)));
    const int row = view_->activePart();
    const QString who = row >= 0 && row < curves_.parts.size() ? PartRows::soundName(curves_.parts[row].sound) : tr("whole track");
    shapesLabel_->setText((first == last ? tr("Shape bar %1").arg(first) : tr("Shape bars %1 to %2").arg(first).arg(last)) + QStringLiteral(" (") + who + QStringLiteral("):"));
}

void CurvePanel::keep()
{
    if (keeping_ && !kept_.isEmpty())
        keepSoon_.start();
}

void CurvePanel::keepNow()
{
    if (!keeping_ || kept_.isEmpty() || !source_)
        return;
    const bool rows = std::any_of(curves_.parts.begin(), curves_.parts.end(), [](const PartCurves& p) { return p.speed != 1 || p.alone || p.notes || !p.volume.isFlat(); });
    if (curves_.isFlat() && !rows && !curves_.playParts && !QFileInfo::exists(kept_))
        return;   // a track that was only looked at leaves nothing behind
    TrackCurves kept = curves_;
    if (kept.parts.isEmpty()) {
        kept.parts = keptParts_;
        kept.playParts = keptPlay_;
    }
    QJsonObject json = kept.toJson();
    json.insert(QStringLiteral("track"), QFileInfo(path_).fileName());
    json.insert(QStringLiteral("bpm"), bpm_->value());
    json.insert(QStringLiteral("beats"), beats_->value());
    QDir().mkpath(QFileInfo(kept_).absolutePath());
    QSaveFile f(kept_);
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(json).toJson()) < 0 || !f.commit())
        say(tr("Could not write %1").arg(QDir::toNativeSeparators(kept_)));
}

void CurvePanel::pressTake() { take_->click(); }

void CurvePanel::showExampleNotes()
{
    openNotes(1);
    QKeyEvent all(QEvent::KeyPress, Qt::Key_A, Qt::ControlModifier);
    QCoreApplication::sendEvent(notes_->roll(), &all);
}

void CurvePanel::setExampleParts()
{
    if (curves_.parts.size() < 3 || !source_)
        return;
    TrackCurves c = curves_;
    const int drums = int(c.parts.size()) - 2;
    c.applyShape(TrackCurves::Shape::Grow, 0.25, 0.5, source_->seconds(), 0);
    c.parts[drums].volume.setPoints({{0, 0}, {0.45, -6}, {0.55, 6}, {0.95, 6}, {1, 0}});
    c.parts[1].muted = true;
    c.playParts = true;
    setCurves(c, true);
    view_->setActivePart(0);
    player_.seek(source_->seconds() * 0.3);
}

void CurvePanel::setExample()
{
    TrackCurves c;
    c.loop = true;
    const double s = source_ ? source_->seconds() : 40;
    c.applyShape(TrackCurves::Shape::Swell, 0.10, 0.35, s);
    c.applyShape(TrackCurves::Shape::Stop, 0.40, 0.55, s);
    c.applyShape(TrackCurves::Shape::SlowDown, 0.60, 0.80, s);
    setCurves(c, true);
    view_->setSelection(0.60, 0.80);
}

void CurvePanel::onOpen()
{
    QSettings s(QStringLiteral("MyWork"), QStringLiteral("ComfyLive"));
    const QString path = QFileDialog::getOpenFileName(this, tr("Open a track"), s.value(QStringLiteral("lastTrackDir")).toString(),
                                                      tr("Music") + QStringLiteral(" (*.") + soundEndings().join(QStringLiteral(" *.")) + QStringLiteral(")"));
    if (path.isEmpty())
        return;
    s.setValue(QStringLiteral("lastTrackDir"), QFileInfo(path).absolutePath());
    openTrack(path);
}

void CurvePanel::onExport()
{
    QSettings s(QStringLiteral("MyWork"), QStringLiteral("ComfyLive"));
    const QStringList kinds{tr("For the game: OGG, 32 kHz, -18 LUFS (*.ogg)"), tr("OGG, as loud as here (*.ogg)"), QStringLiteral("MP3 (*.mp3)"), QStringLiteral("WAV (*.wav)")};
    const QString dir = s.value(QStringLiteral("lastExportDir"), QFileInfo(path_).absolutePath()).toString();
    QString kind = kinds.first();
    QString path = QFileDialog::getSaveFileName(this, tr("Export the track with its curves"), QDir(dir).filePath(QFileInfo(path_).completeBaseName() + QStringLiteral("_curves.ogg")),
                                                kinds.join(QStringLiteral(";;")), &kind);
    if (path.isEmpty())
        return;
    const int picked = std::max(0, int(kinds.indexOf(kind)));
    const QString ending = picked == 2 ? QStringLiteral("mp3") : picked == 3 ? QStringLiteral("wav") : QStringLiteral("ogg");
    if (QFileInfo(path).suffix().toLower() != ending) {
        path += QLatin1Char('.') + ending;
        if (QFileInfo::exists(path) && QMessageBox::question(this, tr("ComfyLive"), tr("%1 exists. Replace it?").arg(QFileInfo(path).fileName())) != QMessageBox::Yes)
            return;
    }
    s.setValue(QStringLiteral("lastExportDir"), QFileInfo(path).absolutePath());
    exporting_ = true;
    updateButtons();
    say(tr("Writing %1 ...").arg(QDir::toNativeSeparators(path)));
    writing_.start([this, source = source_, curves = curves_, sounds = sounds_, how = howPlayed(), folder = partsFolder(), path, picked,
                    ffmpeg = ffmpeg_](const std::atomic<bool>& cancel) mutable -> CurveWork::Done {
        QString why;
        TrackSound::SoundPtr base = source;   // (its own: the newest curves may still be waiting)
        if (curves.playParts)
            base = TrackParts::play(ffmpeg, folder, curves.parts, how, cancel, &sounds, &why) ? TrackParts::mix(source, curves.parts, how, sounds) : nullptr;
        const TrackSound::Rendered made = base ? TrackSound::render(base, curves, &cancel) : TrackSound::Rendered();
        const bool ok = made.sound && TrackSound::write(ffmpeg, *made.sound, path, static_cast<TrackSound::Format>(picked), &why);
        return [this, ok, why, path] {
            exporting_ = false;
            updateButtons();
            const QString shown = QDir::toNativeSeparators(path);
            say(ok ? tr("Written: %1").arg(shown) : tr("Could not write %1").arg(shown) + QStringLiteral(": ") + why);
            emit logLine(note_->text());
        };
    });
}

void CurvePanel::dragEnterEvent(QDragEnterEvent* e)
{
    const QList<QUrl> urls = e->mimeData()->urls();
    if (urls.size() == 1 && soundEndings().contains(QFileInfo(urls.first().toLocalFile()).suffix().toLower()))
        e->acceptProposedAction();
}

void CurvePanel::dropEvent(QDropEvent* e)
{
    openTrack(e->mimeData()->urls().first().toLocalFile());
}
