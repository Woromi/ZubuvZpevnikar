#include "ScoreInputBar.hpp"

#include "KeyTips.hpp"

#include <QButtonGroup>
#include <QComboBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QSignalBlocker>
#include <QToolButton>
#include <QVBoxLayout>

ScoreInputBar::ScoreInputBar(QWidget* parent)
    : QWidget(parent), group_(new QButtonGroup(this)), dot_(new QToolButton) {
    group_->setExclusive(true);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(4, 2, 4, 2);
    outer->setSpacing(2);
    auto* layout = new QHBoxLayout;
    layout->setContentsMargins(0, 0, 0, 0);
    outer->addLayout(layout);
    layout->addWidget(new QLabel(tr("Length:")));
    for (const int length : {1, 2, 4, 8, 16}) {
        auto* button = new QToolButton;
        button->setObjectName(QStringLiteral("scoreLength%1").arg(length));
        button->setText(QString::number(length));
        button->setCheckable(true);
        button->setAutoRaise(true);
        button->setToolTip(tr("Note length 1/%1 (%2)")
                               .arg(length)
                               .arg(QString::number(length == 16 ? 6 : length)));
        group_->addButton(button, length);
        layout->addWidget(button);
    }
    dot_->setObjectName(QStringLiteral("scoreDot"));
    dot_->setText(tr("Dot"));
    dot_->setCheckable(true);
    dot_->setAutoRaise(true);
    dot_->setToolTip(tr("Dotted note: one and a half times as long (.)"));
    layout->addWidget(dot_);

    auto* rest = new QToolButton;
    rest->setObjectName(QStringLiteral("scoreRest"));
    rest->setText(tr("Rest"));
    rest->setToolTip(tr("Insert a rest of the chosen length (R)"));
    auto* bar = new QToolButton;
    bar->setObjectName(QStringLiteral("scoreBarCheck"));
    bar->setText(tr("Bar line"));
    bar->setToolTip(tr("Insert a bar check (|)"));
    insert_ = new QToolButton;
    insert_->setObjectName(QStringLiteral("scoreInsert"));
    insert_->setText(tr("Insert"));
    insert_->setEnabled(false);
    clear_ = new QToolButton;
    clear_->setObjectName(QStringLiteral("scoreClear"));
    clear_->setText(tr("Clear"));
    clear_->setEnabled(false);
    layout->addSpacing(8);
    layout->addWidget(insert_);
    layout->addWidget(clear_);
    layout->addSpacing(8);
    layout->addWidget(rest);
    layout->addWidget(bar);
    layout->addStretch();
    layout->addWidget(new QLabel(tr("Instrument:")));
    tuning_ = new QComboBox;
    tuning_->setObjectName(QStringLiteral("scoreTuning"));
    tuning_->addItem(tr("Automatic"));
    tuning_->addItem(tr("Guitar"));
    tuning_->addItem(tr("Bass"));
    tuning_->addItem(tr("Banjo (open G)"));
    tuning_->addItem(tr("Drums"));
    tuning_->setToolTip(tr("Automatic follows the staff at the cursor: the drum kit in a drum "
                           "staff, else the fretboard in the staff's tuning. Choosing drums or "
                           "a bass for a staff of something else, or the other way round, changes "
                           "the staff; Guitar and Banjo only force the fretboard's tuning."));
    layout->addWidget(tuning_);

    connect(group_, &QButtonGroup::idClicked, this, [this] { onPicked(); });
    connect(dot_, &QToolButton::clicked, this, [this] { onPicked(); });
    connect(insert_, &QToolButton::clicked, this, &ScoreInputBar::insertRequested);
    connect(clear_, &QToolButton::clicked, this, &ScoreInputBar::clearRequested);
    connect(rest, &QToolButton::clicked, this, &ScoreInputBar::restRequested);
    connect(bar, &QToolButton::clicked, this, &ScoreInputBar::barCheckRequested);
    connect(tuning_, &QComboBox::currentIndexChanged, this, &ScoreInputBar::tuningChoiceChanged);
    showInsertTip();
    showDuration();
}

ScoreInputBar::TuningChoice ScoreInputBar::tuningChoice() const {
    return static_cast<TuningChoice>(tuning_->currentIndex());
}

void ScoreInputBar::setAutomatic() {
    const QSignalBlocker blocker(tuning_);
    tuning_->setCurrentIndex(static_cast<int>(TuningChoice::Automatic));
}

void ScoreInputBar::setStagedCount(int count) {
    insert_->setEnabled(count > 0);
    clear_->setEnabled(count > 0);
}

void ScoreInputBar::setReplaceMode(bool replace) {
    replace_ = replace;
    insert_->setText(replace ? tr("Replace") : tr("Insert"));
    showInsertTip();
}

void ScoreInputBar::setKeyHints(const QString& insertKey, const QString& clearKey) {
    insertKey_ = insertKey;
    clearKey_ = clearKey;
    showInsertTip();
}

void ScoreInputBar::showInsertTip() {
    const QString insertKey =
        insertKey_.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(insertKey_);
    const QString clearKey =
        clearKey_.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(clearKey_);
    if (replace_)
        insert_->setToolTip(tr("Replace the selected note or chord by the staged notes; its "
                               "length and articulations stay%1. Double-clicking a fret or a drum "
                               "stages it and replaces at once.")
                                .arg(insertKey));
    else
        insert_->setToolTip(tr("Insert the staged notes at the cursor, as a note or a chord%1. "
                               "Double-clicking a fret or a drum stages it and inserts at once.")
                                .arg(insertKey));
    clear_->setToolTip(tr("Remove the staged notes%1").arg(clearKey));
}

void ScoreInputBar::onPicked() {
    if (updating_)
        return;
    if (group_->checkedId() < 0)
        return;
    duration_ = QString::number(group_->checkedId()) +
                (dot_->isChecked() ? QStringLiteral(".") : QString());
}

void ScoreInputBar::setDuration(const QString& duration) {
    duration_ = duration;
    showDuration();
}

void ScoreInputBar::showDuration() {
    updating_ = true;
    const bool dotted = duration_.endsWith(QLatin1Char('.'));
    QString digits = duration_;
    digits.remove(QLatin1Char('.'));
    bool ok = false;
    const int length = digits.toInt(&ok);
    QAbstractButton* button = ok ? group_->button(length) : nullptr;
    group_->setExclusive(false);
    for (QAbstractButton* other : group_->buttons())
        other->setChecked(false);
    group_->setExclusive(true);
    if (button)
        button->setChecked(true);
    dot_->setChecked(dotted);
    updating_ = false;
}

bool ScoreInputBar::isInputKey(const QKeyEvent* event) {
    const auto modifiers = event->modifiers();
    // Ctrl+Alt is AltGr on Windows ("|" is AltGr+W on a Czech keyboard).
    const bool altGr = (modifiers & Qt::ControlModifier) && (modifiers & Qt::AltModifier);
    if ((modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) && !altGr)
        return false;
    static const QString keys = QStringLiteral("12486.rR|");
    return event->text().size() == 1 && keys.contains(event->text());
}

bool ScoreInputBar::handleKey(const QString& text) {
    if (text == QLatin1String(".")) {
        toggleDot();
    } else if (text == QLatin1String("r") || text == QLatin1String("R")) {
        emit restRequested();
    } else if (text == QLatin1String("|")) {
        emit barCheckRequested();
    } else if (text == QLatin1String("6")) {
        pickLength(QStringLiteral("16"));
    } else if (text == QLatin1String("1") || text == QLatin1String("2") ||
               text == QLatin1String("4") || text == QLatin1String("8")) {
        pickLength(text);
    } else {
        return false;
    }
    return true;
}

void ScoreInputBar::pickLength(const QString& length) {
    bool ok = false;
    const int value = length.toInt(&ok);
    if (!ok || !group_->button(value))
        return;
    group_->button(value)->click();
}

void ScoreInputBar::toggleDot() {
    dot_->click();
}
