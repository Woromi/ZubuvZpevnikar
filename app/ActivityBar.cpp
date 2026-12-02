#include "ActivityBar.hpp"

#include "KeyTips.hpp"

#include <QApplication>
#include <QButtonGroup>
#include <QEvent>
#include <QIcon>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

// A theme icon, else one of the style's own (not every desktop theme has them all).
QIcon icon(const QWidget* widget, const char* name, QStyle::StandardPixmap fallback) {
    return QIcon::fromTheme(QString::fromLatin1(name), widget->style()->standardIcon(fallback));
}

} // namespace

ActivityBar::ActivityBar(QWidget* parent) : QWidget(parent), group_(new QButtonGroup(this)) {
    setObjectName(QStringLiteral("activityBar"));
    setAutoFillBackground(true);
    updateShade();

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(3, 6, 3, 6);
    layout->setSpacing(4);
    group_->setExclusive(true);

    addButton(View::Home, icon(this, "go-home", QStyle::SP_DirHomeIcon),
              keytips::withKey(tr("Home"), appkeys::home()));
    addButton(View::Songs, icon(this, "view-list-details", QStyle::SP_FileDialogListView),
              keytips::withKey(tr("Songs"), appkeys::songs()));
    addButton(View::Song, icon(this, "document-edit", QStyle::SP_FileIcon),
              keytips::withKey(tr("Song Editor"), appkeys::songEditor()));
    addButton(View::Songbooks, icon(this, "view-media-playlist", QStyle::SP_DirIcon),
              keytips::withKey(tr("Songbooks"), appkeys::songbooks()));
    QToolButton* git = addButton(
        View::Git,
        QIcon::fromTheme(QStringLiteral("vcs-commit"),
                         QIcon::fromTheme(QStringLiteral("folder-git"),
                                          style()->standardIcon(QStyle::SP_DriveNetIcon))),
        keytips::withKey(tr("Git: publish your changes, download others'"), appkeys::git()));
    git->setObjectName(QStringLiteral("activityGit"));
    git->hide();
    layout->addStretch(1);

    settings_ = new QToolButton(this);
    settings_->setObjectName(QStringLiteral("activitySettings"));
    settings_->setIcon(icon(this, "configure", QStyle::SP_FileDialogDetailedView));
    settings_->setIconSize(QSize(24, 24));
    settings_->setAutoRaise(true);
    settings_->setToolTip(keytips::withKey(tr("Settings"), appkeys::settings()));
    connect(settings_, &QToolButton::clicked, this, &ActivityBar::settingsRequested);
    layout->addWidget(settings_);

    connect(group_, &QButtonGroup::idClicked, this,
            [this](int id) { emit viewRequested(static_cast<View>(id)); });
    setCurrent(View::Songs);
}

QToolButton* ActivityBar::addButton(View view, const QIcon& buttonIcon, const QString& toolTip) {
    auto* button = new QToolButton(this);
    button->setIcon(buttonIcon);
    button->setIconSize(QSize(24, 24));
    button->setCheckable(true);
    button->setAutoRaise(true);
    button->setToolTip(toolTip);
    group_->addButton(button, static_cast<int>(view));
    static_cast<QVBoxLayout*>(layout())->addWidget(button);
    return button;
}

void ActivityBar::setCurrent(View view) {
    if (QAbstractButton* button = group_->button(static_cast<int>(view)))
        button->setChecked(true);
}

void ActivityBar::setSongEnabled(bool open) {
    group_->button(static_cast<int>(View::Song))->setEnabled(open);
}

void ActivityBar::setGitVisible(bool visible) {
    group_->button(static_cast<int>(View::Git))->setVisible(visible);
}

void ActivityBar::updateShade() {
    // A shade apart from the views, like a code editor's bar: darker on a light palette, lighter
    // on a dark one.
    QPalette shade = QApplication::palette();
    const QColor window = shade.color(QPalette::Window);
    shade.setColor(QPalette::Window,
                   window.lightness() < 128 ? window.lighter(125) : window.darker(108));
    // Only when it differs: setPalette sends a PaletteChange of its own.
    if (palette() != shade)
        setPalette(shade);
}

void ActivityBar::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    // Light or dark switched: a widget with a palette of its own gets one or the other.
    if (event->type() == QEvent::ApplicationPaletteChange ||
        event->type() == QEvent::PaletteChange)
        updateShade();
}

QToolButton* ActivityBar::button(View view) const {
    return static_cast<QToolButton*>(group_->button(static_cast<int>(view)));
}
