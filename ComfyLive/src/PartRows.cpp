#include "PartRows.h"

#include "CurveView.h"
#include "TrackParts.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>

PartRows::PartRows(CurveView* view)
    : QObject(view), view_(view)
{
    connect(view, &CurveView::rowsMoved, this, &PartRows::place);
}

QString PartRows::soundName(const QString& id)
{
    static const QHash<QString, const char*> names{
        {QStringLiteral("violin"), QT_TR_NOOP("Violins")}, {QStringLiteral("viola"), QT_TR_NOOP("Violas")}, {QStringLiteral("cello"), QT_TR_NOOP("Cellos")},
        {QStringLiteral("bass"), QT_TR_NOOP("Double basses")}, {QStringLiteral("plucked"), QT_TR_NOOP("Plucked strings")}, {QStringLiteral("flute"), QT_TR_NOOP("Flute")},
        {QStringLiteral("oboe"), QT_TR_NOOP("Oboe")}, {QStringLiteral("clarinet"), QT_TR_NOOP("Clarinet")}, {QStringLiteral("bassoon"), QT_TR_NOOP("Bassoon")},
        {QStringLiteral("horn"), QT_TR_NOOP("French horn")}, {QStringLiteral("trumpet"), QT_TR_NOOP("Trumpet")}, {QStringLiteral("trombone"), QT_TR_NOOP("Trombone")},
        {QStringLiteral("tuba"), QT_TR_NOOP("Tuba")}, {QStringLiteral("piano"), QT_TR_NOOP("Piano")}, {QStringLiteral("organ"), QT_TR_NOOP("Organ")},
        {QStringLiteral("harp"), QT_TR_NOOP("Harp")}, {QStringLiteral("marimba"), QT_TR_NOOP("Marimba")}, {QStringLiteral("glockenspiel"), QT_TR_NOOP("Glockenspiel")},
        {QStringLiteral("timpani"), QT_TR_NOOP("Timpani")}, {QStringLiteral("drums"), QT_TR_NOOP("Drums")}, {TrackParts::kRecording, QT_TR_NOOP("AI recording")}};
    const char* name = names.value(id);
    return name ? tr(name) : id;
}

void PartRows::setParts(const QList<PartCurves>& parts)
{
    auto fixed = [](const PartCurves& p) { return p.sound == QStringLiteral("drums") || p.sound == TrackParts::kRecording; };
    const bool alike = std::equal(parts.begin(), parts.end(), parts_.begin(), parts_.end(), [&](const PartCurves& a, const PartCurves& b) { return fixed(a) == fixed(b); });
    parts_ = parts;
    if (alike && rows_.size() == parts.size()) {   // the same rows: their lists stay
        showValues();
        return;
    }
    while (rows_.size() > parts.size())
        rows_.takeLast().host->deleteLater();
    while (rows_.size() < parts.size()) {
        const int i = int(rows_.size());
        Row row;
        row.host = new QWidget(view_);
        row.host->setObjectName(QStringLiteral("partRow"));
        row.sound = new QComboBox(row.host);
        row.speed = new QComboBox(row.host);
        row.mute = new QPushButton(QStringLiteral("M"), row.host);
        row.alone = new QPushButton(QStringLiteral("S"), row.host);
        row.notes = new QPushButton(QStringLiteral("\u266A"), row.host);
        row.notes->setFixedSize(26, 21);
        row.notes->setFocusPolicy(Qt::TabFocus);
        row.notes->setStyleSheet(QStringLiteral("QPushButton{border:1px solid #6a7080;border-radius:3px;color:#ffe078;background:#383c48} QPushButton:hover{background:#505667}"));
        connect(row.notes, &QPushButton::clicked, this, [this, i] { emit notesWanted(i); });
        for (QPushButton* b : {row.mute, row.alone}) {
            b->setCheckable(true);
            b->setFixedSize(26, 21);
            b->setFocusPolicy(Qt::TabFocus);
            connect(b, &QPushButton::clicked, this, [this, i] { tell(i); });
        }
        row.mute->setStyleSheet(QStringLiteral("QPushButton{border:1px solid #6a7080;border-radius:3px;color:#dde;background:#383c48} QPushButton:checked{background:#d9534f;color:white}"));
        row.alone->setStyleSheet(QStringLiteral("QPushButton{border:1px solid #6a7080;border-radius:3px;color:#dde;background:#383c48} QPushButton:checked{background:#e8b339;color:black}"));
        for (QComboBox* c : {row.sound, row.speed}) {
            c->setFixedHeight(21);
            c->setFocusPolicy(Qt::TabFocus);   // the wheel scrolls the picture, it does not change a sound by mistake
            connect(c, &QComboBox::activated, this, [this, i] { tell(i); });
        }
        auto* v = new QVBoxLayout(row.host);
        v->setContentsMargins(6, 1, 0, 1);
        v->setSpacing(2);
        auto* top = new QHBoxLayout;
        top->setSpacing(4);
        top->addWidget(row.sound, 1);
        top->addWidget(row.notes);
        v->addLayout(top);
        auto* h = new QHBoxLayout;
        h->setSpacing(4);
        h->addWidget(row.mute);
        h->addWidget(row.alone);
        h->addWidget(row.speed);
        h->addStretch(1);
        v->addLayout(h);
        v->addStretch(1);
        rows_ << row;
        row.host->show();
    }
    retranslate();
    place();
}

void PartRows::retranslate()
{
    for (int i = 0; i < rows_.size(); ++i) {
        Row& row = rows_[i];
        const PartCurves& part = parts_[i];
        const bool fixed = part.sound == QStringLiteral("drums") || part.sound == TrackParts::kRecording;
        row.sound->clear();
        for (const QString& id : fixed ? QStringList{part.sound} : TrackParts::sounds())
            row.sound->addItem(soundName(id), id);
        row.sound->setToolTip(part.sound == TrackParts::kRecording ? tr("The track itself. Turn M off to hear it together with the instruments, for example with louder drums")
                                                                    : tr("What plays this row. The computer often gets the instrument wrong: choose the right one"));
        row.speed->clear();
        for (auto [text, speed] : {std::pair{tr("Half"), 0.5}, std::pair{tr("Normal"), 1.0}, std::pair{tr("Double"), 2.0}})
            row.speed->addItem(text, speed);
        row.speed->setVisible(part.sound != TrackParts::kRecording);
        row.speed->setToolTip(tr("On the beat, inside each bar, so the row stays with the others"));
        row.notes->setVisible(part.sound != TrackParts::kRecording);
        row.notes->setToolTip(tr("Its notes, large: drag them to change the tune, or give them to another instrument"));
        row.mute->setToolTip(tr("Mute"));
        row.alone->setToolTip(tr("Listen to this row alone"));
    }
    showValues();
}

void PartRows::showValues()
{
    for (int i = 0; i < rows_.size(); ++i) {
        rows_[i].sound->setCurrentIndex(rows_[i].sound->findData(parts_[i].sound));
        rows_[i].speed->setCurrentIndex(rows_[i].speed->findData(parts_[i].speed));
        rows_[i].mute->setChecked(parts_[i].muted);
        rows_[i].alone->setChecked(parts_[i].alone);
    }
}

void PartRows::tell(int i)
{
    if (i >= parts_.size())
        return;
    PartCurves part = parts_[i];
    part.sound = rows_[i].sound->currentData().toString();
    part.speed = rows_[i].speed->currentData().toDouble();
    part.muted = rows_[i].mute->isChecked();
    part.alone = rows_[i].alone->isChecked();
    emit picked(i);
    emit changed(i, part);
}

void PartRows::place()
{
    for (int i = 0; i < rows_.size(); ++i)
        rows_[i].host->setGeometry(view_->partHeader(i));
}
