#include "CurveChecks.h"

#include "CurvePanel.h"
#include "CurveView.h"
#include "CurvePlayer.h"
#include "CurveSpeed.h"
#include "MainWindow.h"
#include "NoteEditor.h"
#include "SongTools.h"
#include "TrackParts.h"
#include "TrackSound.h"
#include "Translator.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

using TrackSound::kRate;
constexpr double kPi = 3.14159265358979323846;

QString optionValue(const QStringList& args, const QString& name, const QString& fallback = QString())
{
    for (const QString& a : args)
        if (a.startsWith(name + QLatin1Char('=')))
            return a.mid(name.size() + 1);
    return fallback;
}

void say(const QString& text)
{
    std::fprintf(stdout, "%s\n", text.toUtf8().constData());
    std::fflush(stdout);
}

std::shared_ptr<TrackSound::Sound> silence(double seconds)
{
    auto s = std::make_shared<TrackSound::Sound>();
    s->samples.assign(size_t(seconds * kRate) * 2, 0.0f);
    return s;
}

void addTone(TrackSound::Sound& s, double from, double seconds, double hz, double loud, bool overtones = false)
{
    const size_t begin = size_t(from * kRate), end = std::min(s.frames(), size_t((from + seconds) * kRate));
    for (size_t i = begin; i < end; ++i) {
        const double t = double(i) / kRate, edge = std::min({1.0, (t - from) / 0.01, (from + seconds - t) / 0.01});
        double x = 0;
        for (int h = 1; h <= (overtones ? 5 : 1); ++h)
            x += std::sin(2 * kPi * hz * h * t) / h;
        for (int c = 0; c < 2; ++c)
            s.samples[i * 2 + size_t(c)] += float(x * loud * edge);
    }
}

double loudness(const TrackSound::Sound& s, double from, double to)
{
    double sum = 0;
    const size_t a = size_t(from * kRate), b = std::min(s.frames(), size_t(to * kRate));
    for (size_t i = a; i < b; ++i)
        sum += double(s.samples[i * 2]) * s.samples[i * 2];
    return std::sqrt(sum / double(std::max<size_t>(1, b - a)));
}

double pitch(const TrackSound::Sound& s, double from, double to)   // of one plain tone: its crossings of zero
{
    const size_t a = size_t(from * kRate), b = std::min(s.frames(), size_t(to * kRate));
    size_t first = 0, last = 0;
    int count = 0;
    for (size_t i = a + 1; i < b; ++i)
        if (s.samples[(i - 1) * 2] <= 0 && s.samples[i * 2] > 0) {
            (count++ ? last : first) = i;
        }
    return count > 1 ? (count - 1) * double(kRate) / double(last - first) : 0;
}

void mouse(QWidget& w, QEvent::Type type, QPointF at, Qt::MouseButton button = Qt::LeftButton)
{
    QMouseEvent e(type, at, w.mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : button,
                  type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::MouseButtons(button), Qt::NoModifier);
    QApplication::sendEvent(&w, &e);
}

void drag(QWidget& w, QPointF from, QPointF to)
{
    mouse(w, QEvent::MouseButtonPress, from);
    for (int i = 1; i <= 5; ++i)
        mouse(w, QEvent::MouseMove, from + (to - from) * i / 5.0);
    mouse(w, QEvent::MouseButtonRelease, to);
}

// The player without a device: what it would play. It is silent when ComfyLive is not in front, so a window (not on the screen) is.
void checkPlayer(const std::function<void(const QString&, bool)>& has)
{
    auto tone = silence(8);
    addTone(*tone, 0, 8, 440, 0.2);
    TrackCurves slow;
    slow.speed.setPoints({{0, 0.5}, {1, 0.5}});
    const TrackSound::Rendered plain = TrackSound::render(tone, TrackCurves()), half = TrackSound::render(tone, slow);
    QWidget front;
    front.show();
    front.activateWindow();
    QApplication::processEvents();
    CurvePlayer player;
    std::vector<float> out(size_t(kRate) * 2);
    double step = 0, where = 0;
    float last = 0, loudest = 0;
    auto run = [&](double seconds) {
        for (int left = int(seconds * kRate); left > 0; left -= 480) {
            const int count = std::min(left, 480);
            player.fill(out.data(), unsigned(count));
            for (int i = 0; i < count; ++i) {
                if (std::abs(out[size_t(i) * 2] - last) > step) {
                    step = std::abs(out[size_t(i) * 2] - last);
                    where = player.position();
                }
                last = out[size_t(i) * 2];
                loudest = std::max(loudest, last);
            }
        }
    };
    player.setRendered(plain);
    player.play();
    run(3);
    has(QStringLiteral("the player goes on second by second (%1)").arg(player.position()), std::abs(player.position() - 3) < 0.01);
    player.setRendered(half);
    has(QStringLiteral("new curves while it plays: the same place in the music (%1)").arg(player.position()), std::abs(player.position() - 3) < 0.01);
    run(2);
    has(QStringLiteral("   and on at their speed (%1)").arg(player.position()), std::abs(player.position() - 4) < 0.01);
    player.setRange(5, 6);
    run(1);
    const double inside = player.position();
    run(2);
    has(QStringLiteral("a chosen part goes round and round (%1)").arg(inside), std::abs(inside - 5.5) < 0.01 && std::abs(player.position() - 5.5) < 0.01);
    player.setRange(0, 0);
    player.setRepeat(false);
    player.seek(7.5);
    run(2);
    has(QStringLiteral("a song with an end stops there"), !player.isPlaying());
    player.setRepeat(true);
    player.play();
    run(17);
    has(QStringLiteral("music that repeats goes on (%1)").arg(player.position()), player.isPlaying());
    has(QStringLiteral("no click in all of it (loudest %1, largest step %2 at %3 s)").arg(loudest, 0, 'f', 2).arg(step, 0, 'f', 4).arg(where, 0, 'f', 2), loudest > 0.15f && step < 0.03);
    emit qGuiApp->applicationStateChanged(Qt::ApplicationInactive);   // (as when another program comes to the front)
    run(0.1);
    loudest = 0;
    run(0.5);
    has(QStringLiteral("not in front: silent (%1)").arg(loudest), loudest == 0);
}

// The picture and the tab, with a mouse that is not there. Writes only to Qt's test folder and dir.
void checkWindow(const QString& dir, const std::function<void(const QString&, bool)>& has)
{
    TrackSound::Heard heard;
    heard.loudness.assign(320, 0.5f);
    heard.peak = heard.loudness;
    heard.tune.assign(320, 60.0f);
    CurveView view;
    view.resize(988, 600);   // 800 pixels of track from 176: time to 30, part to 48, melody to 255, volume 261..427, speed 433..585
    view.setTrack(heard, 16);
    view.setBars(120, 4);    // 8 bars of 100 pixels
    TrackCurves now;
    int finished = 0;
    double seek = -1;
    QObject::connect(&view, &CurveView::edited, [&](const TrackCurves& c, bool done) { now = c; finished += done; });
    QObject::connect(&view, &CurveView::seekWanted, [&](double s) { seek = s; });
    mouse(view, QEvent::MouseButtonPress, {378, 15});
    mouse(view, QEvent::MouseButtonRelease, {378, 15});
    has(QStringLiteral("a click on the bar numbers brings the marker there (%1 s)").arg(seek), std::abs(seek - 4) < 0.01);
    drag(view, {376, 15}, {579, 20});
    has(QStringLiteral("the marker is dragged, to the beat (%1 s)").arg(seek), std::abs(seek - 8) < 0.01 && !view.hasSelection());
    drag(view, {577, 150}, {677, 160});
    has(QStringLiteral("and by its line in the melody (%1 s)").arg(seek), std::abs(seek - 10) < 0.01 && finished == 0);
    QKeyEvent left(QEvent::KeyPress, Qt::Key_Left, Qt::NoModifier);
    QApplication::sendEvent(&view, &left);
    has(QStringLiteral("Left: a bar back (%1 s)").arg(seek), std::abs(seek - 8) < 0.01);
    drag(view, {278, 39}, {474, 41});
    has(QStringLiteral("a drag along the lane under them chooses to the beat (%1 to %2)").arg(view.selectionFrom()).arg(view.selectionTo()),
        std::abs(view.selectionFrom() - 0.125) < 1e-6 && std::abs(view.selectionTo() - 0.375) < 1e-6);
    view.setSelection(0, 0);
    drag(view, {576, 300}, {616, 400});
    has(QStringLiteral("a drag in the volume makes a point and moves it: one step of Undo"),
        finished == 1 && now.volume.points().size() == 3 && std::abs(now.volume.points()[1].at - 0.55) < 0.01 && now.volume.points()[1].value < -20 && now.speed.isFlat());
    drag(view, {176, 329}, {176, 300});
    has(QStringLiteral("an end is dragged, and the other end with it"), now.volume.points().first().value > 1 && now.volume.points().first().value == now.volume.points().last().value);
    mouse(view, QEvent::MouseButtonPress, {616, 400}, Qt::RightButton);
    has(QStringLiteral("a right click takes the point away"), now.volume.points().size() == 2);
    view.setCurves(TrackCurves());
    drag(view, {426, 150}, {428, 100});
    has(QStringLiteral("a bar of the melody dragged up: +%1 dB in that bar only").arg(now.volume.valueAt(2.5 / 8), 0, 'f', 1),
        std::abs(now.volume.valueAt(2.5 / 8) - 6) < 0.01 && std::abs(now.volume.valueAt(1.9 / 8)) < 0.01 && std::abs(now.volume.valueAt(3.1 / 8)) < 0.01);

    // two instruments and the recording
    TrackParts::Parts parts(2);
    parts[0].sound = QStringLiteral("cello");
    parts[1].sound = QStringLiteral("flute");
    parts[0].notes = {{0, 1, 50, 0.8f}, {1.5f, 2, 52, 0.8f}, {2, 3, 55, 0.8f}};
    TrackCurves with;
    with.parts = TrackParts::firstCurves(parts);
    view.resize(988, 800);
    view.setParts(parts);
    view.setCurves(with);
    const QRect flute = view.partHeader(1);
    has(QStringLiteral("a row for each instrument, one under the other"), flute.top() > view.partHeader(0).bottom() && flute.height() >= 48 && view.partHeader(2).bottom() < 800);
    drag(view, QPointF(376, flute.center().y()), QPointF(376, flute.top() + 2));
    has(QStringLiteral("an instrument's curve is dragged: only its own changes"),
        view.activePart() == 1 && !now.parts[1].volume.isFlat() && now.parts[0].volume.isFlat() && now.volume.isFlat());
    TrackCurves shaped = now;
    shaped.applyShape(TrackCurves::Shape::Stop, 0.5, 0.75, 16, 0);
    has(QStringLiteral("a shape goes to the chosen row"), !shaped.parts[0].volume.isFlat() && shaped.volume.isFlat());
    TrackCurves again;
    has(QStringLiteral("the rows are written to a file and read again"), TrackCurves::fromJson(shaped.toJson(), &again) && again.toJson() == shaped.toJson() && again.parts.size() == 3);
    const auto twice = TrackParts::notesAt(parts[0].notes, 2, 2), half = TrackParts::notesAt(parts[0].notes, 0.5, 2);
    has(QStringLiteral("double speed: each bar's notes twice; half: the first half of a bar, over all of it"),
        twice.size() == 6 && std::abs(twice[1].begin - 1) < 1e-5 && std::abs(twice[4].begin - 2) < 1e-5 && half.size() == 2 && std::abs(half[0].end - 2) < 1e-5);
    has(QStringLiteral("M and S: who is heard"), TrackParts::isHeard(with.parts, 0) && !TrackParts::isHeard(with.parts, 2));
    with.parts[1].alone = true;
    has(QStringLiteral("   one alone: the others are not"), !TrackParts::isHeard(with.parts, 0) && TrackParts::isHeard(with.parts, 1));

    CurvePanel::setReadsParts(false);
    QStandardPaths::setTestModeEnabled(true);
    const QString track = dir + QStringLiteral("/b.ogg"), other = dir + QStringLiteral("/d.wav");
    auto open = [](CurvePanel& panel, const std::function<void()>& how) {
        QEventLoop wait;
        bool ok = false;
        QObject::connect(&panel, &CurvePanel::opened, &wait, [&](bool good) { ok = good; wait.quit(); });
        QTimer::singleShot(20000, &wait, &QEventLoop::quit);
        how();
        wait.exec();
        return ok;
    };
    QJsonObject drawn;
    {
        CurvePanel panel;
        has(QStringLiteral("the tab opens a track"), open(panel, [&] { panel.openTrack(track); }) && panel.curves().isFlat());
        {
            QEventLoop moment;
            QTimer::singleShot(600, &moment, &QEventLoop::quit);
            moment.exec();
        }   // (it is written a moment later)
        has(QStringLiteral("a track that was only looked at leaves nothing behind"), !QFileInfo::exists(CurvePanel::keptPath(track)));
        panel.setExample();
        drawn = panel.curves().toJson();
        has(QStringLiteral("a file that is no track is refused, and the open one stays"), !open(panel, [&] { panel.openTrack(dir); }) && panel.curves().toJson() == drawn);
    }
    CurvePanel panel;
    has(QStringLiteral("opened again: its curves are back"), open(panel, [&] { panel.openTrack(track); }) && panel.curves().toJson() == drawn);
    has(QStringLiteral("another track has none of them"), open(panel, [&] { panel.openTrack(other); }) && panel.curves().isFlat());
    QFile::remove(CurvePanel::keptPath(track));
    QStandardPaths::setTestModeEnabled(false);
}

// The notes, large, with the same mouse.
void checkNotes(const std::function<void(const QString&, bool)>& has)
{
    NoteRoll roll;
    roll.resize(844, 420);   // 800 pixels of 4 bars at 120: 50 a beat, 12.5 a step
    roll.setWindow({0, 1, 8, 120, 7.9, 4});
    roll.setNotes({{0, 0.5f, 60, 0.8f}, {1, 1.5f, 64, 0.8f}, {2.03f, 2.5f, 67, 0.5f}}, false);
    int edits = 0, touched = 0;
    QObject::connect(&roll, &NoteRoll::edited, [&] { ++edits; });
    QObject::connect(&roll, &NoteRoll::touched, [&](int key) { touched = key; });
    auto middle = [&](int i) { return roll.noteRect(i).center(); };
    const double line = roll.noteRect(0).center().y() - roll.noteRect(1).center().y();   // 4 half tones
    drag(roll, middle(1), middle(1) - QPointF(0, line / 2));
    has(QStringLiteral("a note is dragged up two half tones (%1), and heard").arg(roll.notes()[1].key), roll.notes()[1].key == 66 && roll.notes()[1].begin == 1 && edits == 1 && touched == 66);
    drag(roll, middle(2), middle(2) + QPointF(52, 0));
    has(QStringLiteral("sideways by whole steps, as far beside the beat as it was (%1 s)").arg(roll.notes()[2].begin), std::abs(roll.notes()[2].begin - 2.53f) < 1e-3 && roll.notes()[2].key == 67);
    drag(roll, {roll.noteRect(0).right() - 2, middle(0).y()}, {roll.noteRect(0).right() + 49, middle(0).y()});
    has(QStringLiteral("its right end makes it longer (%1 s)").arg(roll.notes()[0].end), std::abs(roll.notes()[0].end - 1.0f) < 1e-3 && roll.notes()[0].begin == 0);
    const int before = edits;
    drag(roll, {60, 5}, {420, 415});
    has(QStringLiteral("a box beside the notes chooses them, and changes nothing"), roll.chosen().size() == 3 && edits == before);
    roll.shift(12);
    has(QStringLiteral("an octave up, all chosen"), roll.notes()[0].key == 72 && roll.notes()[1].key == 78 && roll.notes()[2].key == 79);
    drag(roll, middle(0), middle(0) - QPointF(300, 0));
    has(QStringLiteral("they stop at the start together"), roll.notes()[0].begin == 0 && std::abs(roll.notes()[1].begin - 1) < 1e-3);
    mouse(roll, QEvent::MouseButtonDblClick, {44 + 610, 100});
    has(QStringLiteral("a double click makes a note (%1 s)").arg(roll.notes().back().begin), roll.notes().size() == 4 && std::abs(roll.notes().back().begin - 6) < 0.13);
    mouse(roll, QEvent::MouseButtonDblClick, middle(3));
    has(QStringLiteral("and a double click on it takes it away"), roll.notes().size() == 3);
    const int still = edits;
    mouse(roll, QEvent::MouseButtonPress, middle(1));
    mouse(roll, QEvent::MouseButtonRelease, middle(1));
    has(QStringLiteral("a click only chooses"), edits == still && roll.chosen() == QList<int>{1});
    QKeyEvent gone(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
    QApplication::sendEvent(&roll, &gone);
    has(QStringLiteral("Delete"), roll.notes().size() == 2 && edits == still + 1);

    TrackCurves c;
    c.parts.resize(2);
    c.parts[0].notes = std::make_shared<std::vector<PartNote>>(roll.notes());
    TrackCurves back;
    has(QStringLiteral("changed notes are written and read again; the others stay as heard"),
        TrackCurves::fromJson(QJsonDocument::fromJson(QJsonDocument(c.toJson()).toJson()).object(), &back) && back.parts[0].notes && back.parts[0].notes->size() == 2 &&
            back.parts[0].notes->front().key == 72 && !back.parts[1].notes && back.toJson() == c.toJson());
    PartCurves one = c.parts[0], other = one;
    auto changed = std::make_shared<std::vector<PartNote>>(*one.notes);
    changed->front().key = 61;
    other.notes = changed;
    has(QStringLiteral("other notes are another sound"), TrackParts::fileOf(0, one, {}) != TrackParts::fileOf(0, other, {}));
}

int runTest()
{
    int failures = 0;
    auto has = [&failures](const QString& what, bool ok) {
        failures += ok ? 0 : 1;
        say((ok ? QStringLiteral("ok   ") : QStringLiteral("FAIL ")) + what);
    };
    using Shape = TrackCurves::Shape;

    // ---- the curves ----
    TrackCurves c;
    has(QStringLiteral("new curves change nothing"), c.isFlat() && c.volume.valueAt(0.3) == 0 && c.speed.valueAt(0.7) == 1);
    c.volume.addPoint(0.5, 6);
    has(QStringLiteral("a point is on the curve, and half way to it is half of it"), c.volume.valueAt(0.5) == 6 && std::abs(c.volume.valueAt(0.25) - 3) < 1e-9);
    c.volume.addPoint(0.75, -99);
    has(QStringLiteral("a value stays in its range"), c.volume.valueAt(0.75) == TrackCurves::kSilent);
    c.volume.movePoint(1, 0.9, 3);
    has(QStringLiteral("a point stays between its neighbours"), c.volume.points()[1].at < 0.75 && c.volume.points()[1].value == 3);
    c.volume.movePoint(0, 0.4, 2);
    c.volume.removePoint(0);
    has(QStringLiteral("the ends stay at the ends"), c.volume.points().first().at == 0 && c.volume.points().size() == 4);
    c.tie();
    has(QStringLiteral("music that repeats: both ends are the same"), c.volume.points().last().value == 2);
    TrackCurves back;
    has(QStringLiteral("written to a file and read again: the same"),
        TrackCurves::fromJson(QJsonDocument::fromJson(QJsonDocument(c.toJson()).toJson()).object(), &back) && back.toJson() == c.toJson());
    has(QStringLiteral("another program's file is refused"), !TrackCurves::fromJson({{QStringLiteral("volume"), 1}}, &back));
    for (Shape shape : {Shape::Swell, Shape::Grow, Shape::Fade, Shape::Stop, Shape::SlowDown, Shape::SpeedUp}) {
        TrackCurves s;
        s.applyShape(shape, 0.25, 0.5, 40);
        bool outside = true;
        for (double at : {0.0, 0.1, 0.2499, 0.5001, 0.7, 1.0})
            outside = outside && std::abs(s.volume.valueAt(at)) < 0.01 && std::abs(s.speed.valueAt(at) - 1) < 0.001;
        has(QStringLiteral("shape %1 changes its part and nothing outside it").arg(int(shape)), outside && !s.isFlat());
    }
    TrackCurves whole = c;
    whole.applyShape(Shape::Reset, 0, 1, 40);
    has(QStringLiteral("Reset of the whole track leaves nothing"), whole.isFlat());

    // ---- the timing ----
    TrackCurves slow;
    slow.speed.setPoints({{0, 0.5}, {1, 0.5}});
    const TimeMap half(slow.speed, 10);
    has(QStringLiteral("half the speed: twice as long (%1 s)").arg(half.resultSeconds()), std::abs(half.resultSeconds() - 20) < 1e-6);
    TrackCurves mixed;
    mixed.applyShape(Shape::SlowDown, 0.2, 0.6, 10);
    mixed.applyShape(Shape::SpeedUp, 0.7, 0.9, 10);
    const TimeMap map(mixed.speed, 10);
    double off = 0;
    for (double t = 0; t <= 10; t += 0.013)
        off = std::max(off, std::abs(map.toSource(map.toResult(t)) - t));
    has(QStringLiteral("there and back again is the same moment (off by %1 s)").arg(off, 0, 'g', 2), off < 1e-6);

    // ---- the sound ----
    auto tone = silence(8);
    addTone(*tone, 0, 8, 440, 0.2);
    has(QStringLiteral("flat curves give the track itself"), TrackSound::render(tone, TrackCurves()).sound == tone);
    TrackCurves loud;
    loud.volume.setPoints({{0, 0}, {0.4, 0}, {0.5, 6}, {0.7, 6}, {0.75, -36}, {0.95, -36}, {1, 0}});
    const auto l = TrackSound::render(tone, loud).sound;
    has(QStringLiteral("+6 dB is twice as loud (%1), silent is silent").arg(loudness(*l, 4.4, 5.2) / loudness(*tone, 4.4, 5.2), 0, 'f', 3),
        std::abs(loudness(*l, 4.4, 5.2) / loudness(*tone, 4.4, 5.2) - 1.995) < 0.03 && loudness(*l, 6.2, 7.4) < 1e-6);
    TrackCurves top;
    top.volume.setPoints({{0, 9}, {1, 9}});
    auto big = silence(2);
    addTone(*big, 0, 2, 440, 0.9);
    float peak = 0;
    const auto rounded = TrackSound::render(big, top).sound;
    for (float x : rounded->samples)
        peak = std::max(peak, std::abs(x));
    has(QStringLiteral("too loud is rounded off below the top (%1)").arg(peak), peak < 0.971f && peak > 0.9f);

    for (double times : {0.7, 1.3}) {
        TrackCurves s;
        s.speed.setPoints({{0, times}, {1, times}});
        const auto r = TrackSound::render(tone, s).sound;
        has(QStringLiteral("%1 x the speed: %2 s, still %3 Hz").arg(times).arg(r->seconds(), 0, 'f', 2).arg(pitch(*r, 1, 4), 0, 'f', 1),
            std::abs(r->seconds() - 8 / times) < 0.001 && std::abs(pitch(*r, 1, 4) - 440) < 1.5);
        has(QStringLiteral("   and as loud as before (%1)").arg(loudness(*r, 1, 4) / loudness(*tone, 1, 4), 0, 'f', 2),
            std::abs(loudness(*r, 1, 4) / loudness(*tone, 1, 4) - 1) < 0.12);
        // round and round: no jump from the end to the start (a 440 Hz tone at 0.2 moves 0.0115 a sample at most)
        const size_t n = r->frames();
        has(QStringLiteral("   its end runs into its start (step %1)").arg(std::abs(r->samples[(n - 1) * 2] - r->samples[0]), 0, 'f', 4),
            std::abs(r->samples[(n - 1) * 2] - r->samples[0]) < 0.0125);
    }
    // hits: each must come out at the moment the map says
    auto hits = silence(8);
    for (int i = 0; i < 16; ++i)
        addTone(*hits, i * 0.5 + 0.1, 0.03, 900, 0.7);
    for (bool loop : {true, false}) {
        TrackCurves s = mixed;
        s.loop = loop;
        const TrackSound::Rendered r = TrackSound::render(hits, s);
        double worst = 0, where = 0;
        for (int i = 0; i < 16; ++i) {
            const double want = r.map.toResult(i * 0.5 + 0.115);
            double sum = 0, at = 0;
            for (size_t k = size_t(std::max(0.0, want - 0.15) * kRate); k < std::min(r.sound->frames(), size_t((want + 0.15) * kRate)); ++k) {
                const double p = std::pow(double(r.sound->samples[k * 2]), 2);
                sum += p;
                at += p * double(k) / kRate;
            }
            const double wrong = sum > 0 ? at / sum - want : 1;
            if (std::abs(wrong) > std::abs(worst)) {
                worst = wrong;
                where = i * 0.5;
            }
        }
        has(QStringLiteral("every hit is at its new moment%1 (worst %2 ms, at %3 s)").arg(loop ? QString() : QStringLiteral(", not repeating"))
                .arg(worst * 1000, 0, 'f', 1).arg(where), std::abs(worst) < 0.012);
    }
    std::atomic<bool> stop{true};
    has(QStringLiteral("a cancelled run gives nothing"), !TrackSound::render(tone, mixed, &stop).sound);

    // ---- listening ----
    auto song = silence(16);
    const int notes[] = {60, 62, 64, 65, 67, 69, 71, 72, 71, 69, 67, 65, 64, 62, 60, 67};
    for (int i = 0; i < 32; ++i) {   // 120 beats a minute: a tune over a bass and a drum
        addTone(*song, i * 0.5, 0.48, 440 * std::pow(2, (notes[i / 2] - 69) / 12.0), 0.12, true);
        addTone(*song, i * 0.5, 0.45, i % 8 < 4 ? 65.4 : 98.0, 0.15, true);
        for (int k = 0; k < 1500; ++k)
            for (int side = 0; side < 2; ++side)
                song->samples[(size_t(i * 0.5 * kRate) + size_t(k)) * 2 + size_t(side)] += float(((k * 7919) % 2003) / 2003.0 - 0.5) * 0.5f * float(std::exp(-k / 300.0));
    }
    QElapsedTimer clock;
    clock.start();
    const TrackSound::Heard heard = TrackSound::listen(*song);
    int right = 0;
    for (size_t t = 0; t < heard.tune.size(); ++t)
        right += std::abs(heard.tune[t] - notes[std::min<size_t>(15, t / 20)]) <= 0.5 ? 1 : 0;
    has(QStringLiteral("the melody is heard: %1 % of it right (%2 ms)").arg(100 * right / int(heard.tune.size())).arg(clock.elapsed()), right > int(heard.tune.size()) * 8 / 10);
    has(QStringLiteral("the tempo is heard: %1 (120)").arg(heard.bpm), std::abs(heard.bpm - 120) < 0.5);

    // ---- files ----
    const QString ffmpeg = SongTools::findFfmpeg();
    QTemporaryDir dir;
    QString why;
    for (auto [name, format] : {std::pair{"a.ogg", TrackSound::Format::Game}, std::pair{"b.ogg", TrackSound::Format::Ogg}, std::pair{"c.mp3", TrackSound::Format::Mp3},
                                std::pair{"d.wav", TrackSound::Format::Wav}}) {
        const QString path = dir.filePath(QString::fromLatin1(name));
        const bool ok = TrackSound::write(ffmpeg, *song, path, format, &why);
        const TrackSound::SoundPtr read = ok ? TrackSound::read(ffmpeg, path, &why) : nullptr;
        has(QStringLiteral("%1 is written and read again: %2 s %3").arg(QString::fromLatin1(name)).arg(read ? read->seconds() : 0.0, 0, 'f', 3).arg(read ? QString() : why),
            read && std::abs(read->seconds() - 16) < (format == TrackSound::Format::Mp3 ? 0.1 : 0.002));
    }
    has(QStringLiteral("a missing file says why"), !TrackSound::read(ffmpeg, dir.filePath(QStringLiteral("none.ogg")), &why) && !why.isEmpty());
    checkPlayer(has);
    checkNotes(has);
    checkWindow(dir.path(), has);
    say(failures == 0 ? QStringLiteral("ALL CHECKS PASSED") : QStringLiteral("SOME CHECKS FAILED"));
    return failures == 0 ? 0 : 1;
}

int runPartsTest(const QStringList& args)
{
    int failures = 0;
    auto has = [&failures](const QString& what, bool ok) {
        failures += ok ? 0 : 1;
        say((ok ? QStringLiteral("ok   ") : QStringLiteral("FAIL ")) + what);
    };
    QString why;
    const QString ffmpeg = SongTools::findFfmpeg();
    const TrackSound::SoundPtr track = TrackSound::read(ffmpeg, optionValue(args, QStringLiteral("--curve-parts-test")), &why);
    QTemporaryDir dir;
    const std::atomic<bool> go{false};
    QElapsedTimer clock;
    clock.start();
    const TrackParts::Parts parts = track ? TrackParts::read(ffmpeg, *track, dir.path(), go, &why) : TrackParts::Parts();
    QStringList names;
    int drums = -1;
    for (const auto& p : parts) {
        drums = p.drums ? int(names.size()) : drums;
        names << QStringLiteral("%1 (%2)").arg(p.sound).arg(p.notes.size());
    }
    has(QStringLiteral("the instruments are heard in %1 s: %2 %3").arg(clock.restart() / 1000.0).arg(names.join(QStringLiteral(", ")), why), parts.size() >= 2);
    if (parts.empty())
        return 1;
    QList<PartCurves> rows = TrackParts::firstCurves(parts);
    const TrackParts::Playing how{TrackSound::listen(*track).bpm, 4, true};
    TrackParts::Sounds sounds;
    has(QStringLiteral("the rows are played: %1").arg(why), TrackParts::play(ffmpeg, dir.path(), rows, how, go, &sounds, &why) && sounds.size() == int(parts.size()));
    say(QStringLiteral("     in %1 s").arg(clock.restart() / 1000.0));
    const auto plain = TrackParts::mix(track, rows, how, sounds);
    has(QStringLiteral("together they are as long as the track, and about as loud (%1 of it)").arg(plain ? loudness(*plain, 0, 1000) / loudness(*track, 0, 1000) : 0, 0, 'f', 2),
        plain && plain->frames() == track->frames() && loudness(*plain, 0, 1000) > 0.4 * loudness(*track, 0, 1000) && loudness(*plain, 0, 1000) < 2 * loudness(*track, 0, 1000));
    if (!plain)
        return 1;
    const int row = drums >= 0 ? drums : 0;
    rows[row].volume.setPoints({{0, -36}, {0.499, -36}, {0.501, 6}, {1, 6}});
    for (int i = 0; i < rows.size(); ++i)
        rows[i].alone = i == row;
    const double s = track->seconds();
    const auto late = TrackParts::mix(track, rows, how, sounds);
    has(QStringLiteral("one row alone, in the second half only"), loudness(*late, 0, s * 0.49) < 1e-6 && loudness(*late, s * 0.52, s) > 0.02);
    rows[row].speed = 2;
    has(QStringLiteral("double speed asks for a new sound"), !TrackParts::mix(track, rows, how, sounds) && TrackParts::play(ffmpeg, dir.path(), rows, how, go, &sounds, &why) &&
                                                                TrackParts::mix(track, rows, how, sounds));
    // one long note, chosen here: is it that one that is heard?
    QList<PartCurves> tune = TrackParts::firstCurves(parts);
    tune[0].sound = QStringLiteral("clarinet");
    tune[0].alone = true;
    tune[0].notes = std::make_shared<std::vector<PartNote>>(std::vector<PartNote>{{1, 4, 72, 0.8f}});
    const bool played = TrackParts::play(ffmpeg, dir.path(), tune, how, go, &sounds, &why);
    const auto note = played ? TrackParts::mix(track, tune, how, sounds) : nullptr;
    const TrackSound::Heard heard = note ? TrackSound::listen(*note) : TrackSound::Heard();
    has(QStringLiteral("a changed row plays the changed notes: %1 heard (72) %2").arg(note ? heard.tune[40] : 0).arg(why),
        note && std::abs(heard.tune[40] - 72) <= 0.5 && loudness(*note, 0, 0.9) < 0.01 * loudness(*note, 1.5, 3));

    {   // the tab itself: a note to another instrument, Undo, and all of it again after opening the track once more
        QStandardPaths::setTestModeEnabled(true);
        const QString path = optionValue(args, QStringLiteral("--curve-parts-test"));
        QFile::remove(CurvePanel::keptPath(path));
        auto open = [&path](CurvePanel& panel) {
            QEventLoop wait;
            bool ok = false;
            QObject::connect(&panel, &CurvePanel::partsReady, &wait, [&](bool good) { ok = good; wait.quit(); });
            QTimer::singleShot(40000, &wait, &QEventLoop::quit);
            panel.openTrack(path);
            wait.exec();
            return ok;
        };
        size_t first = 0, second = 0;
        {
            CurvePanel panel;
            has(QStringLiteral("the tab has the rows"), open(panel));
            first = parts[0].notes.size();
            second = parts[1].notes.size();
            panel.noteEditor()->open(0);
            emit panel.noteEditor()->moved(0, {0, 1, 2}, 1);
            const auto& now = panel.curves().parts;
            has(QStringLiteral("three notes to another instrument"), now[0].notes && now[1].notes && now[0].notes->size() == first - 3 && now[1].notes->size() == second + 3 &&
                                                                         panel.noteEditor()->roll()->notes().size() == first - 3);
            emit panel.noteEditor()->asHeard(0);
            has(QStringLiteral("As it was: this instrument's notes only"), !panel.curves().parts[0].notes && panel.curves().parts[1].notes);
        }
        CurvePanel panel;
        has(QStringLiteral("opened again: the changed notes are back"), open(panel) && !panel.curves().parts[0].notes && panel.curves().parts[1].notes &&
                                                                            panel.curves().parts[1].notes->size() == second + 3 && panel.curves().playParts);
        QFile::remove(CurvePanel::keptPath(path));
        QStandardPaths::setTestModeEnabled(false);
    }

    for (PartCurves& p : rows)
        p.alone = p.sound == TrackParts::kRecording;
    rows.last().volume = Curve(0, kSilentDb, 9);
    const auto same = TrackParts::mix(track, rows, how, sounds);
    double off = 0;
    for (size_t i = 0; i < same->samples.size(); ++i)
        off = std::max(off, double(std::abs(same->samples[i] - TrackSound::rounded(track->samples[i]))));
    has(QStringLiteral("the recording's row alone is the recording"), off < 1e-6);
    say(failures == 0 ? QStringLiteral("ALL CHECKS PASSED") : QStringLiteral("SOME CHECKS FAILED"));
    return failures == 0 ? 0 : 1;
}

int runRender(const QStringList& args)
{
    const QString track = optionValue(args, QStringLiteral("--curve-render")), out = optionValue(args, QStringLiteral("--out"));
    QFile f(optionValue(args, QStringLiteral("--curves"), CurvePanel::keptPath(track)));
    TrackCurves curves;
    QString why;
    if (out.isEmpty() || !f.open(QIODevice::ReadOnly) || !TrackCurves::fromJson(QJsonDocument::fromJson(f.readAll()).object(), &curves)) {
        say(QStringLiteral("FAIL no --out=, or no curves for this track: %1").arg(f.fileName()));
        return 1;
    }
    QElapsedTimer clock;
    clock.start();
    const TrackSound::SoundPtr sound = TrackSound::read(SongTools::findFfmpeg(), track, &why);
    if (!sound) {
        say(QStringLiteral("FAIL ") + why);
        return 1;
    }
    const qint64 read = clock.restart();
    const TrackSound::Rendered made = TrackSound::render(sound, curves);
    const qint64 rendered = clock.elapsed();
    const QString ending = QFileInfo(out).suffix().toLower();
    const auto format = ending == QStringLiteral("mp3") ? TrackSound::Format::Mp3 : ending == QStringLiteral("wav") ? TrackSound::Format::Wav : TrackSound::Format::Game;
    if (!TrackSound::write(SongTools::findFfmpeg(), *made.sound, out, format, &why)) {
        say(QStringLiteral("FAIL ") + why);
        return 1;
    }
    say(QStringLiteral("written %1: %2 s -> %3 s (read %4 ms, curves %5 ms)").arg(out).arg(sound->seconds(), 0, 'f', 2).arg(made.sound->seconds(), 0, 'f', 2).arg(read).arg(rendered));
    return 0;
}

int runMelody(const QStringList& args)
{
    QString why;
    const TrackSound::SoundPtr sound = TrackSound::read(SongTools::findFfmpeg(), optionValue(args, QStringLiteral("--curve-melody")), &why);
    if (!sound) {
        say(QStringLiteral("FAIL ") + why);
        return 1;
    }
    const TrackSound::Heard heard = TrackSound::listen(*sound);
    say(QStringLiteral("bpm %1").arg(heard.bpm));
    for (size_t t = 0; t < heard.tune.size(); ++t)
        say(QStringLiteral("%1 %2").arg(double(t) / TrackSound::Heard::kPerSecond, 0, 'f', 2).arg(heard.tune[t], 0, 'f', 1));
    return 0;
}

int runScreenshot(const QStringList& args)
{
    QSettings s(QStringLiteral("MyWork"), QStringLiteral("ComfyLive"));
    Language::apply(optionValue(args, QStringLiteral("--lang"), s.value(QStringLiteral("language"), Language::systemDefault()).toString()));
    MainWindow w;
    CurvePanel* panel = w.showCurvesForCheck();
    const QStringList size = optionValue(args, QStringLiteral("--size"), QStringLiteral("1400x900")).split(QLatin1Char('x'));
    w.resize(size.value(0).toInt(), size.value(1).toInt());
    w.show();
    const QString out = optionValue(args, QStringLiteral("--curve-screenshot")), track = optionValue(args, QStringLiteral("--track"));
    const QString switchTo = optionValue(args, QStringLiteral("--switch-lang"));
    auto grab = [&w, out](int code) {
        const bool ok = w.grab().save(out);
        say(QStringLiteral("window saved to %1: %2").arg(out, ok ? "yes" : "NO"));
        qApp->exit(ok ? code : 1);
    };
    QObject::connect(panel, &CurvePanel::logLine, &w, [](const QString& t) { say(t); });
    bool take = args.contains(QStringLiteral("--new-take"));
    const bool instruments = args.contains(QStringLiteral("--instruments"));
    const bool notes = args.contains(QStringLiteral("--notes"));
    CurvePanel::setReadsParts(instruments);
    QJsonObject drawn;
    QObject::connect(&w, &MainWindow::ready, &w, [panel] { panel->pressTake(); });
    QObject::connect(&w, &MainWindow::runDone, &w, [grab](bool ok, const QString& why) {
        say(QStringLiteral("the run: ") + (ok ? QStringLiteral("done") : why));
        if (!ok)
            grab(1);
    });
    QObject::connect(panel, &CurvePanel::opened, &w, [&w, panel, grab, switchTo, instruments, &take, &drawn](bool ok) {
        if (ok && drawn.isEmpty()) {
            panel->setExample();
            drawn = panel->curves().toJson();
        } else {
            ok = ok && panel->curves().toJson() == drawn;
            say(QStringLiteral("the new take has the same curves: %1").arg(ok ? "yes" : "NO"));
        }
        if (ok && std::exchange(take, false)) {   // connect; then New take; then this again, with the new song
            QTimer::singleShot(500, &w, [&w] { w.startUp(false); });
            return;
        }
        if (!switchTo.isEmpty())
            QTimer::singleShot(200, &w, [&w, switchTo] { w.setLanguage(switchTo); });
        if (!instruments)
            QTimer::singleShot(1500, &w, [grab, ok] { grab(ok ? 0 : 1); });
    });
    if (instruments)
        QObject::connect(panel, &CurvePanel::partsReady, &w, [&w, panel, grab, notes](bool ok) {
            panel->setExampleParts();
            if (notes)
                panel->showExampleNotes();
            QTimer::singleShot(ok ? 12000 : 500, &w, [grab, ok] { grab(ok ? 0 : 1); });
        });
    if (track.isEmpty())
        QTimer::singleShot(300, &w, [grab] { grab(0); });
    else
        panel->openTrack(track);
    QTimer::singleShot(120000, &w, [] { say(QStringLiteral("timed out")); qApp->exit(2); });
    return qApp->exec();
}

}  // namespace

namespace CurveChecks {

bool wanted(const QStringList& args)
{
    return args.contains(QStringLiteral("--curve-test")) || !optionValue(args, QStringLiteral("--curve-speed")).isEmpty() || !optionValue(args, QStringLiteral("--curve-render")).isEmpty() ||
           !optionValue(args, QStringLiteral("--curve-melody")).isEmpty() || !optionValue(args, QStringLiteral("--curve-parts-test")).isEmpty() || !optionValue(args, QStringLiteral("--curve-screenshot")).isEmpty();
}

int run(const QStringList& args)
{
    if (args.contains(QStringLiteral("--curve-test")))
        return runTest();
    if (!optionValue(args, QStringLiteral("--curve-parts-test")).isEmpty())
        return runPartsTest(args);
    if (const QString track = optionValue(args, QStringLiteral("--curve-speed")); !track.isEmpty())
        return CurveSpeed::run(track);
    if (!optionValue(args, QStringLiteral("--curve-melody")).isEmpty())
        return runMelody(args);
    return optionValue(args, QStringLiteral("--curve-render")).isEmpty() ? runScreenshot(args) : runRender(args);
}

}  // namespace CurveChecks
