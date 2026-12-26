#include "NoteEditor.h"

#include "PartRows.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

NoteEditor::NoteEditor(CurveView* view)
    : QWidget(view), view_(view), roll_(new NoteRoll(this))
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    auto* h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    auto* tools = new QWidget(this);
    tools->setFixedWidth(CurveView::kLeft - 44);   // the roll's names of the keys are 44 wide: its time begins where the view's does
    auto* v = new QVBoxLayout(tools);
    v->setContentsMargins(6, 6, 6, 6);
    v->setSpacing(6);
    back_ = new QPushButton(style()->standardIcon(QStyle::SP_ArrowBack), QString(), tools);
    name_ = new QLabel(tools);
    count_ = new QLabel(tools);
    up_ = new QPushButton(tools);
    down_ = new QPushButton(tools);
    to_ = new QComboBox(tools);
    delete_ = new QPushButton(tools);
    heardAgain_ = new QPushButton(tools);
    name_->setStyleSheet(QStringLiteral("color:#e8ebf2;font-weight:bold"));
    count_->setStyleSheet(QStringLiteral("color:#a9b0c2"));
    count_->setWordWrap(true);
    v->addWidget(back_);
    v->addWidget(name_);
    v->addWidget(count_);
    for (QWidget* w : std::initializer_list<QWidget*>{up_, down_, to_, delete_, heardAgain_})
        v->addWidget(w);
    v->addStretch(1);
    for (QWidget* w : std::initializer_list<QWidget*>{back_, up_, down_, to_, delete_, heardAgain_})
        w->setFocusPolicy(Qt::TabFocus);
    h->addWidget(tools);
    h->addWidget(roll_, 1);
    h->addSpacing(CurveView::kRight);
    hide();

    connect(view, &CurveView::rowsMoved, this, &NoteEditor::place);
    connect(view, &CurveView::windowMoved, this, [this] { roll_->setWindow(view_->window()); });
    connect(back_, &QPushButton::clicked, this, &NoteEditor::close);
    connect(up_, &QPushButton::clicked, this, [this] { roll_->shift(12); });
    connect(down_, &QPushButton::clicked, this, [this] { roll_->shift(-12); });
    connect(delete_, &QPushButton::clicked, roll_, &NoteRoll::removeChosen);
    connect(heardAgain_, &QPushButton::clicked, this, [this] { emit asHeard(row_); });
    connect(to_, &QComboBox::activated, this, [this] {
        const QVariant row = to_->currentData();
        to_->setCurrentIndex(0);
        if (row.isValid() && !roll_->chosen().isEmpty())
            emit moved(row_, roll_->chosen(), row.toInt());
    });
    connect(roll_, &NoteRoll::edited, this, [this] { emit edited(row_, roll_->notes()); });
    connect(roll_, &NoteRoll::touched, this, [this](int key) { emit touched(row_, key); });
    connect(roll_, &NoteRoll::chosenChanged, this, &NoteEditor::updateTools);
    connect(roll_, &NoteRoll::seekWanted, view_, &CurveView::seekWanted);
    retranslate();
}

void NoteEditor::open(int row)
{
    if (row < 0 || row >= int(heard_.size()) || row >= now_.size())
        return;
    row_ = row;
    roll_->setNotes(*TrackParts::notesOf(heard_, now_, row), false);
    setParts(heard_, now_);
    retranslate();
    place();
    show();
    raise();
    roll_->setFocus();
}

void NoteEditor::close()
{
    if (row_ < 0)
        return;
    row_ = -1;
    hide();
    view_->setFocus();
    emit closed();
}

void NoteEditor::setParts(const TrackParts::Parts& heard, const QList<PartCurves>& now)
{
    heard_ = heard;
    now_ = now;
    if (row_ < 0)
        return;
    if (row_ >= int(heard_.size()) || row_ >= now_.size()) {
        close();
        return;
    }
    roll_->setNotes(*TrackParts::notesOf(heard_, now_, row_), true);
    roll_->setLook(CurveView::rowColour(row_), heard_[size_t(row_)].drums);
    NoteRoll::Notes others;
    for (int i = 0; i < int(heard_.size()); ++i)
        if (i != row_ && !heard_[size_t(i)].drums) {
            const auto notes = TrackParts::notesOf(heard_, now_, i);
            others.insert(others.end(), notes->begin(), notes->end());
        }
    roll_->setOthers(others);
    retranslate();
}

void NoteEditor::retranslate()
{
    back_->setText(tr("All rows"));
    back_->setToolTip(tr("Back to the curves (Esc)"));
    up_->setText(tr("Octave up"));
    down_->setText(tr("Octave down"));
    delete_->setText(tr("Delete"));
    heardAgain_->setText(tr("As it was"));
    heardAgain_->setToolTip(tr("Takes back every change of this instrument's notes"));
    to_->clear();
    to_->addItem(tr("Move to..."));
    to_->setToolTip(tr("The chosen notes to another instrument: when the computer gave them to the wrong one"));
    if (row_ >= 0 && row_ < now_.size()) {
        name_->setText(PartRows::soundName(now_[row_].sound));
        for (int i = 0; i < int(heard_.size()) && i < now_.size(); ++i)
            if (i != row_ && !heard_[size_t(i)].drums)
                to_->addItem(PartRows::soundName(now_[i].sound), i);
    }
    updateTools();
}

void NoteEditor::updateTools()
{
    const int chosen = int(roll_->chosen().size());
    const bool drums = row_ >= 0 && row_ < int(heard_.size()) && heard_[size_t(row_)].drums;
    for (QWidget* w : std::initializer_list<QWidget*>{up_, down_, delete_, to_})
        w->setEnabled(chosen > 0);
    for (QWidget* w : std::initializer_list<QWidget*>{up_, down_, to_})
        w->setVisible(!drums);   // (a drum's number is not a pitch)
    heardAgain_->setEnabled(row_ >= 0 && row_ < now_.size() && now_[row_].notes);
    count_->setText(tr("%1 notes, %2 chosen").arg(roll_->notes().size()).arg(chosen));
}

void NoteEditor::place()
{
    setGeometry(view_->rowsArea());
    roll_->setWindow(view_->window());
}

void NoteEditor::keyPressEvent(QKeyEvent* e)
{
    if (e->key() == Qt::Key_Escape)
        close();
    else
        QWidget::keyPressEvent(e);   // the view: Left, Right, Home
}

void NoteEditor::paintEvent(QPaintEvent*)
{
    QPainter(this).fillRect(rect(), QColor(24, 26, 32));
}
