#include "GitPage.hpp"

#include "DiffView.hpp"
#include "GitTrust.hpp"
#include "PageHeader.hpp"
#include "convert.hpp"

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QInputDialog>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <zub/core/textfile.hpp>

namespace {

constexpr int pathRole = Qt::UserRole;       // a change's path, a commit's index
constexpr int changeRole = Qt::UserRole + 1; // the index into status_.changes
constexpr int historyCount = 50;
constexpr std::size_t maxDiffBytes = 1024 * 1024; // larger files are not compared (UI thread)

QString kindText(zub::git::Change::Kind kind) {
    using Kind = zub::git::Change::Kind;
    switch (kind) {
    case Kind::Added:
    case Kind::Untracked:
        return GitPage::tr("new", "a changed file");
    case Kind::Modified:
        return GitPage::tr("edited", "a changed file");
    case Kind::Deleted:
        return GitPage::tr("deleted", "a changed file");
    case Kind::Renamed:
        return GitPage::tr("renamed", "a changed file");
    case Kind::Conflict:
        return GitPage::tr("conflict", "a changed file");
    }
    return {};
}

QString groupText(zub::git::Group group) {
    switch (group) {
    case zub::git::Group::Songs:
        return GitPage::tr("Songs");
    case zub::git::Group::Songbooks:
        return GitPage::tr("Songbooks");
    case zub::git::Group::Other:
        return GitPage::tr("Other", "files that are no songs or songbooks");
    case zub::git::Group::Submodules:
        return GitPage::tr("Submodules", "git submodules whose checked-out commit moved");
    }
    return {};
}

QString utf8(const QByteArray& bytes) {
    return QString::fromUtf8(bytes).trimmed();
}

std::string toStd(const QByteArray& bytes) {
    return {bytes.constData(), static_cast<std::size_t>(bytes.size())};
}

} // namespace

GitPage::GitPage(Hooks hooks, QWidget* parent)
    : QWidget(parent), hooks_(std::move(hooks)), statusRunner_(new GitRunner(this)),
      logRunner_(new GitRunner(this)), diffRunner_(new GitRunner(this)),
      actionRunner_(new GitRunner(this)), historyRunner_(new GitRunner(this)) {
    setObjectName(QStringLiteral("gitPage"));
    connect(statusRunner_, &GitRunner::finished, this, &GitPage::onStatusRead);
    connect(logRunner_, &GitRunner::finished, this, &GitPage::onLogRead);
    connect(diffRunner_, &GitRunner::finished, this, &GitPage::onDiffRead);
    connect(actionRunner_, &GitRunner::finished, this, &GitPage::onAction);
    connect(historyRunner_, &GitRunner::finished, this, &GitPage::onHistoryDiffRead);

    download_ = new QAction(QIcon::fromTheme(QStringLiteral("download")), tr("Pu&ll"), this);
    download_->setObjectName(QStringLiteral("gitDownload"));
    connect(download_, &QAction::triggered, this, &GitPage::download);
    publish_ =
        new QAction(QIcon::fromTheme(QStringLiteral("upload")), tr("Commit and &Push"), this);
    publish_->setObjectName(QStringLiteral("gitPublish"));
    connect(publish_, &QAction::triggered, this,
            [this] { startPublish(hasRemote_ && !diverged()); });
    commitOnly_ = new QAction(tr("&Commit"), this);
    commitOnly_->setObjectName(QStringLiteral("gitCommitOnly"));
    commitOnly_->setToolTip(tr("Commit the checked files without pushing them"));
    connect(commitOnly_, &QAction::triggered, this, [this] { startPublish(false); });

    QToolBar* header = createPageHeader(tr("Git"), this);
    auto* spacer = new QWidget(header);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    header->addWidget(spacer);
    header->addAction(download_);

    // The status row: where the library stands against the server.
    statusLabel_ = new QLabel(this);
    statusLabel_->setObjectName(QStringLiteral("gitStatus"));
    statusLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    setServer_ = new QPushButton(tr("Set Server…"), this);
    setServer_->setObjectName(QStringLiteral("gitSetServer"));
    connect(setServer_, &QPushButton::clicked, this, &GitPage::setServer);
    statusPublish_ = new QToolButton(this);
    statusPublish_->setObjectName(QStringLiteral("gitStatusPublish"));
    statusPublish_->setDefaultAction(publish_);
    statusPublish_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    cancel_ = new QPushButton(tr("Cancel"), this);
    cancel_->setObjectName(QStringLiteral("gitCancel"));
    connect(cancel_, &QPushButton::clicked, this, [this] {
        actionRunner_->cancel();
        finishAction(tr("Cancelled."));
    });
    auto* statusRow = new QHBoxLayout;
    statusRow->setContentsMargins(10, 4, 10, 8);
    statusRow->addWidget(statusLabel_, 1);
    statusRow->addWidget(setServer_);
    statusRow->addWidget(statusPublish_);
    statusRow->addWidget(cancel_);

    // Errors: a line in plain words, git's own output under Details.
    errorBar_ = new QWidget(this);
    errorBar_->setObjectName(QStringLiteral("gitErrorBar"));
    errorBar_->setAutoFillBackground(true);
    updateErrorShade();
    errorText_ = new QLabel(errorBar_);
    errorText_->setObjectName(QStringLiteral("gitErrorText"));
    errorText_->setWordWrap(true);
    errorText_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    errorDetailsButton_ = new QToolButton(errorBar_);
    errorDetailsButton_->setText(tr("Details"));
    errorDetailsButton_->setCheckable(true);
    auto* closeError = new QToolButton(errorBar_);
    closeError->setIcon(QIcon::fromTheme(QStringLiteral("window-close"),
                                         style()->standardIcon(QStyle::SP_TitleBarCloseButton)));
    closeError->setAutoRaise(true);
    closeError->setToolTip(tr("Close"));
    connect(closeError, &QToolButton::clicked, this, &GitPage::clearError);
    errorDetails_ = new QPlainTextEdit(errorBar_);
    errorDetails_->setReadOnly(true);
    errorDetails_->setMaximumHeight(120);
    errorDetails_->hide();
    connect(errorDetailsButton_, &QToolButton::toggled, errorDetails_, &QWidget::setVisible);
    auto* errorLayout = new QVBoxLayout(errorBar_);
    errorLayout->setContentsMargins(10, 6, 10, 6);
    auto* errorRow = new QHBoxLayout;
    errorRow->addWidget(errorText_, 1);
    errorRow->addWidget(errorDetailsButton_);
    errorRow->addWidget(closeError);
    errorLayout->addLayout(errorRow);
    errorLayout->addWidget(errorDetails_);
    errorBar_->hide();

    blockedLabel_ = new QLabel(this);
    blockedLabel_->setObjectName(QStringLiteral("gitBlocked"));
    blockedLabel_->setAlignment(Qt::AlignCenter);
    blockedLabel_->setWordWrap(true);
    blockedLabel_->hide();

    // An untrusted library: what it would make git run, and the one way on. No git runs before.
    trustPanel_ = new QWidget(this);
    trustPanel_->setObjectName(QStringLiteral("gitTrustPanel"));
    trustText_ = new QLabel(trustPanel_);
    trustText_->setObjectName(QStringLiteral("gitTrustText"));
    trustText_->setWordWrap(true);
    trustText_->setTextFormat(Qt::PlainText);
    trustText_->setFixedWidth(560); // its height is set for this width with the text
    auto* trustButton = new QPushButton(tr("Trust This Library"), trustPanel_);
    trustButton->setObjectName(QStringLiteral("gitTrust"));
    connect(trustButton, &QPushButton::clicked, this, [this] {
        gittrust::trust(root_);
        emit trusted();
        refresh();
    });
    // A box of a readable width in the middle; the label keeps its wrapped height in it.
    auto* trustBox = new QWidget(trustPanel_);
    auto* boxLayout = new QVBoxLayout(trustBox);
    boxLayout->addWidget(trustText_);
    boxLayout->addWidget(trustButton, 0, Qt::AlignLeft);
    auto* trustLayout = new QVBoxLayout(trustPanel_);
    trustLayout->addStretch(1);
    trustLayout->addWidget(trustBox, 0, Qt::AlignHCenter);
    trustLayout->addStretch(2);
    trustPanel_->hide();

    // Changed Files: unsaved edits first, then the list and the diff, the message at the bottom.
    auto* changesPage = new QWidget(this);
    unsavedRow_ = new QWidget(changesPage);
    unsavedLabel_ = new QLabel(unsavedRow_);
    unsavedLabel_->setObjectName(QStringLiteral("gitUnsaved"));
    auto* saveAll = new QPushButton(tr("Save All"), unsavedRow_);
    saveAll->setObjectName(QStringLiteral("gitSaveAll"));
    connect(saveAll, &QPushButton::clicked, this, [this] {
        if (hooks_.saveAll)
            hooks_.saveAll();
        refresh();
    });
    auto* unsavedLayout = new QHBoxLayout(unsavedRow_);
    unsavedLayout->setContentsMargins(4, 2, 4, 2);
    unsavedLayout->addWidget(unsavedLabel_, 1);
    unsavedLayout->addWidget(saveAll);
    unsavedRow_->hide();

    changes_ = new QTreeWidget(changesPage);
    changes_->setObjectName(QStringLiteral("gitChanges"));
    changes_->setColumnCount(2);
    changes_->setHeaderHidden(true);
    changes_->header()->setStretchLastSection(false);
    changes_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    changes_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    changes_->setRootIsDecorated(false);
    changes_->setIndentation(16);
    connect(changes_, &QTreeWidget::currentItemChanged, this, &GitPage::showDiff);
    connect(changes_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item) {
        if (filling_)
            return;
        const QString path = item->data(0, pathRole).toString();
        if (!path.isEmpty())
            choices_[toStdString(path)] = item->checkState(0) == Qt::Checked;
        else // a group: Qt checks its rows
            for (int i = 0; i < item->childCount(); ++i)
                choices_[toStdString(item->child(i)->data(0, pathRole).toString())] =
                    item->child(i)->checkState(0) == Qt::Checked;
        updateMessage();
        updateState();
    });
    connect(changes_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        const QString path = item->data(0, pathRole).toString();
        const auto file = root_ / pathFromUtf8(toStdString(path));
        if (!path.isEmpty() && hooks_.openFile && path.endsWith(QStringLiteral(".tex")) &&
            path.startsWith(QStringLiteral("songs/")) && QFileInfo::exists(toQString(file)))
            hooks_.openFile(file);
    });
    diff_ = new DiffView(changesPage);
    diff_->setObjectName(QStringLiteral("gitDiff"));
    auto* splitter = new QSplitter(Qt::Horizontal, changesPage);
    splitter->addWidget(changes_);
    splitter->addWidget(diff_);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 2);
    splitter->setChildrenCollapsible(false);

    message_ = new QLineEdit(changesPage);
    message_->setObjectName(QStringLiteral("gitMessage"));
    message_->setPlaceholderText(tr("What changed"));
    connect(message_, &QLineEdit::textEdited, this, [this](const QString& text) {
        messageEdited_ = !text.isEmpty();
        updateState();
    });
    auto* publishKey = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), message_);
    publishKey->setContext(Qt::WidgetShortcut);
    connect(publishKey, &QShortcut::activated, publish_, &QAction::trigger);
    publishButton_ = new QToolButton(changesPage);
    publishButton_->setObjectName(QStringLiteral("gitPublishButton"));
    publishButton_->setDefaultAction(publish_);
    publishButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    auto* more = new QMenu(publishButton_);
    more->addAction(commitOnly_);
    publishButton_->setMenu(more);
    publishButton_->setPopupMode(QToolButton::MenuButtonPopup);
    auto* messageRow = new QHBoxLayout;
    messageRow->addWidget(new QLabel(tr("&Message:"), changesPage));
    static_cast<QLabel*>(messageRow->itemAt(0)->widget())->setBuddy(message_);
    messageRow->addWidget(message_, 1);
    messageRow->addWidget(publishButton_);

    auto* listPage = new QWidget(changesPage);
    auto* listLayout = new QVBoxLayout(listPage);
    listLayout->setContentsMargins(0, 0, 0, 0);
    listLayout->addWidget(splitter, 1);
    listLayout->addLayout(messageRow);
    auto* nothing = new QLabel(tr("Nothing changed since the last commit."), changesPage);
    nothing->setObjectName(QStringLiteral("gitNothing"));
    nothing->setAlignment(Qt::AlignCenter);
    nothing->setEnabled(false);
    changesStack_ = new QStackedWidget(changesPage);
    changesStack_->addWidget(nothing);
    changesStack_->addWidget(listPage);
    auto* changesLayout = new QVBoxLayout(changesPage);
    changesLayout->setContentsMargins(6, 6, 6, 6);
    changesLayout->addWidget(changesStack_, 1);

    // History: the commits | the selected commit's files.
    auto* historyPage = new QWidget(this);
    history_ = new QTreeWidget(historyPage);
    history_->setObjectName(QStringLiteral("gitHistory"));
    history_->setColumnCount(3);
    history_->setHeaderLabels({tr("Date"), tr("Author"), tr("Message")});
    history_->setRootIsDecorated(false);
    history_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    history_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    connect(history_, &QTreeWidget::currentItemChanged, this, &GitPage::showCommitFiles);
    historyFiles_ = new QListWidget(historyPage);
    historyFiles_->setObjectName(QStringLiteral("gitHistoryFiles"));
    const auto openSong = [this](const QString& path) {
        const auto file = root_ / pathFromUtf8(toStdString(path));
        if (hooks_.openFile && path.startsWith(QStringLiteral("songs/")) &&
            path.endsWith(QStringLiteral(".tex")) && QFileInfo::exists(toQString(file)))
            hooks_.openFile(file);
    };
    connect(historyFiles_, &QListWidget::itemDoubleClicked, this,
            [openSong](QListWidgetItem* item) { openSong(item->data(pathRole).toString()); });
    connect(historyFiles_, &QListWidget::currentItemChanged, this, &GitPage::showHistoryDiff);
    historyFiles_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(historyFiles_, &QListWidget::customContextMenuRequested, this,
            [this, openSong](const QPoint& at) {
                QListWidgetItem* item = historyFiles_->itemAt(at);
                if (!item)
                    return;
                const QString path = item->data(pathRole).toString();
                QMenu menu(this);
                QAction* open = menu.addAction(tr("Open Song"));
                open->setEnabled(path.startsWith(QStringLiteral("songs/")) &&
                                 path.endsWith(QStringLiteral(".tex")) &&
                                 QFileInfo::exists(toQString(root_ / pathFromUtf8(toStdString(path)))));
                if (menu.exec(historyFiles_->viewport()->mapToGlobal(at)) == open)
                    openSong(path);
            });
    historyDiff_ = new DiffView(historyPage);
    historyDiff_->setObjectName(QStringLiteral("gitHistoryDiff"));
    auto* commitSide = new QSplitter(Qt::Vertical, historyPage);
    commitSide->addWidget(historyFiles_);
    commitSide->addWidget(historyDiff_);
    commitSide->setStretchFactor(0, 1);
    commitSide->setStretchFactor(1, 3);
    auto* historySplitter = new QSplitter(Qt::Horizontal, historyPage);
    historySplitter->addWidget(history_);
    historySplitter->addWidget(commitSide);
    historySplitter->setStretchFactor(0, 1);
    historySplitter->setStretchFactor(1, 2);
    auto* historyLayout = new QVBoxLayout(historyPage);
    historyLayout->setContentsMargins(6, 6, 6, 6);
    historyLayout->addWidget(historySplitter);

    tabs_ = new QTabWidget(this);
    tabs_->setObjectName(QStringLiteral("gitTabs"));
    tabs_->setDocumentMode(true);
    tabs_->addTab(changesPage, tr("Changed Files"));
    tabs_->addTab(historyPage, tr("History"));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(header);
    layout->addLayout(statusRow);
    layout->addWidget(unsavedRow_);
    layout->addWidget(errorBar_);
    layout->addWidget(blockedLabel_, 1);
    layout->addWidget(trustPanel_, 1);
    layout->addWidget(tabs_, 1);

    // Back to the app after a commit in a terminal: read the status again.
    connect(qApp, &QGuiApplication::applicationStateChanged, this,
            [this](Qt::ApplicationState state) {
                if (state == Qt::ApplicationActive && isVisible())
                    refresh();
            });
    updateState();
}

void GitPage::setLibrary(const std::filesystem::path& root) {
    if (root == root_)
        return;
    for (GitRunner* runner :
         {statusRunner_, logRunner_, diffRunner_, actionRunner_, historyRunner_})
        runner->cancel();
    root_ = root;
    trustedNow_ = true;
    status_ = {};
    statusKnown_ = false;
    hasRemote_ = false;
    history_->clear();
    commits_.clear();
    choices_.clear();
    messageEdited_ = false;
    message_->clear();
    pushing_ = false;
    askingIdentity_ = false;
    toCommit_.clear();
    lastResult_.clear();
    clearError();
    fillChanges();
    updateState();
    if (isVisible())
        refresh();
}

void GitPage::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    refresh();
}

void GitPage::refresh() {
    if (root_.empty())
        return;
    trustedNow_ = gittrust::isTrusted(root_);
    if (!trustedNow_) {
        // Nothing runs, not even `git status` (core.fsmonitor would).
        clearError();
        lastResult_.clear();
        for (GitRunner* runner : {statusRunner_, logRunner_, diffRunner_, historyRunner_})
            runner->cancel();
        QStringList names;
        for (const auto& risk : gittrust::risks(root_))
            names << toQString(risk);
        trustText_->setText(
            tr("This song library brings git settings that run programs: %1.\n\ngit would run "
               "them when it commits, pulls or even only reads the library's state. Trust the "
               "library only if you know where it comes from; until then the app runs no git "
               "in it.")
                .arg(names.join(QStringLiteral(", "))));
        trustText_->setFixedHeight(trustText_->heightForWidth(trustText_->width()));
        statusKnown_ = false;
        updateState();
        return;
    }
    readStatus();
}

void GitPage::readStatus() {
    // `config --get` fails (exit 1) for an unset key: every step runs anyway.
    statusRunner_->run(QStringLiteral("status"),
                       {zub::git::statusCommand(root_),
                        zub::git::configGetCommand(root_, "remote.origin.url"),
                        zub::git::configGetCommand(root_, "core.sshCommand")},
                       true);
}

void GitPage::onStatusRead(const GitRunner::Result& result) {
    if (result.out.empty() || result.stepOk.empty() || !result.stepOk[0]) {
        statusKnown_ = false;
        showError(tr("git could not read this library's state."), result.error);
        updateState();
        return;
    }
    status_ = zub::git::parseStatus(toStd(result.out[0]));
    statusKnown_ = true;
    hasRemote_ = result.out.size() > 1 && !utf8(result.out[1]).isEmpty();
    // The user's own ssh command (a key, plink) is kept: BatchMode only replaces plain ssh.
    actionRunner_->setBatchSsh(result.out.size() < 3 || utf8(result.out[2]).isEmpty());
    fillChanges();
    updateState();
    if (!status_.initial)
        logRunner_->run(QStringLiteral("log"), {zub::git::logCommand(root_, historyCount)});
    else
        history_->clear();
}

void GitPage::onLogRead(const GitRunner::Result& result) {
    if (!result.ok || result.out.empty())
        return;
    commits_.clear();
    const QString current = history_->currentItem()
                                ? history_->currentItem()->data(0, pathRole + 2).toString()
                                : QString();
    history_->clear();
    const auto commits = zub::git::parseLog(toStd(result.out[0]));
    QTreeWidgetItem* select = nullptr;
    for (std::size_t i = 0; i < commits.size(); ++i) {
        const auto& commit = commits[i];
        auto* item = new QTreeWidgetItem(history_);
        item->setText(0, QLocale().toString(toDateTime(commit.time), QLocale::ShortFormat));
        item->setText(1, toQString(commit.author));
        QString subject = toQString(commit.subject);
        // The newest `ahead` commits are the ones the server does not have yet.
        if (status_.upstream && static_cast<int>(i) < status_.ahead) {
            subject += QStringLiteral("  ·  ") + tr("not pushed");
            QFont bold = item->font(2);
            bold.setBold(true);
            for (int column = 0; column < 3; ++column)
                item->setFont(column, bold);
        }
        item->setText(2, subject);
        item->setData(0, pathRole, static_cast<int>(i));
        item->setData(0, pathRole + 2, toQString(commit.hash));
        if (toQString(commit.hash) == current)
            select = item;
    }
    commits_ = commits;
    if (select)
        history_->setCurrentItem(select);
    showCommitFiles();
}

void GitPage::fillChanges() {
    filling_ = true;
    const QString current =
        changes_->currentItem() ? changes_->currentItem()->data(0, pathRole).toString() : QString();
    const QSignalBlocker blocker(changes_);
    changes_->clear();
    std::map<zub::git::Group, QTreeWidgetItem*> groups;
    for (const auto group : {zub::git::Group::Songs, zub::git::Group::Songbooks,
                             zub::git::Group::Submodules, zub::git::Group::Other}) {
        auto* item = new QTreeWidgetItem(changes_);
        item->setText(0, groupText(group));
        QFont bold = item->font(0);
        bold.setBold(true);
        item->setFont(0, bold);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
        item->setCheckState(0, Qt::Unchecked);
        item->setExpanded(true);
        groups[group] = item;
    }
    QTreeWidgetItem* select = nullptr;
    for (std::size_t i = 0; i < status_.changes.size(); ++i) {
        const auto& change = status_.changes[i];
        auto info = zub::git::classify(change.path);
        if (change.submodule) {
            // A moved pin (the package's, ...): never checked by default, a pull that brings a
            // new pin leaves the old checkout behind, and committing that would move it back.
            info.group = zub::git::Group::Submodules;
            info.name = change.path;
            info.checkedByDefault = false;
            info.isWishList = false;
        }
        auto* item = new QTreeWidgetItem(groups[info.group]);
        item->setText(0, info.isWishList ? tr("Wish list") : displayName(change.path, info));
        item->setText(1, change.submodule ? tr("other commit", "a submodule checked out at a "
                                                               "commit other than its pinned one")
                                          : kindText(change.kind));
        item->setToolTip(0, toQString(change.oldPath.empty()
                                          ? change.path
                                          : change.oldPath + " → " + change.path));
        item->setData(0, pathRole, toQString(change.path));
        item->setData(0, changeRole, static_cast<int>(i));
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        const auto choice = choices_.find(change.path);
        const bool checked = choice != choices_.end() ? choice->second : info.checkedByDefault;
        item->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);
        if (toQString(change.path) == current)
            select = item;
    }
    for (auto& [group, item] : groups) {
        if (item->childCount() == 0)
            delete item;
    }
    if (!select && changes_->topLevelItemCount() > 0 &&
        changes_->topLevelItem(0)->childCount() > 0)
        select = changes_->topLevelItem(0)->child(0);
    changes_->setCurrentItem(select);
    filling_ = false;
    showDiff();
    updateMessage();
}

std::vector<zub::git::Change> GitPage::checkedChanges() const {
    std::vector<zub::git::Change> checked;
    for (int g = 0; g < changes_->topLevelItemCount(); ++g) {
        const QTreeWidgetItem* group = changes_->topLevelItem(g);
        for (int i = 0; i < group->childCount(); ++i) {
            const QTreeWidgetItem* item = group->child(i);
            const int index = item->data(0, changeRole).toInt();
            if (item->checkState(0) == Qt::Checked && index >= 0 &&
                static_cast<std::size_t>(index) < status_.changes.size())
                checked.push_back(status_.changes[static_cast<std::size_t>(index)]);
        }
    }
    return checked;
}

void GitPage::updateMessage() {
    if (messageEdited_)
        return;
    message_->setText(toQString(zub::git::suggestMessage(
        checkedChanges(), [this](std::string_view path) {
            return hooks_.songTitle ? toStdString(hooks_.songTitle(root_ / pathFromUtf8(path)).first)
                                    : std::string();
        })));
}

bool GitPage::busy() const {
    return actionRunner_->isRunning() || askingIdentity_;
}

void GitPage::updateState() {
    const bool blocked = statusKnown_ && (status_.detached || status_.hasConflicts() ||
                                          zub::git::operationInProgress(root_));
    if (blocked) {
        blockedLabel_->setText(
            status_.detached
                ? tr("No branch is checked out: switch to one in a git tool.")
                : tr("git is in the middle of a merge: finish it in a git tool."));
    }
    blockedLabel_->setVisible(blocked && trustedNow_);
    trustPanel_->setVisible(!trustedNow_);
    tabs_->setVisible(!blocked && trustedNow_);

    const int unsaved = hooks_.unsavedCount ? hooks_.unsavedCount() : 0;
    unsavedLabel_->setText(tr("Unsaved edits in %n file(s)", nullptr, unsaved));
    unsavedRow_->setVisible(unsaved > 0);
    changesStack_->setCurrentIndex(status_.changes.empty() ? 0 : 1);

    const bool idle = !busy() && statusKnown_ && !blocked;
    const bool anyChecked = !checkedChanges().empty();
    const bool hasMessage = !message_->text().trimmed().isEmpty();
    const QString unsavedWhy = tr("Save the open files first");

    // Commit and Push: commits the checked files and pushes everything; without a server, or
    // when both sides have new commits (joining them is for a git tool), it only commits.
    const bool joinElsewhere = diverged();
    const bool canPublish = hasRemote_ && !joinElsewhere;
    const QString divergedText =
        tr("Both you and the server have new commits: join them in a git tool.");
    const bool canCommit = anyChecked && hasMessage;
    // Commits to push: ahead of the upstream, or a branch the server does not have yet.
    const bool canPush =
        canPublish && !status_.initial && (status_.ahead > 0 || !status_.upstream);
    publish_->setText(!canPublish ? tr("&Commit")
                      : anyChecked ? tr("Commit and &Push")
                                   : tr("&Push"));
    publish_->setToolTip(unsaved > 0   ? unsavedWhy
                         : !canPublish ? tr("Commit the checked files")
                         : anyChecked  ? tr("Commit the checked files and push them (git fetch, "
                                            "git commit, git push)")
                                       : tr("Push the commits the server does not have yet"));
    publish_->setEnabled(idle && unsaved == 0 && (canCommit || (canPush && !anyChecked)));
    commitOnly_->setEnabled(idle && unsaved == 0 && canCommit);
    publishButton_->setPopupMode(canPublish ? QToolButton::MenuButtonPopup
                                            : QToolButton::DelayedPopup);
    publishButton_->menu()->setEnabled(canPublish);

    download_->setEnabled(idle && unsaved == 0 && status_.upstream.has_value() && !joinElsewhere);
    download_->setToolTip(unsaved > 0       ? unsavedWhy
                          : joinElsewhere   ? divergedText
                          : status_.upstream
                              ? tr("Pull what others pushed (git fetch, git merge --ff-only)")
                              : tr("This branch has no upstream to pull from"));

    // The status row.
    QString text;
    if (!trustedNow_) {
        text = tr("Not trusted yet");
    } else if (root_.empty() || !statusKnown_) {
        text = tr("Reading the library's state…");
    } else if (!hasRemote_) {
        text = tr("No server set up");
    } else if (!status_.upstream) {
        text = tr("Not pushed yet");
    } else {
        QStringList parts;
        if (status_.ahead > 0)
            parts << tr("%n commit(s) to push", nullptr, status_.ahead);
        if (status_.behind > 0)
            parts << tr("%n commit(s) to pull", nullptr, status_.behind);
        const auto fetched = QFileInfo(toQString(root_ / ".git" / "FETCH_HEAD"));
        if (parts.isEmpty()) {
            text = fetched.exists()
                       ? tr("Up to date with %1 (fetched %2)")
                             .arg(toQString(*status_.upstream),
                                  QLocale().toString(fetched.lastModified(), QLocale::ShortFormat))
                       : tr("Not fetched yet");
        } else {
            if (joinElsewhere)
                parts << tr("join them in a git tool");
            text = parts.join(QStringLiteral(" · "));
        }
    }
    if (busy()) {
        const QString op = actionRunner_->operation();
        text = op == QStringLiteral("pullFetch") || op == QStringLiteral("pullMerge")
                   ? tr("Pulling…")
               : op == QStringLiteral("push") ? tr("Pushing…")
               : op == QStringLiteral("fetch") ? tr("Fetching…")
                                               : tr("Committing…");
    } else if (!lastResult_.isEmpty()) {
        text = lastResult_ + QStringLiteral(" · ") + text;
    }
    statusLabel_->setText(text);
    statusLabel_->setToolTip(status_.branch.empty()
                                 ? QString()
                                 : tr("Branch %1").arg(toQString(status_.branch)) +
                                       (status_.upstream
                                            ? QStringLiteral(" → ") + toQString(*status_.upstream)
                                            : QString()));
    setServer_->setVisible(statusKnown_ && !hasRemote_ && !busy());
    statusPublish_->setVisible(statusKnown_ && !busy() && !blocked && status_.changes.empty() &&
                               canPush);
    // Only the network part can be stopped: a killed commit or merge would leave the repository
    // locked or half updated.
    const QString op = actionRunner_->operation();
    cancel_->setVisible(actionRunner_->isRunning() &&
                        (op == QStringLiteral("fetch") || op == QStringLiteral("pullFetch") ||
                         op == QStringLiteral("push")));
}

void GitPage::showDiff() {
    const QTreeWidgetItem* item = changes_->currentItem();
    const QString path = item ? item->data(0, pathRole).toString() : QString();
    if (path.isEmpty()) {
        diffRunner_->cancel();
        diff_->clear();
        return;
    }
    const int index = item->data(0, changeRole).toInt();
    if (index < 0 || static_cast<std::size_t>(index) >= status_.changes.size())
        return;
    const auto& change = status_.changes[static_cast<std::size_t>(index)];
    if (change.submodule) {
        // The commits between the pin and the checkout instead of a text diff: first the
        // checkout's commit, then the two ranges (onSubmoduleRead).
        submoduleChange_ = change;
        diff_->clear();
        diffRunner_->run(QStringLiteral("submoduleHead"),
                         {zub::git::submoduleHeadCommand(root_, change.path)});
        return;
    }
    using Kind = zub::git::Change::Kind;
    if (change.kind == Kind::Added || change.kind == Kind::Untracked || status_.initial) {
        diffRunner_->cancel();
        GitRunner::Result empty;
        empty.ok = true;
        empty.out = {QByteArray()};
        onDiffRead(empty);
        return;
    }
    std::error_code error;
    const auto size = std::filesystem::file_size(root_ / pathFromUtf8(change.path), error);
    if (!error && size > maxDiffBytes) {
        diffRunner_->cancel();
        diff_->setPlainText(tr("Too large to compare here."));
        return;
    }
    // The committed text; the one on disk is read when it arrives.
    diffRunner_->run(QStringLiteral("diff"),
                     {zub::git::showCommand(root_, change.kind == Kind::Renamed && !change.oldPath.empty()
                                                       ? change.oldPath
                                                       : change.path)});
}

void GitPage::onSubmoduleRead(const GitRunner::Result& result) {
    const auto& change = submoduleChange_;
    const QString pinned = toQString(change.pinned.substr(0, 7));
    if (result.operation == QStringLiteral("submoduleHead")) {
        const QString head = utf8(result.out.empty() ? QByteArray() : result.out[0]);
        if (!result.ok || head.isEmpty()) {
            diff_->setPlainText(tr("The submodule %1 is not checked out.")
                                    .arg(toQString(change.path)));
            return;
        }
        submoduleHead_ = toStdString(head);
        diffRunner_->run(QStringLiteral("submoduleLog"),
                         {zub::git::submoduleLogCommand(root_, change.path, change.pinned,
                                                        submoduleHead_),
                          zub::git::submoduleLogCommand(root_, change.path, submoduleHead_,
                                                        change.pinned)},
                         true);
        return;
    }
    const QString ahead = result.out.size() > 0 ? utf8(result.out[0]) : QString();
    const QString behind = result.out.size() > 1 ? utf8(result.out[1]) : QString();
    const int forward = ahead.isEmpty() ? 0 : static_cast<int>(ahead.count(QLatin1Char('\n'))) + 1;
    const int back = behind.isEmpty() ? 0 : static_cast<int>(behind.count(QLatin1Char('\n'))) + 1;
    QString text = tr("%1: pinned at %2, checked out at %3.")
                       .arg(toQString(change.path), pinned,
                            toQString(submoduleHead_.substr(0, 7)));
    if (forward > 0)
        text += QStringLiteral("\n\n") +
                tr("Committing it moves the pin forward by %n commit(s):", nullptr, forward) +
                QStringLiteral("\n") + ahead;
    if (back > 0)
        text += QStringLiteral("\n\n") +
                tr("The checkout lacks %n commit(s) of the pinned one: committing it would move "
                   "the pin back (after a pull, update the submodule instead: git submodule "
                   "update).",
                   nullptr, back) +
                QStringLiteral("\n") + behind;
    if (forward == 0 && back == 0 && !result.ok)
        text += QStringLiteral("\n\n") +
                tr("Its commits could not be listed (the pinned commit is not in the "
                   "submodule's history here).");
    diff_->setPlainText(text);
}

void GitPage::onDiffRead(const GitRunner::Result& result) {
    if (result.operation.startsWith(QStringLiteral("submodule"))) {
        onSubmoduleRead(result);
        return;
    }
    const QTreeWidgetItem* item = changes_->currentItem();
    if (!item || item->data(0, pathRole).toString().isEmpty())
        return;
    const auto file = root_ / pathFromUtf8(toStdString(item->data(0, pathRole).toString()));
    std::string before = result.ok && !result.out.empty() ? toStd(result.out[0]) : std::string();
    std::string after;
    if (auto bytes = zub::readTextFile(file))
        after = std::move(*bytes);
    const auto binary = [](const std::string& text) {
        return text.find('\0') != std::string::npos;
    };
    if (binary(before) || binary(after)) {
        diff_->setPlainText(tr("A binary file: no text to compare."));
        return;
    }
    if (before.size() > maxDiffBytes || after.size() > maxDiffBytes) {
        diff_->setPlainText(tr("Too large to compare here."));
        return;
    }
    showTexts(diff_, std::move(before), std::move(after));
}

void GitPage::showCommitFiles() {
    historyFiles_->clear();
    historyDiff_->clear();
    const QTreeWidgetItem* item = history_->currentItem();
    if (!item)
        return;
    const int index = item->data(0, pathRole).toInt();
    if (index < 0 || static_cast<std::size_t>(index) >= commits_.size())
        return;
    for (const auto& path : commits_[static_cast<std::size_t>(index)].files) {
        const auto info = zub::git::classify(path);
        auto* file = new QListWidgetItem(
            info.isWishList ? tr("Wish list") : displayName(path, info), historyFiles_);
        file->setToolTip(toQString(path));
        file->setData(pathRole, toQString(path));
    }
    if (historyFiles_->count() > 0)
        historyFiles_->setCurrentRow(0);
}

void GitPage::showHistoryDiff() {
    const QTreeWidgetItem* commit = history_->currentItem();
    const QListWidgetItem* file = historyFiles_->currentItem();
    if (!commit || !file) {
        historyRunner_->cancel();
        historyDiff_->clear();
        return;
    }
    const int index = commit->data(0, pathRole).toInt();
    if (index < 0 || static_cast<std::size_t>(index) >= commits_.size())
        return;
    const std::string hash = commits_[static_cast<std::size_t>(index)].hash;
    const std::string path = toStdString(file->data(pathRole).toString());
    // Before and after the commit; either is missing for a file it added or deleted (and the
    // first commit has no parent).
    historyRunner_->run(QStringLiteral("history"),
                        {zub::git::showAtCommand(root_, hash + "^", path),
                         zub::git::showAtCommand(root_, hash, path)},
                        true);
}

void GitPage::onHistoryDiffRead(const GitRunner::Result& result) {
    if (result.out.size() != 2)
        return;
    std::string before = toStd(result.out[0]);
    std::string after = toStd(result.out[1]);
    if (before.find('\0') != std::string::npos || after.find('\0') != std::string::npos) {
        historyDiff_->setPlainText(tr("A binary file: no text to compare."));
        return;
    }
    if (before.size() > maxDiffBytes || after.size() > maxDiffBytes) {
        historyDiff_->setPlainText(tr("Too large to compare here."));
        return;
    }
    showTexts(historyDiff_, std::move(before), std::move(after));
}

void GitPage::showTexts(DiffView* view, std::string before, std::string after) {
    // git show gives the committed bytes; with core.autocrlf (Windows) the file on disk has CR LF
    // where the commit has LF: compared as they are, every line would differ.
    const auto hasCrLf = [](const std::string& text) {
        return text.find("\r\n") != std::string::npos;
    };
    if (hasCrLf(before) != hasCrLf(after)) {
        const auto toLf = [](std::string& text) {
            std::string out;
            out.reserve(text.size());
            for (std::size_t i = 0; i < text.size(); ++i)
                if (!(text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n'))
                    out += text[i];
            text = std::move(out);
        };
        toLf(before);
        toLf(after);
    }
    view->setTexts(before, after, tr("No changes in the text."));
}

QString GitPage::displayName(const std::string& path, const zub::git::Item& info) const {
    // A song by its title and artist, as everywhere in the app ("Our Last Summer – ABBA").
    if (info.group == zub::git::Group::Songs && path.ends_with(".tex") && hooks_.songTitle) {
        const auto [title, artist] = hooks_.songTitle(root_ / pathFromUtf8(path));
        if (!title.isEmpty())
            return artist.isEmpty() ? title : title + QStringLiteral(" – ") + artist;
    }
    return toQString(info.name);
}

bool GitPage::diverged() const {
    return statusKnown_ && status_.upstream && status_.ahead > 0 && status_.behind > 0;
}

// ---- Publish: identity, fetch, fast-forward, commit, push ----

void GitPage::startPublish(bool push) {
    if (busy() || !statusKnown_)
        return;
    if (!gittrust::isTrusted(root_)) { // something new since the last look
        refresh();
        return;
    }
    if (hooks_.unsavedCount && hooks_.unsavedCount() > 0) {
        updateState();
        return;
    }
    clearError();
    lastResult_.clear();
    toCommit_ = checkedChanges();
    commitMessage_ = message_->text().trimmed();
    if (!toCommit_.empty() && commitMessage_.isEmpty())
        return;
    pushing_ = push && hasRemote_;
    if (toCommit_.empty() && !pushing_)
        return;
    publishRoot_ = root_;
    runStage(toCommit_.empty() ? (status_.upstream ? Stage::Fetch : Stage::Push)
                               : Stage::Identity);
}

void GitPage::runStage(Stage stage) {
    std::vector<zub::converter::Command> steps;
    QString name;
    switch (stage) {
    case Stage::Identity:
        name = QStringLiteral("identity");
        steps = {zub::git::configGetCommand(root_, "user.name"),
                 zub::git::configGetCommand(root_, "user.email")};
        actionRunner_->run(name, std::move(steps), true); // an unset key fails
        updateState();
        return;
    case Stage::Fetch:
        name = QStringLiteral("fetch");
        steps = {zub::git::fetchCommand(root_), zub::git::statusCommand(root_)};
        break;
    case Stage::FastForward:
        name = QStringLiteral("fastForward");
        steps = {zub::git::mergeFastForwardCommand(root_)};
        break;
    case Stage::Commit: {
        name = QStringLiteral("commit");
        // `git add` only for files that exist (new ones must be added); `git commit -- <paths>`
        // takes the changes and removals of tracked files itself, also a staged rename's old
        // name (which `git add` would refuse: it is neither in the index nor on disk).
        std::vector<std::string> add;
        std::vector<std::string> paths;
        for (const auto& change : toCommit_) {
            paths.push_back(change.path);
            if (!change.oldPath.empty())
                paths.push_back(change.oldPath);
            std::error_code error;
            if (std::filesystem::exists(root_ / pathFromUtf8(change.path), error))
                add.push_back(change.path);
        }
        if (!add.empty())
            steps.push_back(zub::git::addCommand(root_, add));
        steps.push_back(zub::git::commitCommand(root_, toStdString(commitMessage_), paths));
        break;
    }
    case Stage::Push:
        name = QStringLiteral("push");
        steps = {zub::git::pushCommand(root_, status_.upstream.has_value())};
        break;
    }
    actionRunner_->run(name, std::move(steps));
    updateState();
}

void GitPage::askIdentity(const QString& knownName, const QString& knownEmail) {
    // Who commits: asked once, written into the library's own git config. Not from inside the
    // runner's signal: the dialog's event loop must not run on top of a finishing process.
    if (root_ != publishRoot_) {
        askingIdentity_ = false;
        finishAction({});
        return;
    }
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("gitIdentityDialog"));
    dialog.setWindowTitle(tr("Who Is Committing"));
    auto* name = new QLineEdit(knownName, &dialog);
    name->setObjectName(QStringLiteral("gitIdentityName"));
    auto* email = new QLineEdit(knownEmail, &dialog);
    email->setObjectName(QStringLiteral("gitIdentityEmail"));
    auto* form = new QFormLayout(&dialog);
    form->addRow(tr("&Name:"), name);
    form->addRow(tr("&Email:"), email);
    auto* note = new QLabel(tr("Shown with your commits."), &dialog);
    note->setEnabled(false);
    form->addRow(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    const auto valid = [&] {
        buttons->button(QDialogButtonBox::Ok)
            ->setEnabled(!name->text().trimmed().isEmpty() &&
                         email->text().contains(QLatin1Char('@')));
    };
    connect(name, &QLineEdit::textChanged, &dialog, valid);
    connect(email, &QLineEdit::textChanged, &dialog, valid);
    valid();
    const bool accepted = dialog.exec() == QDialog::Accepted;
    askingIdentity_ = false;
    if (!accepted || root_ != publishRoot_) { // the library may have changed meanwhile
        finishAction({});
        return;
    }
    actionRunner_->run(
        QStringLiteral("setIdentity"),
        {zub::git::configSetCommand(root_, "user.name", toStdString(name->text().trimmed())),
         zub::git::configSetCommand(root_, "user.email", toStdString(email->text().trimmed()))});
    updateState();
}

void GitPage::takeRemoteState(const QByteArray& porcelain) {
    // Only where the branch stands against the server: the list of files stays the one shown
    // (its rows index into status_.changes) until the next refresh.
    const auto fresh = zub::git::parseStatus(toStd(porcelain));
    status_.upstream = fresh.upstream;
    status_.ahead = fresh.ahead;
    status_.behind = fresh.behind;
}

void GitPage::onAction(const GitRunner::Result& result) {
    const QString& op = result.operation;
    const bool pullOp = op == QStringLiteral("pullFetch") || op == QStringLiteral("pullMerge");
    if (!pullOp && op != QStringLiteral("remote") && root_ != publishRoot_) {
        finishAction({});
        return;
    }
    if (op == QStringLiteral("identity")) {
        const QString name = result.out.size() > 0 ? utf8(result.out[0]) : QString();
        const QString email = result.out.size() > 1 ? utf8(result.out[1]) : QString();
        if (!name.isEmpty() && !email.isEmpty()) {
            runStage(pushing_ && status_.upstream ? Stage::Fetch : Stage::Commit);
            return;
        }
        askingIdentity_ = true;
        QMetaObject::invokeMethod(
            this, [this, name, email] { askIdentity(name, email); }, Qt::QueuedConnection);
        return;
    }
    if (op == QStringLiteral("setIdentity")) {
        if (!result.ok) {
            showError(tr("Your name could not be saved in the library's git settings."),
                      result.error);
            finishAction({});
            return;
        }
        runStage(pushing_ && status_.upstream ? Stage::Fetch : Stage::Commit);
        return;
    }
    if (op == QStringLiteral("fetch") || op == QStringLiteral("pullFetch")) {
        if (!result.ok) {
            showError(pullText(zub::git::pullProblem(toStd(result.error))), result.error);
            finishAction({});
            return;
        }
        if (result.out.size() > 1)
            takeRemoteState(result.out[1]);
        if (status_.behind > 0 && status_.ahead > 0) {
            showError(tr("Both you and the server have new commits: join them in a git tool."));
            finishAction({});
            return;
        }
        if (op == QStringLiteral("pullFetch")) {
            if (status_.behind == 0) {
                finishAction(tr("Already up to date"));
                return;
            }
            actionRunner_->run(QStringLiteral("pullMerge"),
                               {zub::git::mergeFastForwardCommand(root_)});
            updateState();
            return;
        }
        if (status_.behind > 0) {
            runStage(Stage::FastForward);
            return;
        }
        runStage(toCommit_.empty() ? Stage::Push : Stage::Commit);
        return;
    }
    if (op == QStringLiteral("fastForward") || op == QStringLiteral("pullMerge")) {
        if (!result.ok) {
            showError(pullText(zub::git::pullProblem(toStd(result.error))), result.error);
            finishAction({});
            return;
        }
        status_.behind = 0;
        if (hooks_.libraryChanged)
            hooks_.libraryChanged();
        if (op == QStringLiteral("pullMerge")) {
            finishAction(tr("Pulled"));
            return;
        }
        runStage(toCommit_.empty() ? Stage::Push : Stage::Commit);
        return;
    }
    if (op == QStringLiteral("commit")) {
        if (!result.ok) {
            showError(tr("The commit failed."), result.error);
            finishAction({});
            return;
        }
        if (hooks_.committed)
            hooks_.committed();
        choices_.clear();
        messageEdited_ = false;
        message_->clear();
        if (pushing_) {
            runStage(Stage::Push);
            return;
        }
        finishAction(tr("Committed"));
        return;
    }
    if (op == QStringLiteral("push")) {
        if (!result.ok) {
            const auto problem = zub::git::pushProblem(toStd(result.error));
            showError(problem == zub::git::PushProblem::Rejected
                          ? tr("The server has commits you don't have: pull first.")
                      : problem == zub::git::PushProblem::Login
                          ? tr("No access to the server: set up an SSH key or a git credential "
                               "helper.")
                      : problem == zub::git::PushProblem::Unreachable
                          ? tr("Could not reach the server.")
                          : tr("The push failed."),
                      result.error);
            finishAction({});
            return;
        }
        finishAction(tr("Pushed"));
        return;
    }
    if (op == QStringLiteral("remote")) {
        if (!result.ok)
            showError(tr("The server could not be set."), result.error);
        finishAction({});
        return;
    }
}

QString GitPage::pullText(zub::git::PullProblem problem) {
    using P = zub::git::PullProblem;
    switch (problem) {
    case P::Diverged:
        return tr("Both you and the server have new commits: join them in a git tool.");
    case P::LocalChanges:
        return tr("The server has changes to files you have edited here: join them in a git tool.");
    case P::Login:
        return tr("No access to the server: set up an SSH key or a git credential helper.");
    case P::Unreachable:
        return tr("Could not reach the server.");
    case P::None:
    case P::Other:
        break;
    }
    return tr("The pull failed.");
}

void GitPage::finishAction(const QString& message) {
    pushing_ = false;
    toCommit_.clear();
    lastResult_ = message; // shown in the status row until the next action
    updateState();
    refresh();
}

void GitPage::download() {
    if (busy() || !status_.upstream)
        return;
    if (!gittrust::isTrusted(root_)) {
        refresh();
        return;
    }
    if (hooks_.unsavedCount && hooks_.unsavedCount() > 0) {
        updateState();
        return;
    }
    clearError();
    lastResult_.clear();
    // Fetch (can be cancelled), then fast-forward (cannot: a killed merge leaves files half
    // updated).
    actionRunner_->run(QStringLiteral("pullFetch"),
                       {zub::git::fetchCommand(root_), zub::git::statusCommand(root_)});
    updateState();
}

void GitPage::setServer() {
    bool ok = false;
    const QString url =
        QInputDialog::getText(this, tr("Set Server"), tr("Server address:"), QLineEdit::Normal,
                              {}, &ok)
            .trimmed();
    if (!ok || url.isEmpty() || busy())
        return;
    clearError();
    lastResult_.clear();
    actionRunner_->run(QStringLiteral("remote"),
                       {zub::git::addRemoteCommand(root_, toStdString(url))});
    updateState();
}

void GitPage::showError(const QString& text, const QByteArray& details) {
    errorText_->setText(text);
    const QString detailText = QString::fromUtf8(details).trimmed();
    errorDetails_->setPlainText(detailText);
    errorDetailsButton_->setVisible(!detailText.isEmpty());
    errorDetailsButton_->setChecked(false);
    errorBar_->show();
}

void GitPage::updateErrorShade() {
    // A warm bar on a light palette, a dark brown one on a dark palette.
    QPalette warn = QApplication::palette();
    warn.setColor(QPalette::Window, warn.color(QPalette::Window).lightness() > 128
                                        ? QColor(255, 236, 214)
                                        : QColor(90, 55, 30));
    errorBar_->setPalette(warn);
}

void GitPage::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::ApplicationPaletteChange ||
        event->type() == QEvent::PaletteChange) // light or dark switched
        updateErrorShade();
}

void GitPage::clearError() {
    errorBar_->hide();
    errorText_->clear();
    errorDetails_->clear();
}
