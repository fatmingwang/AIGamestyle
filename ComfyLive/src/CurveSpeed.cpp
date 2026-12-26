#include "CurveSpeed.h"

#include "CurvePanel.h"
#include "CurveView.h"
#include "NoteEditor.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QMouseEvent>
#include <QRandomGenerator>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <cstdio>
#include <functional>

namespace CurveSpeed {

int run(const QString& track)
{
    int failures = 0;
    auto tell = [&failures](const char* what, double ms, double worst, double most) {
        failures += ms <= most ? 0 : 1;
        std::fprintf(stdout, "%s %-52s %8.1f ms   (worst %.1f, wanted: at most %.0f)\n", ms <= most ? "ok  " : "SLOW", what, ms, worst, most);
        std::fflush(stdout);
    };
    QStandardPaths::setTestModeEnabled(true);
    CurvePanel panel;
    panel.setKeeping(false);
    panel.resize(1900, 1000);
    panel.show();
    auto wait = [&panel](auto signal, int most, const std::function<void()>& start) {
        QEventLoop loop;
        QObject::connect(&panel, signal, &loop, &QEventLoop::quit);
        QTimer::singleShot(most, &loop, &QEventLoop::quit);
        QElapsedTimer clock;
        clock.start();
        start();
        loop.exec();
        return clock.nsecsElapsed() / 1e6;
    };
    wait(&CurvePanel::partsReady, 60000, [&] { panel.openTrack(track); });
    auto* view = panel.findChild<CurveView*>();
    NoteEditor* editor = panel.noteEditor();
    NoteRoll* roll = editor->roll();
    if (panel.curves().parts.size() < 3)
        return std::fprintf(stdout, "FAIL no instruments heard\n"), 1;

    // one step and the picture it asks for, as the window does it; the middle of all steps counts
    auto paint = [&panel] {
        QEvent now(QEvent::UpdateRequest);
        QCoreApplication::sendEvent(&panel, &now);
    };
    auto each = [&](const char* what, double most, int count, const std::function<void(int)>& step) {
        paint();
        std::vector<double> took;
        for (int i = 0; i < count; ++i) {
            QElapsedTimer clock;
            clock.start();
            step(i);
            paint();
            took.push_back(clock.nsecsElapsed() / 1e6);
        }
        std::sort(took.begin(), took.end());
        tell(what, took[took.size() / 2], took.back(), most);
    };
    auto mouse = [](QWidget* w, QEvent::Type type, QPointF p) {
        QMouseEvent e(type, p, w->mapToGlobal(p), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                      type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(w, &e);
    };
    const double seconds = view->window().seconds;
    const QRect rows = view->rowsArea(), row = view->partHeader(0);

    wait(&CurvePanel::heard, 30000, [&] { panel.setExampleParts(); });
    each("the marker moves while it plays (rows)", 5, 40, [&](int i) { view->setPlayhead(seconds * (0.2 + i * 0.001), true); });
    QPointF p(rows.center().x(), row.center().y());
    mouse(view, QEvent::MouseButtonPress, p);
    each("an instrument's curve is dragged", 12, 40, [&](int i) { mouse(view, QEvent::MouseMove, p + QPointF(i, i % 20)); });
    each("the curve is let go", 25, 1, [&](int) { mouse(view, QEvent::MouseButtonRelease, p + QPointF(40, 9)); });
    p.setY(rows.top() + 40);
    mouse(view, QEvent::MouseButtonPress, p);
    each("a bar of the melody is dragged", 16, 40, [&](int i) { mouse(view, QEvent::MouseMove, p + QPointF(0, 8 + i)); });
    mouse(view, QEvent::MouseButtonRelease, p + QPointF(0, 48));
    each("zoom", 25, 20, [&](int i) { view->zoom(i < 10 ? 1.2 : 1 / 1.2); });

    each("the notes are opened", 60, 1, [&](int) { editor->open(0); });
    view->zoomTo(0.1, 0.4);
    each("the marker moves while it plays (notes)", 5, 40, [&](int i) { view->setPlayhead(seconds * (0.2 + i * 0.001), true); });
    int note = 0;
    while (note + 1 < int(roll->notes().size()) && roll->noteRect(note).left() < 200)
        ++note;
    QKeyEvent all(QEvent::KeyPress, Qt::Key_A, Qt::ControlModifier);
    QCoreApplication::sendEvent(roll, &all);
    p = roll->noteRect(note).center() - QPointF(3, 0);
    mouse(roll, QEvent::MouseButtonPress, p);
    each("all notes are dragged", 12, 40, [&](int i) { mouse(roll, QEvent::MouseMove, p + QPointF(i, i)); });
    each("the notes are let go", 25, 1, [&](int) { mouse(roll, QEvent::MouseButtonRelease, p + QPointF(39, 39)); });
    wait(&CurvePanel::heard, 60000, [] {});

    for (int i = 0; i < 3; ++i) {   // (never the same tune, also not as in the last run: its sound would still be there)
        auto notes = roll->notes();
        notes[0].key += i % 2 ? -1 : 1;
        notes[0].loud = 0.4f + float(QRandomGenerator::global()->bounded(0.4));
        const double took = wait(&CurvePanel::heard, 60000, [&] { emit editor->edited(0, notes); });
        tell(i ? "a changed note is heard, again" : "a changed note is heard, the first time", took, took, i ? 700 : 2500);
    }
    const double took = wait(&CurvePanel::heard, 60000, [&] {
        const QPointF q(rows.center().x() + 100, row.center().y());
        mouse(view, QEvent::MouseButtonPress, q);
        mouse(view, QEvent::MouseButtonRelease, q);
    });
    tell("a changed curve is heard", took, took, 700);
    std::fprintf(stdout, failures ? "%d TOO SLOW\n" : "ALL FAST ENOUGH\n", failures);
    return failures ? 1 : 0;
}

}  // namespace CurveSpeed
