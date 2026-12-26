#include "MainWindow.hpp"

#include "AddToBooksDialog.hpp"
#include "BookAdder.hpp"
#include "BuildFiles.hpp"
#include "ConverterVersion.hpp"
#include "DesktopIntegration.hpp"
#include "DiffView.hpp"
#include "EditorFont.hpp"
#include "ExternalTools.hpp"
#include "FindBar.hpp"
#include "GoToSongDialog.hpp"
#include "HomeData.hpp"
#include "HomePage.hpp"
#include "ImportDialog.hpp"
#include "KeyTips.hpp"
#include "LabelFilterBox.hpp"
#include "LabelsDialog.hpp"
#include "LibraryDialog.hpp"
#include "NewSongDialog.hpp"
#include "PreviewPane.hpp"
#include "GitPage.hpp"
#include "GitProcess.hpp"
#include "GitRunner.hpp"
#include "GitTrust.hpp"
#include "Appearance.hpp"
#include "PathLabel.hpp"
#include "PreviewRunner.hpp"
#include "ScoreTabs.hpp"
#include "SettingsDialog.hpp"
#include "ShortcutsDialog.hpp"
#include "SongActions.hpp"
#include "SongDatesRunner.hpp"
#include "SongEditor.hpp"
#include "SongFilterProxy.hpp"
#include "SongListPage.hpp"
#include "SongTableModel.hpp"
#include "SongbookCheck.hpp"
#include "SongbookExporter.hpp"
#include "SongbookSorter.hpp"
#include "SongbooksPage.hpp"
#include "SoundTools.hpp"
#include "WelcomePage.hpp"
#include "convert.hpp"

#include <KSyntaxHighlighting/Repository>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHeaderView>
#include <QIcon>
#include <QInputDialog>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLockFile>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QThreadPool>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <array>
#include <functional>
#include <set>
#include <system_error>
#include <utility>
#include <zub/core/bookfile.hpp>
#include <zub/core/fretboard.hpp>
#include <zub/core/songfiles.hpp>
#include <zub/core/textfile.hpp>
#include <zub/core/latex.hpp>
#include <zub/core/library.hpp>
#include <zub/core/linediff.hpp>
#include <zub/core/midi.hpp>
#include <zub/core/package.hpp>
#include <zub/core/preview.hpp>
#include <zub/core/safety.hpp>
#include <zub/core/score.hpp>
#include <zub/core/scoreregion.hpp>
#include <zub/core/song.hpp>
#include <zub/core/songbook.hpp>
#include <zub/core/songcheck.hpp>
#include <zub/core/songedit.hpp>
#include <zub/core/songheader.hpp>
#include <zub/core/songimport.hpp>
#include <zub/core/songsuggest.hpp>
#include <zub/core/songtags.hpp>
#include <zub/core/songtidy.hpp>
#include <zub/core/songtodo.hpp>
#include <zub/core/textfile.hpp>

namespace {

const auto songbookPathKey = QStringLiteral("songbook/path");
const auto previewClassKey = QStringLiteral("preview/class");
// Was: the converter chosen in Settings or the import dialog (removed 2026-11-24; ZUB_CONVERTER).
const auto oldConverterKey = QStringLiteral("converter/path");
const auto geometryKey = QStringLiteral("window/geometry");
const auto languageKey = QStringLiteral("ui/language");
const auto soundfontKey = QStringLiteral("playback/soundfont"); // read by findSoundTools
const auto songSplitterKey = QStringLiteral("window/songSplitter");
const auto showPreviewKey = QStringLiteral("window/showPreview");
const auto showGitPageKey = QStringLiteral("git/showPage");

} // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent), repository_(&sharedRepository()) {
    listTitle_ = QApplication::applicationDisplayName() + QLatin1Char(' ') +
                 QApplication::applicationVersion();
    setWindowTitle(listTitle_);
    resize(1200, 800);

    createCentralWidget();
    createMenus();
    createSongToolBar();
    updateSongActions();

    // Back like in a browser: the mouse's back button (seen before any child widget handles
    // the press) and Alt+Left.
    qApp->installEventFilter(this);
    // Alt+Left is Back on the list and the Songbooks page only: on the song page it moves a
    // chord (Edit menu), and a key that closes the song while typing would be a trap anyway.
    auto* back = new QAction(this);
    back->setShortcut(QKeySequence::Back);
    connect(back, &QAction::triggered, this, &MainWindow::goBack);
    addAction(back);
    const auto updateBack = [this, back] {
        back->setEnabled(pages_->currentWidget() != songPage_);
    };
    connect(pages_, &QStackedWidget::currentChanged, this, updateBack);
    updateBack();

    // Labels rather than showMessage(): a temporary message is cleared by menu hover.
    countLabel_ = new QLabel(this);
    statusBar()->addWidget(countLabel_);
    // Files of the library that could not be read: a click lists them.
    issuesLabel_ = new QToolButton(this);
    issuesLabel_->setAutoRaise(true);
    issuesLabel_->hide();
    connect(issuesLabel_, &QToolButton::clicked, this, [this] {
        QMessageBox box(
            QMessageBox::Warning, tr("Files with issues"),
            tr("%n file(s) of the song library could not be read as songs.", nullptr, issueCount_),
            QMessageBox::Close, this);
        box.setDetailedText(issuesLabel_->toolTip());
        box.exec();
    });
    statusBar()->addPermanentWidget(issuesLabel_);
    updateStatus();

    // A converter remembered by older versions is no longer used: forget it.
    QSettings{}.remove(oldConverterKey);

    // Window size and pane widths as the user left them.
    const QSettings settings;
    restoreGeometry(settings.value(geometryKey).toByteArray());
    // Fixed sizes from the start: without them the splitter re-divides by size hints whenever a
    // pane's content changes (the score tab's fretboard hidden).
    if (!songSplitter_->restoreState(settings.value(songSplitterKey).toByteArray()))
        songSplitter_->setSizes({600, 600});

    // The first answers of `chords_converter --version` and (on Windows) of the Python probes
    // take seconds; asked now on a worker thread, Import and Check Songs find them ready.
    // The Edit menu's song actions work on the song page only (updateSongActions).
    connect(pages_, &QStackedWidget::currentChanged, this, &MainWindow::updateSongActions);
    updateSongActions();
    keytips::apply(this); // every action's key in its tooltip

    // Quitting meanwhile skips what has not begun (the app waits for the task at exit).
    QThreadPool::globalInstance()->start([converter = findConverter(), windowGone = windowGone_] {
        (void)externaltools::python();
        if (!converter.empty() && !windowGone->load())
            (void)converterVersion(converter);
    });
}

KSyntaxHighlighting::Repository& MainWindow::sharedRepository() {
    // Created once and never destroyed: a highlighter must never outlive its repository
    // ("Repository got deleted while a highlighter is still active"), and editors can be deleted
    // late (deleteLater) or after the window's members. KSyntaxHighlighting recommends one
    // repository per application.
    static auto* repository = new KSyntaxHighlighting::Repository();
    return *repository;
}

MainWindow::~MainWindow() {
    windowGone_->store(true);
    songActions_->shutdown();
    // Members are destroyed before QWidget deletes the children, so without this the editors
    // (and its highlighter) would outlive repository_. Disconnect first: no signal may reach
    // a half-destroyed window.
    scores_->shutdown();
    if (editor_) {
        disconnect(editor_, nullptr, this, nullptr);
        disconnect(editor_->textEdit(), nullptr, this, nullptr);
        delete editor_;
        editor_ = nullptr;
    }
    // The helpers are children and outlive the members (repository_, approvedConstructs_): no
    // signal of theirs may reach this half-destroyed window.
    disconnect(scores_, nullptr, this, nullptr);
    disconnect(songActions_, nullptr, this, nullptr);
    disconnect(songbookCheck_, nullptr, this, nullptr);
    songDates_->cancel();
    disconnect(songDates_, nullptr, this, nullptr);
}

void MainWindow::createMenus() {
    QMenu* file = menuBar()->addMenu(tr("&File"));

    // Ctrl+O opens a song (daily); the library is switched rarely.
    QAction* goToSong = file->addAction(tr("&Go to Song…"));
    goToSong->setShortcut(QKeySequence::Open);
    goToSong->setToolTip(tr("Open a song by typing a part of its title or artist"));
    connect(goToSong, &QAction::triggered, this, &MainWindow::goToSong);

    QAction* open = file->addAction(tr("&Open Song Library…"));
    open->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+O")));
    connect(open, &QAction::triggered, this, &MainWindow::chooseSongbookFolder);

    QAction* reload = file->addAction(tr("&Reload"));
    // F5 everywhere: QKeySequence::Refresh is Ctrl+R on some desktops, the previews' Rebuild.
    reload->setShortcut(QKeySequence(Qt::Key_F5));
    connect(reload, &QAction::triggered, this, &MainWindow::reloadSongbook);

    file->addSeparator();
    saveAction_ = file->addAction(tr("&Save Song"));
    saveAction_->setShortcut(QKeySequence::Save);
    saveAction_->setIcon(QIcon::fromTheme(QStringLiteral("document-save")));
    connect(saveAction_, &QAction::triggered, this, &MainWindow::saveCurrent);

    closeSongAction_ = file->addAction(tr("&Close Song"));
    closeSongAction_->setShortcut(QKeySequence::Close);
    closeSongAction_->setIcon(
        QIcon::fromTheme(QStringLiteral("tab-close"))); // a plain ✕, not a red one
    closeSongAction_->setToolTip(tr("Close the song"));
    connect(closeSongAction_, &QAction::triggered, this, &MainWindow::closeSong);

    QAction* newSongAction =
        file->addAction(QIcon::fromTheme(QStringLiteral("document-new")), tr("&New Song…"));
    newSongAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+N")));
    newSongAction->setToolTip(tr("Start a song by hand: title, artist and language, then an empty "
                                 "verse"));
    connect(newSongAction, &QAction::triggered, this, &MainWindow::newSong);

    QAction* import =
        file->addAction(QIcon::fromTheme(QStringLiteral("document-import")), tr("&Import Song…"));
    import->setShortcut(QKeySequence(QStringLiteral("Ctrl+I")));
    import->setToolTip(tr("Convert a song from a chords website or a saved page"));
    connect(import, &QAction::triggered, this, &MainWindow::importSong);

    file->addSeparator();
    QAction* settings =
        file->addAction(QIcon::fromTheme(QStringLiteral("configure")), tr("Se&ttings…"));
    settings->setShortcut(appkeys::settings());
    connect(settings, &QAction::triggered, this, &MainWindow::openSettings);
    file->addSeparator();
    QAction* quit = file->addAction(tr("&Quit"));
    quit->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Q)); // ::Quit is empty on some desktops
    connect(quit, &QAction::triggered, this, &QWidget::close);

    createEditMenu();
    // Filled by createSongToolBar: the song toolbar's actions with their keys.
    songMenu_ = menuBar()->addMenu(tr("S&ong"));

    QMenu* library = menuBar()->addMenu(tr("Li&brary", "menu: the song library"));
    QAction* scan =
        library->addAction(QIcon::fromTheme(QStringLiteral("edit-find")), tr("&Scan Songs…"));
    scan->setToolTip(tr("Scan every song (or the ones shown) for what Tidy, Find Mistakes or "
                        "Make Smaller would change, keys, metadata; you decide song by song"));
    connect(scan, &QAction::triggered, this, [this] { songbookCheck_->start(); });
    QAction* newBook =
        new QAction(QIcon::fromTheme(QStringLiteral("document-new")), tr("New Song&book…"), this);
    newBook->setToolTip(tr("Make a new songbook on the Songbooks page"));
    connect(newBook, &QAction::triggered, this, [this] {
        showView(ActivityBar::View::Songbooks);
        if (pages_->currentWidget() == songbooksPage_)
            songbooksPage_->newSongbook();
    });
    open->setIcon(QIcon::fromTheme(QStringLiteral("document-open")));
    library->addAction(newBook);
    // The Git page's actions (a git library only). From another page they show the Git page
    // first: what would be committed is seen before anything is.
    gitMenuActions_.push_back(library->addSeparator());
    const auto gitAction = [this, library](const QString& text, auto pageAction) {
        QAction* action = library->addAction(text);
        connect(action, &QAction::triggered, this, [this, pageAction] {
            if (pages_->currentWidget() != gitPage_) {
                showView(ActivityBar::View::Git);
                return;
            }
            if (QAction* target = (gitPage_->*pageAction)(); target->isEnabled())
                target->trigger();
        });
        gitMenuActions_.push_back(action);
    };
    gitAction(tr("Pu&ll", "git"), &GitPage::downloadAction);
    gitAction(tr("Commit and &Push", "git"), &GitPage::publishAction);
    gitAction(tr("&Commit", "git"), &GitPage::commitOnlyAction);
    for (QAction* action : gitMenuActions_)
        action->setVisible(false);
    // Home's row: the actions on songs only (New Songbook is on the Songbooks page, the library
    // is switched from the File menu).
    for (QAction* action : {import, newSongAction, scan})
        homePage_->addQuickAction(action);
    // The Songs view's heading has the same actions as buttons.
    listPage_->addHeaderAction(newSongAction);
    listPage_->addHeaderAction(import); // the scan is an occasional check: Songs menu only

    // View: the activity bar's views from the keyboard.
    QMenu* view = menuBar()->addMenu(tr("&View"));
    const auto addView = [this, view](const QString& text, const QList<QKeySequence>& keys,
                                      ActivityBar::View target) {
        QAction* action = view->addAction(text);
        action->setShortcuts(keys);
        connect(action, &QAction::triggered, this, [this, target] { showView(target); });
        return action;
    };
    addView(tr("&Home"), {appkeys::home()}, ActivityBar::View::Home);
    addView(tr("&Songs"), {appkeys::songs()}, ActivityBar::View::Songs);
    songViewAction_ = addView(tr("Song &Editor"), {appkeys::songEditor()}, ActivityBar::View::Song);
    addView(tr("Song&books"), {appkeys::songbooks(), QKeySequence(QStringLiteral("Ctrl+B"))},
            ActivityBar::View::Songbooks);
    gitViewAction_ = addView(tr("&Git"), {appkeys::git()}, ActivityBar::View::Git);
    gitViewAction_->setVisible(false);
    view->addSeparator();
    // The editors' text size (songs, scores, the songbook's LaTeX, Changes).
    const auto textSize = [this, view](const QString& text, QKeySequence::StandardKey key,
                                       int change) {
        QAction* action = view->addAction(text);
        action->setShortcut(key);
        connect(action, &QAction::triggered, this, [this, change] {
            editorfont::setSizeStep(change == 0 ? 0 : editorfont::sizeStep() + change, this);
        });
    };
    // Ctrl+R: the preview in view: the song's PDF, the score's on a score tab, the songbook's
    // on the Songbooks page.
    rebuildPreviewAction_ = view->addAction(tr("&Rebuild Preview"));
    rebuildPreviewAction_->setShortcut(appkeys::rebuildPreview());
    connect(rebuildPreviewAction_, &QAction::triggered, this, [this] {
        if (pages_->currentWidget() == songbooksPage_)
            songbooksPage_->buildPreview();
        else if (!onSongPage() || !editor_)
            return;
        else if (onSongTab())
            requestPreview(true);
        else
            scores_->rebuildAction()->trigger();
    });
    view->addSeparator();
    textSize(tr("&Bigger Text"), QKeySequence::ZoomIn, +1);
    textSize(tr("S&maller Text"), QKeySequence::ZoomOut, -1);
    QAction* normalSize = view->addAction(tr("&Normal Text Size"));
    normalSize->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_0));
    connect(normalSize, &QAction::triggered, this, [this] { editorfont::setSizeStep(0, this); });
    view->addSeparator();
    // The song's PDF preview: hidden, the editor has the whole width.
    QAction* showPreview = view->addAction(tr("Show &Preview"));
    showPreview->setCheckable(true);
    showPreview->setShortcut(QKeySequence(Qt::Key_F9));
    showPreview->setChecked(QSettings{}.value(showPreviewKey, true).toBool());
    previewStack_->setVisible(showPreview->isChecked());
    connect(showPreview, &QAction::toggled, this, [this](bool shown) {
        previewStack_->setVisible(shown);
        if (shown)
            QSettings{}.remove(showPreviewKey);
        else
            QSettings{}.setValue(showPreviewKey, false);
    });
    view->addAction(scores_->fretboardAction()); // the score tabs' input panel
    QAction* fullScreen = view->addAction(tr("&Full Screen"));
    fullScreen->setCheckable(true);
    fullScreen->setShortcut(QKeySequence::FullScreen);
    connect(fullScreen, &QAction::toggled, this, [this](bool on) {
        setWindowState(on ? windowState() | Qt::WindowFullScreen
                          : windowState() & ~Qt::WindowFullScreen);
    });

    QMenu* help = menuBar()->addMenu(tr("&Help"));
    QAction* keys = help->addAction(tr("&Keyboard Shortcuts"));
    keys->setShortcut(QKeySequence::HelpContents);
    connect(keys, &QAction::triggered, this, &MainWindow::showKeyboardShortcuts);
    help->addSeparator();
    connect(help->addAction(tr("&About Zpěvníkář")), &QAction::triggered, this,
            &MainWindow::showAbout);
}

void MainWindow::createCentralWidget() {
    model_ = new SongTableModel(this);
    proxy_ = new SongFilterProxy(this);
    proxy_->setSourceModel(model_);

    pages_ = new QStackedWidget(this);

    listPage_ = new SongListPage(model_, proxy_, pages_);
    connect(listPage_, &SongListPage::songActivated, this, &MainWindow::openSong);
    connect(listPage_, &SongListPage::favouriteClicked, this, &MainWindow::toggleFavourite);
    connect(listPage_, &SongListPage::contextMenuRequested, this, &MainWindow::showTableMenu);
    // F2 and Delete on the list (only while it has the focus): the selected songs.
    listMoveAction_ = new QAction(tr("&Move Song…"), listPage_->table());
    listMoveAction_->setShortcut(QKeySequence(Qt::Key_F2));
    listMoveAction_->setShortcutContext(Qt::WidgetShortcut);
    connect(listMoveAction_, &QAction::triggered, this, [this] {
        if (const auto paths = selectedSongPaths(); paths.size() == 1)
            moveSong(paths.front());
    });
    listDeleteAction_ = new QAction(QIcon::fromTheme(QStringLiteral("edit-delete")),
                                    tr("&Delete Song…"), listPage_->table());
    listDeleteAction_->setShortcut(QKeySequence(QKeySequence::Delete));
    listDeleteAction_->setShortcutContext(Qt::WidgetShortcut);
    connect(listDeleteAction_, &QAction::triggered, this, [this] {
        const QModelIndex current = listPage_->table()->currentIndex();
        const int row = current.row();
        if (deleteSongs(selectedSongPaths()) && row >= 0) {
            // The list stays where it was: the next song selected.
            const int next = std::min(row, proxy_->rowCount() - 1);
            if (next >= 0)
                listPage_->table()->selectRow(next);
        }
    });
    listPage_->table()->addAction(listMoveAction_);
    listPage_->table()->addAction(listDeleteAction_);
    // Favourite and Labels… (Ctrl+D, Ctrl+L) take the selected songs on the list.
    connect(listPage_->table()->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            [this] {
                if (pages_->currentWidget() == listPage_)
                    updateLabelActions();
            });

    createPreview();

    songPage_ = new QWidget(pages_);
    auto* songLayout = new QVBoxLayout(songPage_);
    songLayout->setContentsMargins(0, 0, 0, 0);
    songLayout->setSpacing(0);
    // The editor goes in at index 0 of editorArea_ when a song opens (createSongToolBar adds
    // the toolbar).
    songSplitter_ = new QSplitter(Qt::Horizontal, songPage_);
    auto* editorHost = new QWidget(songSplitter_);
    auto* hostLayout = new QVBoxLayout(editorHost);
    hostLayout->setContentsMargins(0, 0, 0, 0);
    hostLayout->setSpacing(0);
    // Tab "Song": the editor (or the Changes view) and the Tidy list. A score of the song gets a
    // tab of its own, after it.
    tabs_ = new QTabWidget(editorHost);
    tabs_->setDocumentMode(true);
    tabs_->tabBar()->setAutoHide(true); // no tab bar for a song without scores
    auto* songTab = new QWidget(tabs_);
    auto* songTabLayout = new QVBoxLayout(songTab);
    songTabLayout->setContentsMargins(0, 0, 0, 0);
    songTabLayout->setSpacing(0);
    editorArea_ = new QStackedWidget(songTab);
    diffView_ = new DiffView(editorArea_);
    editorArea_->addWidget(diffView_);
    songTabLayout->addWidget(editorArea_, 1);
    tabs_->addTab(songTab, tr("Song"));
    hostLayout->addWidget(tabs_, 1);

    tidyPanel_ = new QWidget(songTab);
    auto* tidyLayout = new QVBoxLayout(tidyPanel_);
    tidyLayout->setContentsMargins(4, 2, 4, 2);
    tidyLayout->setSpacing(2);
    auto* tidyHeader = new QHBoxLayout;
    tidyTitle_ = new QLabel(tr("Tidy changed:"), tidyPanel_);
    tidyHeader->addWidget(tidyTitle_, 1);
    auto* tidyClose = new QToolButton(tidyPanel_);
    tidyClose->setText(QStringLiteral("×"));
    tidyClose->setAutoRaise(true);
    tidyClose->setToolTip(tr("Hide this list"));
    tidyHeader->addWidget(tidyClose);
    tidyLayout->addLayout(tidyHeader);
    tidyList_ = new QListWidget(tidyPanel_);
    tidyList_->setMaximumHeight(130);
    tidyLayout->addWidget(tidyList_);
    tidyPanel_->hide();
    songTabLayout->addWidget(tidyPanel_);
    connect(tidyClose, &QToolButton::clicked, this, &MainWindow::clearTidyChanges);
    connect(tidyList_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        if (const int line = item->data(Qt::UserRole).toInt(); line > 0)
            jumpToLine(line);
    });

    previewStack_ = new QStackedWidget(songSplitter_);
    previewStack_->addWidget(preview_);

    SongActions::Hooks actionHooks;
    actionHooks.findConverter = [this] { return findConverter(); };
    actionHooks.approveBuild = [this](SongEditor* editor, const std::string& content, bool askUser,
                                      const QString& yesText, const QString& noText) {
        return approveBuild(editor, content, askUser, nullptr, yesText, noText);
    };
    actionHooks.documentClass = [this] { return toStdString(preview_->documentClass()); };
    actionHooks.noPackageText = [this] { return noPackageText(); };
    songActions_ = new SongActions(this, std::move(actionHooks));
    SongbookCheck::Hooks checkHooks;
    checkHooks.findConverter = [this] { return findConverter(); };
    checkHooks.documentClass = [this] { return toStdString(preview_->documentClass()); };
    checkHooks.noPackageText = [this] { return noPackageText(); };
    checkHooks.openSong = [this] { return editor_; };
    checkHooks.unsavedEdits = [this] { return anyModified(); }; // "Unsaved edits are not scanned."
    songDates_ = new SongDatesRunner(this);
    connect(songDates_, &SongDatesRunner::datesReady, this,
            [this](const std::filesystem::path& root, const auto& dates) {
                if (root == songbookRoot_)
                    model_->setDates(root, dates);
            });
    // No git, or no repository there: no dates, and nothing to tell the user (the Recently added
    // choices stay disabled).
    connect(songDates_, &SongDatesRunner::failed, this, [this](const std::filesystem::path& root) {
        if (root == songbookRoot_)
            model_->clearDates();
    });
    songbookCheck_ =
        new SongbookCheck(this, model_, proxy_, listPage_, songActions_, std::move(checkHooks));
    // The results are in the song list: shown there (filtered), unless a song is being edited.
    connect(songbookCheck_, &SongbookCheck::finished, this, [this](int found, bool cancelled) {
        if (found > 0) {
            if (pages_->currentWidget() != songPage_)
                showView(ActivityBar::View::Songs);
        } else if (!cancelled) {
            QMessageBox::information(this, tr("Scan Songs"),
                                     tr("No song with possible changes was found."));
        }
    });
    connect(
        songbookCheck_, &SongbookCheck::statusMessage, this,
        [this](const QString& text, int timeoutMs) { statusBar()->showMessage(text, timeoutMs); });
    connect(
        songActions_, &SongActions::statusMessage, this,
        [this](const QString& text, int timeoutMs) { statusBar()->showMessage(text, timeoutMs); });
    connect(songActions_, &SongActions::statusCleared, this,
            [this] { statusBar()->clearMessage(); });
    connect(songActions_, &SongActions::songTextReplaceRequested, this,
            [this](const std::string& text) { replaceSongText(text); });
    connect(songActions_, &SongActions::previewRequested, this, [this] { requestPreview(); });
    connect(songActions_, &SongActions::lineRequested, this, &MainWindow::jumpToLine);
    connect(songActions_, &SongActions::stateChanged, this, &MainWindow::updateSongActions);
    connect(songActions_, &SongActions::changesListed, this,
            [this](const QString& title, const std::vector<std::pair<int, QString>>& changes) {
                tidyTitle_->setText(title);
                tidyList_->clear();
                for (const auto& [line, text] : changes) {
                    auto* item = new QListWidgetItem(text, tidyList_);
                    item->setData(Qt::UserRole, line);
                }
                tidyPanel_->setVisible(!changes.empty());
            });

    ScoreTabs::Hooks hooks;
    hooks.confirmClose = [this](SongEditor* editor) { return confirmClose(editor); };
    hooks.approveScoreRisks = [this](const std::filesystem::path& key,
                                     std::vector<std::string> risks, bool askUser,
                                     QString* unapproved) {
        return approveRisks({{key, {}, std::move(risks)}}, askUser, unapproved, {}, {}, true);
    };
    hooks.inputNameOf = [this](const SongEditor* editor) { return inputNameOf(editor); };
    scores_ = new ScoreTabs(tabs_, previewStack_, preview_, *repository_, scoreDirs_,
                            std::move(hooks), this);
    connect(scores_, &ScoreTabs::statusMessage, this, [this](const QString& text, int timeoutMs) {
        statusBar()->showMessage(text, timeoutMs);
    });
    connect(scores_, &ScoreTabs::songTextReplaceRequested, this,
            [this](const std::string& text) { replaceSongText(text); });
    connect(scores_, &ScoreTabs::songPdfRequested, this, [this] { requestPreview(); });
    connect(scores_, &ScoreTabs::actionsChanged, this, &MainWindow::updateSongActions);
    connect(songActions_, &SongActions::scoreTidyRequested, scores_, &ScoreTabs::tidyScore);
    connect(scores_, &ScoreTabs::windowTitleChanged, this, &MainWindow::updateWindowTitle);
    connect(scores_, &ScoreTabs::editStateChanged, this, &MainWindow::updateEditState);
    connect(scores_, &ScoreTabs::scoreForgotten, this,
            [this](const std::filesystem::path& path) { approvedConstructs_.erase(path); });

    songSplitter_->addWidget(editorHost);
    songSplitter_->addWidget(previewStack_);
    // A collapsed editor would be saved in the state and every later start would open it hidden.
    songSplitter_->setCollapsible(0, false);
    songSplitter_->setStretchFactor(0, 1);
    songSplitter_->setStretchFactor(1, 1);
    songSplitter_->setSizes({1, 1});
    songLayout->addWidget(songSplitter_);

    songbookSorter_ = new SongbookSorter(this);
    bookAdder_ = new BookAdder(songbookSorter_, model_, this);
    connect(bookAdder_, &BookAdder::finished, this,
            [this](const QStringList& added, const QStringList& notes) {
                QStringList parts;
                // What the same Apply took out (the song moved between lists) stays in view.
                if (!takenOutMessage_.isEmpty())
                    parts << std::exchange(takenOutMessage_, QString());
                if (!added.isEmpty())
                    parts << tr("Added to %1.").arg(added.join(QStringLiteral(", ")));
                parts << notes;
                if (!parts.isEmpty())
                    statusBar()->showMessage(parts.join(QLatin1Char(' ')), 15000);
                if (!notes.isEmpty() && added.isEmpty())
                    QMessageBox::warning(this, tr("Add to Songbooks"),
                                         notes.join(QLatin1Char('\n')));
                // The page reads the books again (not over unsaved LaTeX: that book was skipped).
                if (songbooksPage_->bookWithUnsavedLatex().isEmpty())
                    songbooksPage_->reloadList();
                homeTimer_->start();
            });
    songbookExporter_ = new SongbookExporter(this);
    songbooksPage_ =
        new SongbooksPage(model_, songbookSorter_, songbookExporter_, *repository_, pages_);
    connect(songbooksPage_, &SongbooksPage::openSongRequested, this,
            [this](const std::filesystem::path& path) { openExistingSong(path); });
    // Ctrl+Z / Ctrl+Y on the Songbooks page undo its book edits (its LaTeX editor and line edits
    // keep their own: a text widget takes its undo key first).
    for (const auto& [key, undo] :
         {std::pair{QKeySequence::Undo, true}, std::pair{QKeySequence::Redo, false}}) {
        auto* action = new QAction(songbooksPage_);
        action->setShortcuts(key);
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        connect(action, &QAction::triggered, this, [this, undo] {
            if (undo)
                songbooksPage_->undo();
            else
                songbooksPage_->redo();
        });
        songbooksPage_->addAction(action);
    }
    connect(songbooksPage_, &SongbooksPage::historyChanged, this, &MainWindow::updateEditState);
    connect(songbookExporter_, &SongbookExporter::finished, this,
            [this](const QString& message) { statusBar()->showMessage(message, 15000); });

    pages_->addWidget(listPage_);
    pages_->addWidget(songPage_);
    pages_->addWidget(songbooksPage_);
    homePage_ = new HomePage(pages_);
    pages_->addWidget(homePage_);
    GitPage::Hooks gitHooks;
    gitHooks.unsavedCount = [this] { return unsavedFileCount(); };
    gitHooks.saveAll = [this] { return saveAll(); };
    gitHooks.openFile = [this](const std::filesystem::path& path) {
        if (openExistingSong(path))
            showView(ActivityBar::View::Song);
    };
    gitHooks.libraryChanged = [this] {
        // New songs and books from the server: read the library again (open editors reload
        // their files themselves).
        reloadSongbook();
    };
    gitHooks.songTitle = [this](const std::filesystem::path& path) -> std::pair<QString, QString> {
        for (int row = 0; row < model_->rowCount(); ++row)
            if (const zub::SongEntry* song = model_->song(row); song && song->path == path)
                return {toQString(zub::latex::toDisplayText(song->meta.title)),
                        toQString(zub::latex::toDisplayText(song->meta.value("by")))};
        return {};
    };
    gitHooks.committed = [this] {
        if (!songbookRoot_.empty() && gittrust::isTrusted(songbookRoot_))
            songDates_->start(songbookRoot_);
    };
    gitPage_ = new GitPage(std::move(gitHooks), pages_);
    connect(gitPage_, &GitPage::trusted, this, [this] {
        if (!songbookRoot_.empty())
            songDates_->start(songbookRoot_);
    });
    pages_->addWidget(gitPage_);
    WelcomePage* welcome = homePage_->welcome();
    connect(welcome, &WelcomePage::chooseRequested, this, &MainWindow::chooseSongbookFolder);
    connect(welcome, &WelcomePage::retryRequested, this, [this](const QString& path) {
        if (!openSongbook(toPath(path), {.showErrors = false}))
            showWelcome(path); // the page says why
        else
            showView(ActivityBar::View::Home);
    });
    connect(welcome, &WelcomePage::newLibraryRequested, this, &MainWindow::newLibrary);
    connect(homePage_, &HomePage::songRequested, this, [this](std::filesystem::path path) {
        if (openExistingSong(path))
            showView(ActivityBar::View::Song);
    });
    connect(homePage_, &HomePage::showAllRequested, this, [this](HomePage::ShowAll which) {
        showView(ActivityBar::View::Songs);
        listPage_->setShow(which == HomePage::ShowAll::Added ? SongListPage::Recent
                                                             : SongListPage::Todo);
    });
    connect(homePage_, &HomePage::bookRequested, this, [this](const QString& id) {
        showView(ActivityBar::View::Songbooks);
        if (songbooksPage_->showBook(id))
            songbooksPage_->showOverview(); // what the card's "N to fix" is about
    });
    connect(homePage_, &HomePage::wishSearchRequested, this, [this](HomeWish wish) {
        // Only on the user's click: the browser searches, the app contacts nothing itself.
        QDesktopServices::openUrl(wishSearchUrl(wish));
    });
    connect(homePage_, &HomePage::wishImportRequested, this,
            [this](HomeWish wish) { importSongFor(wish); });
    connect(homePage_, &HomePage::wishMoveRequested, this, [this](HomeWish wish) {
        // changeWish shows a failure itself (std::expected is [[nodiscard]] with MSVC).
        (void)changeWish(wish, [&] { return moveWishToList(songbookRoot_, wish); });
        refreshHome();
    });
    connect(homePage_, &HomePage::wishNewSongRequested, this,
            [this](HomeWish wish) { newSongFor(wish); });
    connect(homePage_, &HomePage::wishDoneRequested, this, [this](HomeWish wish) {
        (void)changeWish(
            wish, [&] { return fulfilWish(songbookRoot_, wish, inputNameOfPath(wish.song)); });
        refreshHome();
    });
    connect(homePage_, &HomePage::wishRemoveRequested, this, [this](HomeWish wish) {
        const auto answer = QMessageBox::question(
            this, tr("Wishes"),
            tr("Remove the wish \"%1\"?").arg(wishDisplayText(wish.text, wish.name)));
        if (answer != QMessageBox::Yes)
            return;
        (void)changeWish(wish, [&] { return removeWish(songbookRoot_, wish); });
        refreshHome();
    });
    connect(homePage_, &HomePage::wishAddRequested, this, [this] {
        bool ok = false;
        const QString text = QInputDialog::getText(
            this, tr("Add Wish"),
            tr("The song you want, e.g. Artist/Title (a note may follow), or any text:"),
            QLineEdit::Normal, {}, &ok);
        if (!ok || text.trimmed().isEmpty())
            return;
        if (auto added = addWish(songbookRoot_, text); !added)
            QMessageBox::warning(this, tr("Wishes"), added.error());
        refreshHome();
    });
    homeTimer_ = new QTimer(this);
    homeTimer_->setSingleShot(true);
    homeTimer_->setInterval(200);
    connect(homeTimer_, &QTimer::timeout, this, [this] {
        if (pages_->currentWidget() != homePage_ || songbookRoot_.empty())
            return;
        if (QApplication::activeModalWidget()) { // later: a dialog may be acting on Home's lists
            homeTimer_->start();
            return;
        }
        refreshHome();
    });
    connect(model_, &QAbstractItemModel::modelReset, homeTimer_, qOverload<>(&QTimer::start));
    connect(model_, &QAbstractItemModel::rowsInserted, homeTimer_, qOverload<>(&QTimer::start));
    connect(model_, &QAbstractItemModel::rowsRemoved, homeTimer_, qOverload<>(&QTimer::start));
    connect(model_, &QAbstractItemModel::dataChanged, homeTimer_, qOverload<>(&QTimer::start));
    connect(model_, &SongTableModel::datesChanged, homeTimer_, qOverload<>(&QTimer::start));

    // The activity bar at the left edge, like a code editor's: the views and Settings.
    activityBar_ = new ActivityBar(this);
    connect(activityBar_, &ActivityBar::viewRequested, this, &MainWindow::showView);
    connect(activityBar_, &ActivityBar::settingsRequested, this, &MainWindow::openSettings);
    auto* central = new QWidget(this);
    auto* centralLayout = new QHBoxLayout(central);
    centralLayout->setContentsMargins(0, 0, 0, 0);
    centralLayout->setSpacing(0);
    centralLayout->addWidget(activityBar_);
    centralLayout->addWidget(pages_, 1);
    setCentralWidget(central);

    connect(proxy_, &QAbstractItemModel::rowsInserted, this, &MainWindow::updateStatus);
    connect(proxy_, &QAbstractItemModel::rowsRemoved, this, &MainWindow::updateStatus);
    connect(proxy_, &QAbstractItemModel::modelReset, this, &MainWindow::updateStatus);
    connect(proxy_, &QAbstractItemModel::layoutChanged, this, &MainWindow::updateStatus);

    updateLanguageFilter();
}

void MainWindow::openInitialSongbook(const QString& commandLinePath) {
    if (!commandLinePath.isEmpty()) {
        // For this run only: the remembered library stays for the next start.
        if (!openSongbook(toPath(commandLinePath), {.showErrors = false, .remember = false}))
            showWelcome(commandLinePath);
        else
            showView(ActivityBar::View::Home);
        viewHistory_.clear(); // the start: nothing to go back to
        return;
    }

    // Only the remembered folder: no guesses. If it is missing (e.g. an unplugged disk), the
    // welcome page says so; it stays remembered unless the user picks another one.
    const QString remembered = QSettings{}.value(songbookPathKey).toString();
    if (remembered.isEmpty()) {
        showWelcome();
        return;
    }
    const QString path = QDir::cleanPath(remembered);
    if (!openSongbook(toPath(path), {.showErrors = false, .remember = false}))
        showWelcome(path);
    else
        showView(ActivityBar::View::Home);
    viewHistory_.clear(); // the start: nothing to go back to
}

void MainWindow::showWelcome(const QString& path) {
    WelcomePage* welcomePage = homePage_->welcome();
    if (path.isEmpty()) {
        welcomePage->showFirstStart();
    } else {
        // Why, from the quick check alone (a second full scan would only repeat the first).
        const auto valid = zub::validateSongbookRepo(toPath(path));
        welcomePage->showMissing(path, valid ? QString() : toQString(valid.error()));
    }
    if (songbookRoot_.empty()) {
        homePage_->showWelcome();
        pages_->setCurrentWidget(homePage_);
        activityBar_->setCurrent(ActivityBar::View::Home);
        updateWindowTitle();
    }
}

void MainWindow::refreshHome() {
    homePage_->setData(buildHomeData(*model_, songbookRoot_, rememberedSongs(songbookRoot_)));
}

void MainWindow::newLibrary() {
    LibraryDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (openSongbook(toPath(dialog.folder()), {.closeEditors = true}))
        showView(ActivityBar::View::Home);
}

void MainWindow::chooseSongbookFolder() {
    const QString start = songbookRoot_.empty() ? QDir::homePath() : toQString(songbookRoot_);
    const QString dir =
        QFileDialog::getExistingDirectory(this, tr("Open Song Library (ZubuvZpevnik)"), start);
    // Open editors belong to the old songbook; they are closed only once the new one is valid.
    if (!dir.isEmpty() && openSongbook(toPath(dir), {.closeEditors = true}))
        showView(ActivityBar::View::Home);
}

bool MainWindow::openSongbook(const std::filesystem::path& path, OpenOptions options) {
    // Absolute, so a remembered "--songbook ." still works when started from elsewhere.
    std::error_code ec;
    auto root = std::filesystem::absolute(path, ec).lexically_normal();
    if (ec)
        root = path;
    if (root.has_relative_path() && !root.has_filename())
        root = root.parent_path(); // drop a trailing separator

    auto library = zub::scanLibrary(root);
    if (!library) {
        if (options.showErrors) {
            QMessageBox::warning(
                this, tr("Not a song library"),
                tr("Cannot open the song library:\n%1").arg(toQString(library.error())));
        }
        return false;
    }
    if (options.closeEditors && (!closeSong() || !songbooksPage_->confirmClose()))
        return false;

    songbookRoot_ = root;
    // Always the app's own copy: a library's zubuvzpevnik/ would run with the user's rights
    // (lualatex -shell-escape) unchecked, so a library from someone else could bring its own.
    packageDir_ = bundledPackage();
    scores_->setSongbook(songbookRoot_, packageDir_);
    songActions_->setSongbook(songbookRoot_, packageDir_);
    songbookCheck_->setSongbook(songbookRoot_, packageDir_);
    songbooksPage_->setPackageDir(packageDir_);
    songbooksPage_->setSongbookRoot(root);
    songbookExporter_->setSongbookRoot(root, packageDir_);
    songbookSorter_->setTools(packageDir_,
                              QStandardPaths::findExecutable(QStringLiteral("texlua")));
    if (options.remember)
        QSettings{}.setValue(songbookPathKey, toQString(root));

    issueCount_ = static_cast<int>(library->issues.size());
    QStringList issueLines;
    for (const auto& issue : library->issues) {
        issueLines << toQString(issue.path.lexically_relative(root)) + QStringLiteral(": ") +
                          toQString(issue.message);
    }
    issuesLabel_->setToolTip(issueLines.join(QLatin1Char('\n')));

    model_->setSongs(std::move(library->songs));
    // The dates arrive later (git, in the background); only where git may run (GitTrust).
    if (gittrust::isTrusted(root))
        songDates_->start(root);
    else
        model_->clearDates();
    updateGitPage();
    const auto collections = zub::collections(root); // Chords, Tin whistle, …
    listPage_->setCollections(collections);
    songbooksPage_->setCollections(collections);
    updateLanguageFilter();
    preview_->setDocumentClasses(
        zub::preview::documentClasses(packageDir_),
        // The main songbook's class unless another was chosen.
        QSettings{}.value(previewClassKey, QStringLiteral("velkyzpevnik")).toString());
    updateStatus();
    if (packageDir_.empty())
        statusBar()->showMessage(noPackageText(), 20000);
    listTitle_ = QApplication::applicationDisplayName() + QStringLiteral(" — ") + toQString(root);
    if (pages_->currentWidget() == homePage_)
        showView(ActivityBar::View::Home); // the cards of this songbook
    updateWindowTitle();
    return true;
}

void MainWindow::reloadSongbook() {
    if (!songbookRoot_.empty())
        openSongbook(songbookRoot_, {.showErrors = true, .remember = false});
}

void MainWindow::showSongbooks() {
    showView(ActivityBar::View::Songbooks);
}

std::optional<ActivityBar::View> MainWindow::currentView() const {
    using View = ActivityBar::View;
    const QWidget* page = pages_->currentWidget();
    if (page == homePage_)
        return View::Home;
    if (page == listPage_)
        return View::Songs;
    if (page == songPage_)
        return View::Song;
    if (page == songbooksPage_)
        return View::Songbooks;
    if (page == gitPage_)
        return View::Git;
    return std::nullopt;
}

void MainWindow::showView(ActivityBar::View view) {
    const auto from = currentView();
    switchView(view);
    const auto to = currentView();
    if (from && to && *from != *to) {
        viewHistory_.push_back(*from);
        if (viewHistory_.size() > 50)
            viewHistory_.erase(viewHistory_.begin());
    }
}

void MainWindow::switchView(ActivityBar::View view) {
    using View = ActivityBar::View;
    if (view == View::Song && !editor_)
        view = View::Songs;
    if (view == View::Git && !gitAvailable())
        view = View::Home;
    if (view == View::Songbooks) {
        if (songbookRoot_.empty()) { // nothing to assemble from: stay where we are
            activityBar_->setCurrent(pages_->currentWidget() == songPage_   ? View::Song
                                     : pages_->currentWidget() == homePage_ ? View::Home
                                                                            : View::Songs);
            return;
        }
        if (pages_->currentWidget() != songbooksPage_)
            songbooksPage_->reloadList();
    }
    // No songbook yet: Home's welcome panel stands in for the list.
    if (songbookRoot_.empty() && view == View::Songs)
        view = View::Home;
    if (view == View::Home) {
        if (songbookRoot_.empty())
            homePage_->showWelcome();
        else
            refreshHome();
        pages_->setCurrentWidget(homePage_);
        activityBar_->setCurrent(view);
        updateWindowTitle();
        return;
    }
    pages_->setCurrentWidget(view == View::Songs  ? static_cast<QWidget*>(listPage_)
                             : view == View::Song ? songPage_
                             : view == View::Git  ? static_cast<QWidget*>(gitPage_)
                                                  : static_cast<QWidget*>(songbooksPage_));
    activityBar_->setCurrent(view);
    updateWindowTitle();
    if (view == View::Song) {
        if (SongEditor* editor = currentEditor())
            editor->textEdit()->setFocus();
    }
}

void MainWindow::updateLanguageFilter() {
    listPage_->updateLanguages();
}

void MainWindow::updateStatus() {
    if (songbookRoot_.empty()) {
        countLabel_->setText(tr("No song library open. Use File → Open Song Library…"));
        issuesLabel_->hide();
        return;
    }
    const int shown = proxy_->rowCount();
    const int total = model_->rowCount();
    const QString songs = tr("%n song(s)", nullptr, total);
    countLabel_->setText(shown == total ? songs : tr("%1 of %2").arg(shown).arg(songs));
    issuesLabel_->setVisible(issueCount_ > 0);
    issuesLabel_->setText(tr("⚠ %n file(s) with issues", nullptr, issueCount_));
}

void MainWindow::openSong(const QModelIndex& proxyIndex) {
    const zub::SongEntry* song = model_->song(proxy_->mapToSource(proxyIndex).row());
    if (!song)
        return;
    // Copies: closing the song may change the model.
    const std::filesystem::path path = song->path;
    const QString title = toQString(zub::latex::toDisplayText(song->meta.title));

    // The open song: just show it again (its edits and undo history stay).
    if (editor_ && editor_->path() == path) {
        showView(ActivityBar::View::Song);
        return;
    }
    if (!closeSong())
        return;
    if (SongEditor* editor = openEditor(path, title))
        showSong(editor, title);
}

SongEditor* MainWindow::openEditor(const std::filesystem::path& path, const QString& title) {
    auto* editor = new SongEditor(path, *repository_);
    if (auto loaded = editor->load(); !loaded) {
        delete editor;
        QMessageBox::warning(this, tr("Cannot open song"), loaded.error());
        return nullptr;
    }
    QString shownTitle = title;
    if (shownTitle.isEmpty()) {
        // A song whose header does not parse still opens, titled by its file name.
        const auto meta = zub::parseSong(editor->content());
        shownTitle =
            meta ? toQString(zub::latex::toDisplayText(meta->title)) : toQString(path.stem());
    }
    editor->setWindowTitle(shownTitle);
    return editor;
}

void MainWindow::noteSongOpenedFrom() {
    if (const auto view = currentView(); view && *view != ActivityBar::View::Song)
        songOpenedFrom_ = *view;
}

void MainWindow::showSong(SongEditor* editor, const QString& title, const QString& suffix) {
    noteSongOpenedFrom();
    if (editor_ && editor_ != editor)
        editor_->hideSuggestion();
    editor_ = editor;
    // Home's Continue editing: every song opened, however (the list, Home, Go to Song, the Git
    // page); a new song once its first save puts it on disk (onFirstSave).
    if (std::error_code error; std::filesystem::exists(editor->path(), error))
        rememberSong(songbookRoot_, editor->path());
    scores_->setSong(editor);
    songActions_->setSong(editor);
    editor->setWindowTitle(title.isEmpty() ? editor->windowTitle() : title);
    pathSuffix_ = suffix;
    updateSongPath();

    editorArea_->insertWidget(0, editor);
    editorArea_->setCurrentWidget(editor);
    tabs_->setCurrentIndex(0);
    songPageShown_ = true;

    connect(editor, &SongEditor::modificationChanged, this, [this] {
        updateWindowTitle();
        updateSongActions();
    });
    connect(editor, &SongEditor::firstSaved, this, [this, path = editor->path()] {
        // The wish and Continue editing at once (also while the window closes), the question
        // afterwards.
        fulfilPendingWish(path);
        if (!songbookRoot_.empty())
            rememberSong(songbookRoot_, path);
        if (editor_ && editor_->path() == path) { // on disk now: no "(not saved)" after its path
            pathSuffix_.clear();
            updateSongPath();
        }
        QMetaObject::invokeMethod(
            this, [this, path, root = songbookRoot_] { onFirstSave(path, root); },
            Qt::QueuedConnection);
    });
    connect(editor, &SongEditor::saved, this, [this, editor](const std::string& content) {
        changesAction_->setChecked(false);
        refreshSongMetadata(editor, content);
        scores_->syncScoreTabs();
        requestPreview();
    });
    connect(editor, &SongEditor::reloadedFromDisk, this, [this, editor] {
        statusBar()->showMessage(
            tr("%1 changed on disk and was reloaded.").arg(toQString(editor->path().filename())),
            5000);
        if (auto content = zub::readTextFile(editor->path()))
            refreshSongMetadata(editor, *content);
        clearTidyChanges(); // its line numbers were for the old text
        updateSongActions();
        scores_->syncScoreTabs();
        requestPreview();
    });

    // Toolbar state follows the editor; dies with it (context: this, disconnected on close).
    QPlainTextEdit* edit = editor->textEdit();
    connect(edit, &QPlainTextEdit::undoAvailable, this, [this] { updateEditState(); });
    connect(edit, &QPlainTextEdit::textChanged, this, [this] {
        refreshChanges();
        updateMarkChecked();
        favouriteTimer_->start();
        scores_->songTextChanged();    // a \lilypondfile may have been typed, lang or key changed
        songActions_->cancelMeasure(); // its result would be for the old text
    });
    connect(edit, &QPlainTextEdit::redoAvailable, this, [this] { updateEditState(); });
    connect(edit, &QPlainTextEdit::copyAvailable, this, [this] { updateEditState(); });

    showView(ActivityBar::View::Song);
    songActions_->offerFindings(editor); // what the last Check Songs found for it
    scores_->syncScoreTabs();
    updateSongActions(); // after load: the editor may have made itself read-only
    updateWindowTitle();
    edit->setFocus();
    requestPreview();
}

void MainWindow::saveCurrent() {
    SongEditor* editor = currentEditor();
    if (!editor)
        return;
    if (auto saved = editor->save(); !saved) {
        QMessageBox::warning(this,
                             editor == editor_ ? tr("Cannot save song") : tr("Cannot save score"),
                             saved.error());
        return;
    } else if (*saved != SongEditor::SaveResult::Saved) {
        return;
    }
    statusBar()->showMessage(tr("Saved %1").arg(toQString(editor->path().filename())), 3000);
}

bool MainWindow::confirmClose(SongEditor* editor) {
    if (!editor->isModified())
        return true;
    const auto answer = QMessageBox::question(
        this, tr("Unsaved changes"),
        tr("Save changes to \"%1\" before closing?").arg(editor->windowTitle()),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Cancel)
        return false;
    if (answer == QMessageBox::Save) {
        if (auto saved = editor->save(); !saved) {
            QMessageBox::warning(this,
                                 editor->kind() == SongEditor::Kind::Score ? tr("Cannot save score")
                                                                           : tr("Cannot save song"),
                                 saved.error());
            return false;
        } else if (*saved == SongEditor::SaveResult::Cancelled) {
            return false;
        }
    }
    return true;
}

bool MainWindow::confirmCloseAll() {
    // Scores first: discarding a new one edits the song, which is asked about after.
    if (!scores_->confirmCloseScores())
        return false;
    return !(editor_ && !confirmClose(editor_));
}

void MainWindow::replaceSongText(const std::string& edited) {
    if (!editor_ || editor_->textEdit()->isReadOnly())
        return;
    // content() has CRLF for a CRLF song, the document holds bare '\n': compare and measure on
    // the document's text.
    const auto lf = [](std::string text) {
        for (std::size_t at = 0; (at = text.find("\r\n", at)) != std::string::npos;)
            text.erase(at, 1);
        return text;
    };
    const std::string before = lf(editor_->content());
    const std::string afterLf = lf(edited);
    if (afterLf == before)
        return;
    const std::string& after = afterLf;
    // One undo step: replace only the changed middle part of the text.
    std::size_t prefix = 0;
    while (prefix < before.size() && prefix < after.size() && before[prefix] == after[prefix])
        ++prefix;
    std::size_t suffix = 0;
    while (suffix < before.size() - prefix && suffix < after.size() - prefix &&
           before[before.size() - 1 - suffix] == after[after.size() - 1 - suffix])
        ++suffix;
    // Never split a UTF-8 sequence.
    const auto continuation = [](char c) { return (static_cast<unsigned char>(c) & 0xC0) == 0x80; };
    while (prefix > 0 && prefix < before.size() && continuation(before[prefix]))
        --prefix;
    while (suffix > 0 && continuation(before[before.size() - suffix]))
        --suffix;
    const auto chars = [](const std::string& text, std::size_t bytes) {
        return static_cast<int>(
            QString::fromUtf8(text.data(), static_cast<qsizetype>(bytes)).size());
    };
    const int from = chars(before, prefix);
    const int to = from + chars(before.substr(prefix, before.size() - prefix - suffix),
                                before.size() - prefix - suffix);
    const QString replacement = QString::fromUtf8(
        after.data() + prefix, static_cast<qsizetype>(after.size() - prefix - suffix));
    QTextCursor cursor(editor_->textEdit()->document());
    cursor.beginEditBlock();
    cursor.setPosition(from);
    cursor.setPosition(to, QTextCursor::KeepAnchor);
    cursor.insertText(replacement);
    cursor.endEditBlock();
}

void MainWindow::goBack() {
    // The song stays open when Back leaves it (the bar or Ctrl+2 bring it back, Ctrl+W closes it).
    using View = ActivityBar::View;
    const auto current = currentView();
    while (!viewHistory_.empty()) {
        const View view = viewHistory_.back();
        viewHistory_.pop_back();
        if ((view == View::Song && !editor_) || (current && view == *current))
            continue;
        switchView(view);
        if (currentView() != current)
            return;
    }
    switchView(View::Songs);
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::MouseButtonPress &&
        static_cast<QMouseEvent*>(event)->button() == Qt::BackButton) {
        // Only for this window: a dialog on top (import, export, a question) keeps it.
        const auto* widget = qobject_cast<QWidget*>(watched);
        if (widget && widget->window() == this) {
            goBack();
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

bool MainWindow::closeSong() {
    SongEditor* editor = editor_;
    if (!editor)
        return true;
    if (!confirmCloseAll())
        return false;
    const std::filesystem::path path = editor->path();
    // Closed without saving: its wish stays a wish.
    if (pendingWish_ && pendingWish_->song == path && editor->isNew())
        pendingWish_.reset();
    songActions_->cancelRun();
    clearTidyChanges();
    changesAction_->setChecked(false);
    // No more reload dialogs from an editor that is gone but not yet deleted.
    editor->stopWatching();
    approvedConstructs_.erase(path); // approvals last as long as the song is open
    scores_->removeScoreTabs();
    disconnect(editor, nullptr, this, nullptr);
    disconnect(editor->textEdit(), nullptr, this, nullptr);
    editor_ = nullptr;
    scores_->setSong(nullptr);
    songActions_->setSong(nullptr);
    editor->setParent(nullptr); // out of the stack now; the next song takes index 0
    editor->deleteLater();

    // Where the song was opened from (the list, Home, Songbooks), else Back.
    if (pages_->currentWidget() == songPage_) {
        if (songOpenedFrom_)
            showView(*songOpenedFrom_);
        else
            goBack();
    }
    songOpenedFrom_.reset();
    updateSongActions();
    updateWindowTitle();
    requestPreview(); // cancels the build and clears the pane

    // The list with the song that was open selected.
    listPage_->selectSong(path);
    return true;
}

void MainWindow::closeEvent(QCloseEvent* event) {
    closing_ = true; // a song saved now asks nothing more (Add to Songbooks)
    if (!songbooksPage_->confirmClose() || !confirmCloseAll()) {
        closing_ = false;
        event->ignore();
        return;
    }
    QSettings settings;
    settings.setValue(geometryKey, saveGeometry());
    // Before the song page was shown the splitter has no real sizes; keep what is stored.
    if (songPageShown_)
        settings.setValue(songSplitterKey, songSplitter_->saveState());
    event->accept();
}

void MainWindow::createSongToolBar() {
    songToolBar_ = new QToolBar(tr("Song"), songPage_);
    songToolBar_->setMovable(false);
    songToolBar_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

    songToolBar_->addAction(saveAction_);
    songToolBar_->addAction(closeSongAction_);
    addToBooksAction_ =
        new QAction(QIcon::fromTheme(QStringLiteral("list-add")), tr("Add to Songbooks…"), this);
    addToBooksAction_->setToolTip(tr("Put the song into songbooks (where their index puts it)"));
    connect(addToBooksAction_, &QAction::triggered, this, [this] {
        if (editor_ && !editor_->isNew())
            addToSongbooks(editor_->path(), false);
    });
    songToolBar_->addAction(addToBooksAction_);
    songToolBar_->addSeparator();
    for (QAction* action : {undoAction_, redoAction_, findAction_}) {
        songToolBar_->addAction(action);
        if (auto* button = qobject_cast<QToolButton*>(songToolBar_->widgetForAction(action)))
            button->setToolButtonStyle(Qt::ToolButtonIconOnly); // their icons say it
    }
    // The actions on the text: buttons of their own, so that the song's group can hide on a
    // score tab (where they could not be used) while the actions stay in the Song menu.
    const auto textButton = [this](QAction* action) {
        auto* button = new QToolButton(songToolBar_);
        button->setDefaultAction(action);
        button->setAutoRaise(true);
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        return std::pair{button, songToolBar_->addWidget(button)};
    };
    const auto songOnly = [this, textButton](QAction* action) {
        const auto added = textButton(action);
        songOnlyButtons_.push_back(added.second);
        return added;
    };
    songToolBar_->addSeparator();
    textButton(songActions_->tidyAction()); // also tidies a score
    // Join Lines is a way of making the song smaller: in Make Smaller's drop-down.
    {
        auto* button = songOnly(songActions_->makeSmallerAction()).first;
        auto* more = new QMenu(button);
        more->addAction(songActions_->joinLinesAction());
        button->setMenu(more);
        button->setPopupMode(QToolButton::MenuButtonPopup);
    }
    songOnly(songActions_->checkAction());

    markCheckedAction_ =
        new QAction(QIcon::fromTheme(QStringLiteral("checkmark")), tr("Mark Checked"), this);
    markCheckedAction_->setToolTip(
        tr("The song is checked: remove its \"not checked yet\" TODO line "
           "(one undo step; save to keep it)"));
    connect(markCheckedAction_, &QAction::triggered, this, [this] {
        if (!editor_ || editor_->textEdit()->isReadOnly())
            return;
        const std::string content = editor_->content();
        if (!zub::todo::hasNotCheckedMark(content))
            return;
        editor_->replaceContent(zub::todo::removeNotCheckedMark(content));
        statusBar()->showMessage(tr("Marked as checked. Save to keep it."), 8000);
    });
    // Shown only for a song marked "not checked yet" (an import): a one-off.
    markCheckedButton_ = songOnly(markCheckedAction_).second;

    favouriteAction_ = new QAction(tr("&Favourite"), this);
    favouriteAction_->setCheckable(true);
    showFavourite(false);
    favouriteAction_->setToolTip(tr("Favourite: add or remove the label \"fav\" "
                                    "(one undo step; save to keep it)"));
    // triggered, not toggled: syncing the check with the text must not write to the text.
    // On the song list it takes the selected songs (Ctrl+D there too).
    connect(favouriteAction_, &QAction::triggered, this, [this] {
        const auto paths = labelTargets();
        if (!paths.empty())
            setFavourites(paths, !allFavourites(paths));
    });
    songOnly(favouriteAction_);
    favouriteTimer_ = new QTimer(this);
    favouriteTimer_->setSingleShot(true);
    favouriteTimer_->setInterval(300);
    connect(favouriteTimer_, &QTimer::timeout, this, &MainWindow::updateLabelActions);

    labelsAction_ = new QAction(QIcon::fromTheme(QStringLiteral("tag")), tr("Labels…"), this);
    labelsAction_->setToolTip(tr("Edit the song's labels (one undo step; save to keep them)"));
    connect(labelsAction_, &QAction::triggered, this, [this] {
        if (const auto paths = labelTargets(); !paths.empty())
            editLabels(paths);
    });
    songOnly(labelsAction_);

    changesAction_ =
        new QAction(QIcon::fromTheme(QStringLiteral("document-compare")), tr("Show Changes"), this);
    changesAction_->setCheckable(true);
    changesAction_->setToolTip(
        tr("Show what changed since the song was saved (an import: since it was imported)"));
    connect(changesAction_, &QAction::toggled, this, &MainWindow::showChanges);
    changesButton_ = songOnly(changesAction_).second; // shown only for a changed song

    // The song's file (songs/chords/Artist/Title.tex), at the right end; a click shows its menu.
    pathLabel_ = new PathLabel(songToolBar_);
    connect(pathLabel_, &PathLabel::menuRequested, this, &MainWindow::showPathMenu);
    songToolBar_->addWidget(pathLabel_);

    // The song's file: where it is, moving it to another artist folder, deleting it.
    showInFolderAction_ = new QAction(QIcon::fromTheme(QStringLiteral("folder-open")),
                                      tr("Show &in Folder"), this);
    showInFolderAction_->setToolTip(tr("Open the folder of the song in the file manager"));
    connect(showInFolderAction_, &QAction::triggered, this, [this] {
        if (editor_)
            showInFolder(editor_->path());
    });
    moveSongAction_ = new QAction(tr("&Move Song…"), this);
    moveSongAction_->setToolTip(tr("Move the song into another artist folder, with its scores; "
                                   "the songbooks follow"));
    connect(moveSongAction_, &QAction::triggered, this, [this] {
        if (editor_ && !editor_->isNew())
            moveSong(editor_->path());
    });
    deleteSongAction_ = new QAction(QIcon::fromTheme(QStringLiteral("edit-delete")),
                                    tr("&Delete Song…"), this);
    deleteSongAction_->setToolTip(
        tr("Move the song and its scores to the trash and remove it from the songbooks"));
    connect(deleteSongAction_, &QAction::triggered, this, [this] {
        if (editor_ && !editor_->isNew())
            deleteSongs({editor_->path()});
    });

    // The Song menu: the same actions, with keys (window-wide, on the song page only:
    // updateSongActions).
    const auto key = [](QAction* action, const QKeySequence& sequence) {
        action->setShortcut(sequence);
        action->setShortcutContext(Qt::WindowShortcut);
    };
    key(addToBooksAction_, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_B));
    key(songActions_->tidyAction(), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_T));
    key(songActions_->makeSmallerAction(), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_M));
    key(songActions_->joinLinesAction(), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_J));
    key(songActions_->checkAction(), QKeySequence(Qt::Key_F7)); // like a spelling check
    key(markCheckedAction_, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_K));
    key(favouriteAction_, QKeySequence(Qt::CTRL | Qt::Key_D)); // like a browser's bookmark
    key(labelsAction_, QKeySequence(Qt::CTRL | Qt::Key_L));
    key(changesAction_, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D));
    key(moveSongAction_, QKeySequence(Qt::Key_F2)); // the rename key
    songMenu_->addAction(addToBooksAction_);
    songMenu_->addSeparator();
    for (QAction* action : {songActions_->tidyAction(), songActions_->makeSmallerAction(),
                            songActions_->joinLinesAction(), songActions_->checkAction()})
        songMenu_->addAction(action);
    songMenu_->addSeparator();
    for (QAction* action : {markCheckedAction_, favouriteAction_, labelsAction_, changesAction_})
        songMenu_->addAction(action);
    songMenu_->addSeparator();
    songMenu_->addAction(newScoreAction_);
    // The score tab's playback (Ctrl+Space Play / Pause ...), on a score tab.
    for (QAction* action : {scores_->playAction(), scores_->playFromStartAction(),
                            scores_->previousBarAction(), scores_->nextBarAction(),
                            scores_->repeatAction()})
        songMenu_->addAction(action);
    songMenu_->addSeparator();
    for (QAction* action : {showInFolderAction_, moveSongAction_, deleteSongAction_})
        songMenu_->addAction(action);

    // The score tab's window keys work on the song page only (Ctrl+R is the Songbooks
    // page's Build there).
    for (QAction* action :
         {scores_->insertStagedAction(), scores_->clearStagedAction(), scores_->playAction(),
          scores_->playFromStartAction(), scores_->previousBarAction(), scores_->nextBarAction()}) {
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        songPage_->addAction(action);
    }

    static_cast<QVBoxLayout*>(songPage_->layout())->insertWidget(0, songToolBar_);
}

void MainWindow::createEditMenu() {
    QMenu* edit = menuBar()->addMenu(tr("Ed&it"));
    // Undo … Paste: the text editor in view has the keys itself; the menu and the song toolbar
    // only show them.
    const auto editAction = [this, edit](const QString& text, const QString& icon,
                                         QKeySequence::StandardKey shownKey, auto&& slot) {
        auto* action = edit->addAction(QIcon::fromTheme(icon), text);
        keytips::setShownKey(action, QKeySequence(shownKey));
        connect(action, &QAction::triggered, this, [this, slot, action] {
            // The Songbooks page: Undo and Redo of its book edits.
            if (pages_->currentWidget() == songbooksPage_) {
                if (action == undoAction_)
                    songbooksPage_->undo();
                else if (action == redoAction_)
                    songbooksPage_->redo();
                return;
            }
            if (SongEditor* editor = currentEditor())
                slot(editor->textEdit());
        });
        return action;
    };
    undoAction_ = editAction(tr("&Undo"), QStringLiteral("edit-undo"), QKeySequence::Undo,
                             [](QPlainTextEdit* e) { e->undo(); });
    redoAction_ = editAction(tr("&Redo"), QStringLiteral("edit-redo"), QKeySequence::Redo,
                             [](QPlainTextEdit* e) { e->redo(); });
    edit->addSeparator();
    cutAction_ = editAction(tr("Cu&t"), QStringLiteral("edit-cut"), QKeySequence::Cut,
                            [](QPlainTextEdit* e) { e->cut(); });
    copyAction_ = editAction(tr("&Copy"), QStringLiteral("edit-copy"), QKeySequence::Copy,
                             [](QPlainTextEdit* e) { e->copy(); });
    pasteAction_ = editAction(tr("&Paste"), QStringLiteral("edit-paste"), QKeySequence::Paste,
                              [](QPlainTextEdit* e) { e->paste(); });
    edit->addSeparator();
    // Find works on every page: the Songs page's search, or the find bar of the editor in view.
    findAction_ = edit->addAction(QIcon::fromTheme(QStringLiteral("edit-find")), tr("&Find…"));
    findAction_->setShortcut(QKeySequence::Find);
    findAction_->setToolTip(tr("Find in the text"));
    connect(findAction_, &QAction::triggered, this, [this] { showFind(false); });
    QAction* replaceAction = edit->addAction(tr("&Replace…"));
    replaceAction->setShortcut(appkeys::replace());
    connect(replaceAction, &QAction::triggered, this, [this] { showFind(true); });
    edit->addSeparator();
    // songOnly: the action edits the song's text (chords, parts), not a score's.
    const auto add = [this, edit](const QString& text, const QList<QKeySequence>& keys,
                                  const std::function<void()>& run, bool songOnly = true) {
        QAction* action = edit->addAction(text);
        action->setShortcuts(keys);
        action->setShortcutContext(Qt::WindowShortcut);
        connect(action, &QAction::triggered, this, run);
        (songOnly ? songEditActions_ : editActions_).push_back(action);
    };
    add(tr("Insert Chord"), {QKeySequence(Qt::ALT | Qt::Key_A)}, [this] {
        if (editor_)
            editor_->insertChord();
    });
    add(tr("Insert Multivoice"), {QKeySequence(Qt::ALT | Qt::Key_M)}, [this] {
        if (editor_)
            editor_->insertMultivoice();
    });
    add(tr("Insert Role"), {QKeySequence(Qt::ALT | Qt::Key_L)}, [this] {
        if (editor_)
            editor_->insertRole();
    });
    add(tr("Remove Chord, Role or Multivoice"), {QKeySequence(Qt::ALT | Qt::Key_Delete)}, [this] {
        if (editor_ && !editor_->removeElement())
            statusBar()->showMessage(tr("Nothing to remove at the cursor"), 3000);
    });
    edit->addSeparator();
    // Like VSCodium: Alt+Up/Down move the lines with the cursor or the selection as a block,
    // Ctrl+Up/Down scroll the view by a line without moving the cursor.
    add(
        tr("Move Line Up"), {QKeySequence(Qt::ALT | Qt::Key_Up)},
        [this] {
            if (SongEditor* editor = currentEditor())
                editor->moveLines(-1);
        },
        false);
    add(
        tr("Move Line Down"), {QKeySequence(Qt::ALT | Qt::Key_Down)},
        [this] {
            if (SongEditor* editor = currentEditor())
                editor->moveLines(+1);
        },
        false);
    add(
        tr("Toggle Comment"), {QKeySequence(Qt::CTRL | Qt::Key_Slash)},
        [this] {
            if (SongEditor* editor = currentEditor())
                editor->toggleComments();
        },
        false);
    for (const auto& [key, step] : {std::pair{Qt::Key_Up, -1}, std::pair{Qt::Key_Down, +1}}) {
        auto* scroll = new QAction(this);
        scroll->setShortcut(QKeySequence(Qt::CTRL | key));
        scroll->setShortcutContext(Qt::WindowShortcut);
        connect(scroll, &QAction::triggered, this, [this, step] {
            if (SongEditor* editor = currentEditor();
                editor && pages_->currentWidget() == songPage_) {
                QScrollBar* bar = editor->textEdit()->verticalScrollBar();
                bar->setValue(bar->value() + step * bar->singleStep());
            }
        });
        addAction(scroll);
    }
    edit->addSeparator();
    using zub::songedit::Step;
    // Arrows: the same keys on every layout. Alt+Left is Back elsewhere (disabled on this page).
    add(tr("Move Chord Left"), {QKeySequence(Qt::ALT | Qt::Key_Left)},
        [this] { moveChord(-1, Step::Letter); });
    add(tr("Move Chord Right"), {QKeySequence(Qt::ALT | Qt::Key_Right)},
        [this] { moveChord(+1, Step::Letter); });
    add(tr("Move Chord to Previous Word"), {QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Left)},
        [this] { moveChord(-1, Step::Word); });
    add(tr("Move Chord to Next Word"), {QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_Right)},
        [this] { moveChord(+1, Step::Word); });
    edit->addSeparator();
    // Insert Part: a submenu here, and Ctrl+P pops the same menu up at the cursor.
    QMenu* parts = edit->addMenu(tr("Insert &Part"));
    connect(parts, &QMenu::aboutToShow, this, [this, parts] {
        parts->clear();
        fillPartMenu(parts);
    });
    songEditActions_.push_back(parts->menuAction());
    auto* partKey = new QAction(tr("Insert Part at the Cursor"), this);
    partKey->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_P));
    partKey->setShortcutContext(Qt::WindowShortcut);
    connect(partKey, &QAction::triggered, this, &MainWindow::showPartMenu);
    addAction(partKey);
    songEditActions_.push_back(partKey);
    // In the Song menu (createSongToolBar).
    newScoreAction_ = new QAction(tr("New &Score…"), this);
    connect(newScoreAction_, &QAction::triggered, this, [this] { scores_->newScore(); });
    songEditActions_.push_back(newScoreAction_);
    // The notes picked on a score tab's fretboard (Alt+N; Escape clears on the tab).
    edit->addSeparator();
    edit->addAction(scores_->insertStagedAction());
    edit->addAction(scores_->clearStagedAction());
}

void MainWindow::showFind(bool replaceMode) {
    QWidget* page = pages_->currentWidget();
    if (page == listPage_) {
        if (!replaceMode)
            listPage_->focusSearch();
    } else if (page == songPage_) {
        if (SongEditor* current = currentEditor())
            current->findBar()->open(replaceMode);
    } else if (page == songbooksPage_) {
        songbooksPage_->showFind(replaceMode);
    }
}

void MainWindow::moveChord(int direction, zub::songedit::Step step) {
    if (editor_ && !editor_->moveChord(direction, step))
        statusBar()->showMessage(tr("No chord at the cursor"), 3000);
}

void MainWindow::showPartMenu() {
    if (!editor_)
        return;
    auto* menu = new QMenu(editor_->textEdit());
    menu->setAttribute(Qt::WA_DeleteOnClose);
    fillPartMenu(menu);
    QPlainTextEdit* edit = editor_->textEdit();
    menu->popup(edit->viewport()->mapToGlobal(edit->cursorRect().bottomLeft()));
}

void MainWindow::fillPartMenu(QMenu* menu) {
    if (!editor_)
        return;
    using zub::songedit::Part;
    const QPointer<SongEditor> editor = editor_;
    // Ctrl+P, then a digit: the same keys in every language.
    int digit = 1;
    const auto numbered = [&digit](const QString& text) {
        if (digit > 10)
            return text;
        return QStringLiteral("&%1  %2").arg(digit++ % 10).arg(text);
    };
    const auto add = [&](const QString& text, Part part) {
        connect(menu->addAction(numbered(text)), &QAction::triggered, menu, [editor, part] {
            if (editor)
                editor->insertPart(part);
        });
    };
    add(tr("Verse"), Part::Verse);
    add(tr("Unnumbered Verse"), Part::VerseUnnumbered);
    add(tr("Chorus"), Part::Chorus);
    add(tr("Pre-chorus"), Part::PreChorus);
    add(tr("Bridge"), Part::Bridge);
    add(tr("Intro"), Part::Intro);
    add(tr("Outro"), Part::Outro);
    add(tr("Instrumental"), Part::Instrumental);
    // A score is a part too: its \lilypondfile line goes where a part would.
    connect(menu->addAction(numbered(tr("New Score…"))), &QAction::triggered, menu,
            [this] { scores_->newScore(); });
    menu->addSeparator();
    add(tr("Chorus Again (\\insertchorus)"), Part::ChorusAgain);
    add(tr("Chorus Reminder (\\insertchorus*)"), Part::ChorusReminder);
    if (!editor_->hasSongHeader()) {
        menu->addSeparator();
        add(tr("Song Header"), Part::SongHeader);
    }
}

void MainWindow::showAbout() {
    QString converter = tr("not found");
    if (const auto path = findConverter(); !path.empty()) {
        const auto answer = converterVersion(path);
        converter = answer.version ? QStringLiteral("%1.%2.%3")
                                         .arg(answer.version->major)
                                         .arg(answer.version->minor)
                                         .arg(answer.version->patch)
                                   : tr("version unknown");
    }
    const QString package = packageDir_.empty() ? tr("not found") : toQString(packageDir_);
    QMessageBox::about(this, tr("About Zpěvníkář"),
                       tr("Zpěvníkář %1\n\nchords_converter %2\nThe songbook package: %3")
                           .arg(QApplication::applicationVersion(), converter, package));
}

void MainWindow::showKeyboardShortcuts() {
    ShortcutsDialog dialog(menuBar(), this);
    dialog.exec();
}

SongEditor* MainWindow::currentEditor() const {
    return scores_->currentEditor();
}

bool MainWindow::onSongPage() const {
    return pages_->currentWidget() == songPage_;
}

bool MainWindow::onSongTab() const {
    return scores_->onSongTab();
}

bool MainWindow::anyModified() const {
    return editor_ && (editor_->isModified() || scores_->anyScoreModified());
}

void MainWindow::updateEditState() {
    // "Undo remove 2 songs" on the Songbooks page, plain "Undo" elsewhere.
    const bool books = pages_->currentWidget() == songbooksPage_;
    const auto name = [](QAction* action, const QString& plain, const QString& step,
                         QKeySequence::StandardKey key) {
        action->setText(step.isEmpty() ? plain : plain + QLatin1Char(' ') + step);
        keytips::setShownKey(action, QKeySequence(key));
    };
    name(undoAction_, tr("&Undo"), books ? songbooksPage_->undoText() : QString(),
         QKeySequence::Undo);
    name(redoAction_, tr("&Redo"), books ? songbooksPage_->redoText() : QString(),
         QKeySequence::Redo);
    if (books) {
        undoAction_->setEnabled(songbooksPage_->canUndo());
        redoAction_->setEnabled(songbooksPage_->canRedo());
        for (QAction* action : {cutAction_, copyAction_, pasteAction_})
            action->setEnabled(false);
        return;
    }
    SongEditor* current = currentEditor();
    if (!current) {
        for (QAction* action : {undoAction_, redoAction_, cutAction_, copyAction_, pasteAction_})
            action->setEnabled(false);
        return;
    }
    const QPlainTextEdit* edit = current->textEdit();
    const bool selection = onSongPage() && edit->textCursor().hasSelection();
    // While the Changes view is shown, the song editor is hidden: no edits it can't show.
    const bool editable =
        onSongPage() && !edit->isReadOnly() && !(current == editor_ && changesAction_->isChecked());
    undoAction_->setEnabled(editable && edit->document()->isUndoAvailable());
    redoAction_->setEnabled(editable && edit->document()->isRedoAvailable());
    copyAction_->setEnabled(selection);
    cutAction_->setEnabled(selection && editable);
    pasteAction_->setEnabled(editable);
}

void MainWindow::updateSongActions() {
    const bool open = editor_ != nullptr;
    scores_->updateScoreWidthBars();
    scores_->updateRegionActions();
    SongEditor* current = currentEditor();
    const bool songTab = onSongTab();
    for (QAction* button : songOnlyButtons_)
        button->setVisible(songTab); // Mark Checked's: updateMarkChecked
    closeSongAction_->setEnabled(open);
    rebuildPreviewAction_->setEnabled((open && onSongPage()) ||
                                      pages_->currentWidget() == songbooksPage_);
    // Ctrl+Shift+B: on the song page only (on the list, its right-click menu takes the selected).
    addToBooksAction_->setEnabled(open && !editor_->isNew() && !songbookRoot_.empty() &&
                                  onSongPage());
    // The open song's file (F2 is the list's own Move there): on the song page only.
    for (QAction* action : {showInFolderAction_, moveSongAction_, deleteSongAction_})
        action->setEnabled(open && !editor_->isNew() && onSongPage());
    activityBar_->setSongEnabled(open);
    songViewAction_->setEnabled(open); // like the bar's button
    // The Songbooks page has its own Ctrl+S (the LaTeX tab); the hidden song is not saved by it.
    saveAction_->setEnabled(current && current->isModified() &&
                            pages_->currentWidget() != songbooksPage_);
    saveAction_->setText(current && !songTab ? tr("&Save Score") : tr("&Save Song"));
    const bool modified = open && editor_->isModified();
    changesAction_->setEnabled(modified && songTab && onSongPage());
    changesButton_->setVisible(modified && songTab);
    if (!modified && changesAction_->isChecked())
        changesAction_->setChecked(false);
    updateEditState();
    // Not while Changes hides the editor: no rewriting a song nobody sees.
    songActions_->updateEnabled(songTab && onSongPage() && !changesAction_->isChecked(),
                                current && !songTab && onSongPage() &&
                                    !current->textEdit()->isReadOnly());
    if (!open) {
        markCheckedAction_->setEnabled(false);
        markCheckedButton_->setVisible(false);
        changesButton_->setVisible(false);
        updateLabelActions(); // the song list's selection
        for (QAction* action : editActions_)
            action->setEnabled(false);
        for (QAction* action : songEditActions_)
            action->setEnabled(false);
        return;
    }
    const bool readOnly = current ? current->textEdit()->isReadOnly() : true;
    // Only on the song page: elsewhere their window-wide keys would edit a song nobody sees (and
    // Alt+Left is Back there).
    const bool editable = current && !readOnly && pages_->currentWidget() == songPage_ &&
                          !(current == editor_ && changesAction_->isChecked());
    for (QAction* action : editActions_)
        action->setEnabled(editable);
    for (QAction* action : songEditActions_)
        action->setEnabled(editable && songTab);
    updateMarkChecked();
    updateLabelActions();
}

std::vector<std::filesystem::path> MainWindow::labelTargets() const {
    if (pages_->currentWidget() == listPage_)
        return selectedSongPaths();
    if (editor_ && onSongTab() && onSongPage() && !editor_->textEdit()->isReadOnly() &&
        !changesAction_->isChecked())
        return {editor_->path()};
    return {};
}

bool MainWindow::allFavourites(const std::vector<std::filesystem::path>& paths) const {
    return !paths.empty() && std::ranges::all_of(paths, [this](const std::filesystem::path& path) {
        // The open song as the editor has it: a change goes into its unsaved text.
        const auto text = editor_ && editor_->path() == path
                              ? std::expected<std::string, std::string>(editor_->content())
                              : zub::readTextFile(path);
        if (!text)
            return false;
        const auto meta = zub::parseSong(*text);
        return meta && zub::tags::isFavourite(zub::tags::parse(meta->value("tags")));
    });
}

void MainWindow::setFavourites(const std::vector<std::filesystem::path>& paths, bool favourite) {
    changeSongTags(paths, [favourite](const std::vector<std::string>& tags) {
        auto result = tags;
        const std::string fav{zub::tags::kFavourite};
        const auto it = std::ranges::find(result, fav);
        if (!favourite && it != result.end())
            result.erase(it);
        else if (favourite && it == result.end())
            result.insert(result.begin(), fav);
        return result;
    });
    updateLabelActions(); // a failed change must not leave the ★ flipped
}

void MainWindow::updateLabelActions() {
    const auto paths = labelTargets();
    favouriteAction_->setEnabled(!paths.empty());
    labelsAction_->setEnabled(!paths.empty());
    const bool favourite = allFavourites(paths);
    favouriteAction_->setChecked(favourite);
    showFavourite(favourite);
}

// The toolbar's Favourite: a filled or an empty star from the icon theme beside a label like its
// neighbours'; without such icons (Windows) ★ or ☆ in the label.
void MainWindow::showFavourite(bool favourite) {
    const QString label = tr("Favourite", "toolbar button: the song is a favourite");
    const QString name = favourite ? QStringLiteral("starred") : QStringLiteral("non-starred");
    if (QIcon::hasThemeIcon(name)) {
        favouriteAction_->setIcon(QIcon::fromTheme(name));
        favouriteAction_->setIconText(label);
    } else {
        favouriteAction_->setIcon({});
        favouriteAction_->setIconText((favourite ? QStringLiteral("★ ") : QStringLiteral("☆ ")) +
                                      label);
    }
}

QString MainWindow::writeSongTags(
    const std::filesystem::path& path,
    const std::function<std::vector<std::string>(const std::vector<std::string>&)>& change) {
    const QString name = toQString(path.filename());
    const bool open = editor_ && editor_->path() == path;
    if (open && editor_->textEdit()->isReadOnly())
        return tr("%1: the song is open read-only.").arg(name);
    std::string content;
    if (open) {
        content = editor_->content();
    } else if (auto bytes = zub::readTextFile(path)) {
        content = std::move(*bytes);
        if (!SongEditor::roundTrips(content))
            return tr("%1: the file can't be rewritten safely (byte-order mark, invalid UTF-8, "
                      "mixed line endings or Unicode line separators).")
                .arg(name);
    } else {
        return toQString(bytes.error());
    }
    const auto meta = zub::parseSong(content);
    if (!meta)
        return tr("%1: the song header has a problem: %2").arg(name, toQString(meta.error()));
    const auto current = zub::tags::parse(meta->value("tags"));
    const auto wanted = change(current);
    if (wanted == current)
        return {};
    for (const std::string& tag : wanted) {
        if (zub::tags::invalidTag(tag))
            return tr("%1: \"%2\" cannot be a label.").arg(name, toQString(tag));
    }
    const std::string updated = zub::tags::setTags(content, wanted);
    if (open) {
        editor_->replaceContent(updated);
        updateLabelActions();
        return {};
    }
    if (auto written = zub::writeTextFileAtomic(path, updated); !written)
        return toQString(written.error());
    if (auto newMeta = zub::parseSong(updated))
        model_->updateSong(path, std::move(*newMeta), zub::todo::notes(updated),
                           zub::songbook::referencedFiles(updated));
    return {};
}

void MainWindow::changeSongTags(
    const std::vector<std::filesystem::path>& paths,
    const std::function<std::vector<std::string>(const std::vector<std::string>&)>& change) {
    QStringList failures;
    bool anyOpen = false;
    for (const auto& path : paths) {
        const QString error = writeSongTags(path, change);
        if (!error.isEmpty())
            failures << error;
        anyOpen = anyOpen || (editor_ && editor_->path() == path);
    }
    if (!failures.isEmpty()) {
        QMessageBox::warning(this, tr("Labels"),
                             tr("These songs could not be changed:") + QStringLiteral("\n\n") +
                                 failures.join(QLatin1Char('\n')));
    } else if (anyOpen) {
        statusBar()->showMessage(tr("Labels changed. Save to keep them."), 8000);
    }
}

void MainWindow::toggleFavourite(const std::filesystem::path& path) {
    changeSongTags({path}, [](const std::vector<std::string>& tags) {
        auto result = tags;
        const std::string fav{zub::tags::kFavourite};
        if (const auto it = std::ranges::find(result, fav); it != result.end())
            result.erase(it);
        else
            result.insert(result.begin(), fav);
        return result;
    });
    updateLabelActions(); // a failed toggle must not leave the ★ flipped
}

void MainWindow::editLabels(const std::vector<std::filesystem::path>& paths) {
    std::vector<std::vector<std::string>> songs;
    QStringList known = model_->labels();
    for (const auto& path : paths) {
        std::optional<zub::SongMetadata> meta;
        if (editor_ && editor_->path() == path) {
            if (auto parsed = zub::parseSong(editor_->content()))
                meta = std::move(*parsed);
        } else if (const int row = model_->rowOf(path); row >= 0) {
            meta = model_->song(row)->meta;
        }
        songs.push_back(meta ? zub::tags::parse(meta->value("tags")) : std::vector<std::string>{});
        for (const std::string& tag : songs.back()) {
            const QString label = toQString(tag);
            if (tag != zub::tags::kFavourite && !known.contains(label))
                known << label;
        }
    }
    if (songs.empty())
        return;
    LabelsDialog dialog(known, songs, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    changeSongTags(paths,
                   [&dialog](const std::vector<std::string>& tags) { return dialog.apply(tags); });
}

std::vector<std::filesystem::path> MainWindow::selectedSongPaths() const {
    std::vector<std::filesystem::path> paths;
    for (const QModelIndex& index : listPage_->table()->selectionModel()->selectedRows()) {
        if (const auto* song = model_->song(proxy_->mapToSource(index).row()))
            paths.push_back(song->path);
    }
    return paths;
}

void MainWindow::showTableMenu(const QPoint& position) {
    QTableView* table = listPage_->table();
    const QModelIndex index = table->indexAt(position);
    if (!index.isValid())
        return;
    if (!table->selectionModel()->isRowSelected(index.row(), {}))
        table->selectRow(index.row());
    const std::vector<std::filesystem::path> paths = selectedSongPaths();
    if (paths.empty())
        return;
    const bool one = paths.size() == 1;
    QMenu menu(this);
    QAction* open =
        menu.addAction(QIcon::fromTheme(QStringLiteral("document-open")), tr("Open Song"));
    open->setEnabled(one);
    menu.setDefaultAction(open);
    menu.addSeparator();
    updateLabelActions(); // they take the selection
    menu.addAction(favouriteAction_);
    menu.addAction(labelsAction_);
    QAction* books =
        menu.addAction(QIcon::fromTheme(QStringLiteral("list-add")), tr("Add to Songbooks…"));
    books->setEnabled(one && !songbookRoot_.empty());
    menu.addSeparator();
    QAction* copy = menu.addAction(QIcon::fromTheme(QStringLiteral("edit-copy")),
                                   tr("Copy \"Artist/Title\"", "the input name of a song"));
    QAction* copyPath = menu.addAction(tr("Copy &Path"));
    QAction* folder = menu.addAction(QIcon::fromTheme(QStringLiteral("folder-open")),
                                     tr("Show &in Folder"));
    folder->setVisible(one);
    menu.addSeparator();
    listMoveAction_->setVisible(one);
    menu.addAction(listMoveAction_);
    menu.addAction(listDeleteAction_);
    // The model may be reset or re-sorted while the menu is open.
    const QPersistentModelIndex row(index);
    QAction* chosen = menu.exec(table->viewport()->mapToGlobal(position));
    listMoveAction_->setVisible(true); // hidden for several rows: F2 must keep working
    if (chosen == open) {
        if (row.isValid())
            openSong(row);
    } else if (chosen == books) {
        addToSongbooks(paths.front(), false);
    } else if (chosen == copyPath) {
        QStringList files;
        for (const auto& path : paths)
            files << QDir::toNativeSeparators(toQString(path));
        QGuiApplication::clipboard()->setText(files.join(QLatin1Char('\n')));
    } else if (chosen == folder) {
        showInFolder(paths.front());
    } else if (chosen == copy) {
        // The name a songbook's \input uses: relative to the song's collection.
        QStringList names;
        for (const auto& path : paths)
            names << toQString(path.parent_path().filename()) + QLatin1Char('/') +
                         toQString(path.stem());
        QGuiApplication::clipboard()->setText(names.join(QLatin1Char('\n')));
    }
}

void MainWindow::updateMarkChecked() {
    // Searched in the document: cheap enough for every keystroke of a song-sized text.
    const bool marked = onSongTab() && onSongPage() && !editor_->textEdit()->isReadOnly() &&
                        !changesAction_->isChecked() &&
                        !editor_->textEdit()
                             ->document()
                             ->find(QStringLiteral("% TODO: ") + toQString(zub::todo::kNotChecked))
                             .isNull();
    markCheckedAction_->setEnabled(marked);
    markCheckedButton_->setVisible(marked);
}

void MainWindow::clearTidyChanges() {
    tidyList_->clear();
    tidyPanel_->hide();
}

void MainWindow::showChanges(bool show) {
    if (!editor_)
        return;
    if (show) {
        diffView_->setTexts(editor_->baselineContent(), editor_->content(), noChangesText());
        editorArea_->setCurrentWidget(diffView_);
    } else {
        editorArea_->setCurrentWidget(editor_);
    }
    updateSongActions();
}

QString MainWindow::noChangesText() const {
    return editor_ && editor_->isNew() ? tr("No changes since the import")
                                       : tr("No unsaved changes");
}

void MainWindow::refreshChanges() {
    if (editor_ && changesAction_->isChecked())
        diffView_->setTexts(editor_->baselineContent(), editor_->content(), noChangesText());
}

void MainWindow::jumpToLine(int line) {
    if (!editor_)
        return;
    tabs_->setCurrentIndex(0);         // the line is in the song
    changesAction_->setChecked(false); // the editor must be showing
    editor_->goToLine(line);
}

void MainWindow::updateWindowTitle() {
    if (!editor_) {
        setWindowModified(false);
        setWindowTitle(listTitle_);
        return;
    }
    // "[*]" is replaced by Qt with a marker while the window is modified.
    setWindowTitle(editor_->windowTitle() + QStringLiteral("[*] — ") +
                   QApplication::applicationDisplayName());
    setWindowModified(anyModified());
}

void MainWindow::refreshSongMetadata(SongEditor* editor, const std::string& content) {
    auto meta = zub::parseSong(content);
    if (!meta) {
        statusBar()->showMessage(
            tr("%1: the song header has a problem: %2")
                .arg(toQString(editor->path().filename()), toQString(meta.error())),
            8000);
        return;
    }
    editor->setWindowTitle(toQString(zub::latex::toDisplayText(meta->title)));
    if (editor == editor_) {
        updateSongPath();
        updateWindowTitle();
    }
    auto todos = zub::todo::notes(content);
    auto scores = zub::songbook::referencedFiles(content);
    if (!model_->updateSong(editor->path(), *meta, todos, scores)) {
        // A new song's first save: it joins the table now.
        model_->addSong({editor->path(), inputNameOf(editor), std::move(*meta), std::move(todos),
                         std::move(scores),
                         zub::collectionOf(songbookRoot_, editor->path()).value_or("chords")});
        updateLanguageFilter();
    }
}

void MainWindow::createPreview() {
    preview_ = new PreviewPane(this);
    previewRunner_ = new PreviewRunner(this);

    connect(previewRunner_, &PreviewRunner::started, preview_, &PreviewPane::showBuilding);
    connect(previewRunner_, &PreviewRunner::finished, preview_, &PreviewPane::showResult);
    connect(preview_, &PreviewPane::rebuildRequested, this, [this] { requestPreview(true); });
    connect(preview_, &PreviewPane::documentClassChanged, this, [this](const QString& name) {
        QSettings{}.setValue(previewClassKey, name);
        requestPreview();
    });
    connect(preview_, &PreviewPane::errorActivated, this,
            [this](const QString& inputName, int line) {
                // Only if the error belongs to the song that is open now.
                SongEditor* editor = editor_;
                if (editor && toQString(inputNameOf(editor)) == inputName)
                    jumpToLine(line);
            });

    // One work dir per running instance: two instances building in the same dir would
    // overwrite each other's files. The first instance gets the shared dir (and keeps
    // LilyPond's cache between sessions); others get their own.
    QString cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (cache.isEmpty())
        cache = QDir(QDir::tempPath()).filePath(QApplication::applicationName());
    QDir().mkpath(cache);
    previewLock_ =
        std::make_unique<QLockFile>(QDir(cache).filePath(QStringLiteral("preview.lock")));
    previewLock_->setStaleLockTime(0);
    const QString dirName = previewLock_->tryLock(0)
                                ? QStringLiteral("preview")
                                : QStringLiteral("preview-%1").arg(QApplication::applicationPid());
    previewWorkDir_ = toPath(QDir(cache).absoluteFilePath(dirName));
    // The score preview's work dir follows the same rule.
    scoreDirs_.workDir = toPath(QDir(cache).absoluteFilePath(
        dirName == QStringLiteral("preview")
            ? QStringLiteral("score")
            : QStringLiteral("score-%1").arg(QApplication::applicationPid())));
    scoreDirs_.playbackDir = toPath(QDir(cache).absoluteFilePath(QStringLiteral("playback")));
    scoreDirs_.soundsDir = toPath(QDir(cache).absoluteFilePath(QStringLiteral("sounds")));
}

QString MainWindow::libraryPathText(const std::filesystem::path& path) const {
    const auto relative = path.lexically_relative(songbookRoot_);
    return relative.empty() || *relative.begin() == ".." ? toQString(path) : toQString(relative);
}

void MainWindow::updateSongPath() {
    if (!editor_) {
        pathLabel_->setPath({}, {});
        return;
    }
    pathLabel_->setPath(libraryPathText(editor_->path()) + pathSuffix_,
                        QDir::toNativeSeparators(toQString(editor_->path())));
}

void MainWindow::showInFolder(const std::filesystem::path& file) {
    // The folder in the file manager (selecting the file itself would need D-Bus on Linux).
    QDesktopServices::openUrl(QUrl::fromLocalFile(toQString(file.parent_path())));
}

void MainWindow::showPathMenu(const QPoint& at) {
    if (!editor_)
        return;
    QMenu menu(this);
    const bool onDisk = !editor_->isNew();
    if (onDisk)
        menu.addAction(showInFolderAction_);
    QAction* copyPath =
        menu.addAction(QIcon::fromTheme(QStringLiteral("edit-copy")), tr("Copy &Path"));
    QAction* copyName = menu.addAction(tr("Copy \"Artist/Title\"", "the input name of a song"));
    if (onDisk) {
        menu.addSeparator();
        menu.addAction(moveSongAction_);
        menu.addAction(deleteSongAction_);
    }
    QAction* chosen = menu.exec(at);
    if (!editor_)
        return;
    if (chosen == copyPath)
        QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(toQString(editor_->path())));
    else if (chosen == copyName)
        QGuiApplication::clipboard()->setText(toQString(inputNameOf(editor_)));
}

namespace {

// A songbook that \inputs some of the songs: what Delete or Move changes in it.
struct BookUse {
    std::filesystem::path file;
    QString name;       // shown: the book's file name without .tex
    std::string text;   // as read (a write checks it is unchanged)
    bool locked = false;
    bool unsavedLatex = false; // its LaTeX tab has unsaved edits: not written
};

// The books naming one of `names` in an \input (`commented`: a `% \input{X}` too, which keeps a
// taken-out song's place and follows a move).
std::vector<BookUse> booksUsing(const std::filesystem::path& root,
                                const std::vector<std::string>& names, const QString& unsavedBook,
                                bool commented) {
    std::vector<BookUse> uses;
    for (const auto& relative : zub::bookfile::findBooks(root)) {
        const auto file = root / relative;
        auto text = zub::readTextFile(file);
        if (!text)
            continue;
        const auto inputs = zub::bookfile::inputs(*text);
        if (std::ranges::none_of(names, [&](const std::string& name) {
                int found = 0;
                if (commented)
                    (void)zub::songfiles::renameInput(*text, name, name, &found);
                return found > 0 || std::ranges::find(inputs, name) != inputs.end();
            }))
            continue;
        BookUse use;
        use.file = file;
        use.name = toQString(relative.stem());
        use.locked = zub::bookfile::readSettings(*text).locked;
        use.unsavedLatex = toQString(relative) == unsavedBook;
        use.text = std::move(*text);
        uses.push_back(std::move(use));
    }
    return uses;
}

// An artist folder (songs/<collection>/<Artist>) left empty by a move or delete goes too; never
// a non-empty one, never a collection's own folder.
void removeIfEmpty(const std::filesystem::path& root, const std::filesystem::path& folder) {
    std::error_code ec;
    if (folder.parent_path().parent_path().lexically_normal() !=
        (root / "songs").lexically_normal())
        return;
    if (std::filesystem::is_directory(folder, ec) && std::filesystem::is_empty(folder, ec))
        std::filesystem::remove(folder, ec);
}

} // namespace

void MainWindow::afterBooksWritten() {
    // The Songbooks page reads its book again (unless its LaTeX tab holds unsaved edits: that
    // book was not written), Home's cards follow.
    if (songbooksPage_->bookWithUnsavedLatex().isEmpty())
        songbooksPage_->reloadList();
    homeTimer_->start();
}

bool MainWindow::deleteSongs(const std::vector<std::filesystem::path>& paths) {
    if (paths.empty() || songbookRoot_.empty())
        return false;
    // The open song is closed first, the usual way (its unsaved edits and new scores asked
    // about): from then on only files on disk are involved. Reopened if the delete is cancelled.
    std::optional<std::filesystem::path> reopen;
    if (editor_ && std::ranges::find(paths, editor_->path()) != paths.end()) {
        reopen = editor_->path();
        if (!closeSong())
            return false;
    }
    const auto cancelled = [&] {
        if (reopen)
            openExistingSong(*reopen);
        return false;
    };
    // What goes: each song with its own scores; where they are \input.
    struct Doomed {
        std::filesystem::path song;
        std::string name;
        std::vector<std::filesystem::path> files; // the song first
    };
    std::vector<Doomed> doomed;
    int scoreCount = 0;
    for (const auto& path : paths) {
        Doomed d{path, inputNameOfPath(path), {path}};
        for (const auto& score : zub::songfiles::ownScores(songbookRoot_, path)) {
            d.files.push_back(score);
            ++scoreCount;
        }
        doomed.push_back(std::move(d));
    }
    std::vector<std::string> names;
    for (const auto& d : doomed)
        names.push_back(d.name);
    auto books = booksUsing(songbookRoot_, names, songbooksPage_->bookWithUnsavedLatex(), false);
    QStringList kept; // books that keep the song: locked, or with unsaved LaTeX
    int changing = 0;
    for (const auto& book : books) {
        if (book.locked || book.unsavedLatex)
            kept << book.name;
        else
            ++changing;
    }

    QString question;
    const bool single = paths.size() == 1;
    if (single) {
        const int row = model_->rowOf(paths.front());
        const QString title = row >= 0 ? model_->index(row, SongTableModel::Title).data().toString()
                                       : toQString(paths.front().stem());
        const QString artist =
            row >= 0 ? model_->index(row, SongTableModel::Artist).data().toString() : QString();
        question = artist.isEmpty() ? tr("Delete \"%1\"?").arg(title)
                                    : tr("Delete \"%1\" (%2)?").arg(title, artist);
    } else {
        question = tr("Delete %n song(s)?", nullptr, static_cast<int>(paths.size()));
    }
    QStringList details;
    QString line =
        scoreCount == 0 ? (single ? tr("The file goes to the trash")
                                  : tr("The files go to the trash"))
        : single        ? tr("The file and its %n score(s) go to the trash", nullptr, scoreCount)
                        : tr("The files and their %n score(s) go to the trash", nullptr, scoreCount);
    if (changing > 0)
        line += tr("; removed from %n songbook(s)", nullptr, changing);
    details << line + QLatin1Char('.');
    if (!kept.isEmpty())
        details << tr("These songbooks keep it and will not build: %1.")
                       .arg(kept.join(QStringLiteral(", ")));
    QMessageBox box(QMessageBox::Warning, tr("Delete Song"), question, QMessageBox::Cancel, this);
    box.setObjectName(QStringLiteral("deleteSongBox"));
    box.setInformativeText(details.join(QLatin1Char('\n')));
    QPushButton* remove = box.addButton(tr("Delete"), QMessageBox::DestructiveRole);
    box.setDefaultButton(QMessageBox::Cancel); // Delete then Enter must not delete
    box.exec();
    if (box.clickedButton() != remove)
        return cancelled();

    // Qt makes the trash folder only inside an existing data folder (~/.local/share): a fresh
    // home may not have it yet.
    QDir().mkpath(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation));
    // Song by song, its files to the trash; the songbooks then lose the songs that went.
    std::vector<std::string> gone;
    QStringList failed;
    for (const auto& d : doomed) {
        for (const auto& file : d.files) {
            std::error_code ec;
            if (std::filesystem::exists(file, ec) && !QFile::moveToTrash(toQString(file))) {
                failed << libraryPathText(file);
                if (file == d.song)
                    break; // the song stays: its scores too
            }
        }
        std::error_code ec;
        if (!std::filesystem::exists(d.song, ec)) {
            gone.push_back(d.name);
            removeIfEmpty(songbookRoot_, d.song.parent_path());
            forgetSong(songbookRoot_, d.song); // no more under Continue editing
        }
    }
    QStringList notChanged;
    int removedFrom = 0;
    for (const auto& book : books) {
        if (book.locked || book.unsavedLatex)
            continue;
        const auto now = zub::readTextFile(book.file);
        auto parsed = zub::bookfile::parse(book.text);
        if (!now || *now != book.text || !parsed) {
            notChanged << book.name;
            continue;
        }
        std::string text = book.text;
        bool problem = false;
        for (std::size_t e = 0; e < parsed->environments.size(); ++e) {
            auto songs = parsed->environments[e].songs();
            const auto before = songs.size();
            std::erase_if(songs, [&](const std::string& name) {
                return std::ranges::find(gone, name) != gone.end();
            });
            if (songs.size() == before)
                continue;
            auto edited = zub::bookfile::setSongs(text, e, songs);
            if (!edited) {
                problem = true;
                break;
            }
            text = std::move(*edited);
            parsed = zub::bookfile::parse(text); // the positions moved
            if (!parsed) {
                problem = true;
                break;
            }
        }
        if (problem) {
            notChanged << book.name;
            continue;
        }
        if (text == book.text)
            continue; // its \input stood outside the song lists
        if (!zub::writeTextFileAtomic(book.file, text)) {
            notChanged << book.name;
            continue;
        }
        ++removedFrom;
    }
    reloadSongbook();
    afterBooksWritten();
    if (!failed.isEmpty())
        QMessageBox::warning(this, tr("Delete Song"),
                             tr("Could not move these to the trash: %1. They were not deleted, "
                                "and their songs stay in the songbooks.")
                                 .arg(failed.join(QStringLiteral(", "))));
    if (gone.empty())
        return false;
    QString message =
        gone.size() == 1 && single
            ? tr("Deleted %1 (in the trash)").arg(libraryPathText(paths.front()))
            : tr("Deleted %n song(s) (in the trash)", nullptr, static_cast<int>(gone.size()));
    if (removedFrom > 0)
        message += tr("; removed from %n songbook(s)", nullptr, removedFrom);
    if (!notChanged.isEmpty())
        message += tr("; not changed: %1").arg(notChanged.join(QStringLiteral(", ")));
    statusBar()->showMessage(message, 10000);
    return true;
}

bool MainWindow::moveSong(std::filesystem::path path) { // a copy: the editor may go
    if (songbookRoot_.empty())
        return false;
    // The open song is closed first, the usual way (unsaved edits and new scores asked about):
    // the move then works on the files as they are on disk, and the song opens again after.
    const bool open = editor_ && editor_->path() == path;
    if (open && !closeSong())
        return false;
    const auto done = [&](bool moved, const std::filesystem::path& at) {
        if (open)
            openExistingSong(at);
        return moved;
    };
    const auto text = zub::readTextFile(path);
    const auto collection = zub::collectionOf(songbookRoot_, path);
    if (!text || !collection)
        return done(false, path);
    // The credited artists' folders first (as Import asks), then the collection's others.
    const std::string current = toUtf8(path.parent_path().filename());
    std::vector<zub::songimport::ArtistFolder> folders;
    if (const auto meta = zub::parseSong(*text))
        folders = zub::songimport::artistFolders(songbookRoot_, meta->value("by"), *collection);
    std::erase_if(folders, [&](const auto& f) { return f.folder == current; });
    std::vector<std::string> others;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(
             songbookRoot_ / "songs" / pathFromUtf8(*collection), ec)) {
        const std::string name = toUtf8(entry.path().filename());
        if (entry.is_directory(ec) && name != current &&
            std::ranges::none_of(folders, [&](const auto& f) { return f.folder == name; }))
            others.push_back(name);
    }
    std::ranges::sort(others);
    for (const auto& name : others)
        folders.push_back({name, name, true});
    if (folders.empty())
        folders.push_back({current, current, true}); // something to edit
    const auto folder = askArtistFolder(this, folders, tr("Move Song"));
    if (!folder || *folder == current)
        return done(false, path);
    const auto plan = zub::songfiles::planMove(songbookRoot_, path, *text, *folder);
    if (!plan) {
        QMessageBox::warning(this, tr("Move Song"),
                             tr("%1 Nothing was changed.").arg(toQString(plan.error())));
        return done(false, path);
    }
    auto books = booksUsing(songbookRoot_, {plan->oldName},
                            songbooksPage_->bookWithUnsavedLatex(), true);
    QStringList kept;
    for (const auto& book : books)
        if (book.locked || book.unsavedLatex)
            kept << book.name;
    if (!kept.isEmpty()) {
        QMessageBox box(QMessageBox::Warning, tr("Move Song"),
                        tr("These songbooks will still use %1 and will not build: %2.")
                            .arg(toQString(plan->oldName), kept.join(QStringLiteral(", "))),
                        QMessageBox::Cancel, this);
        QPushButton* move = box.addButton(tr("Move"), QMessageBox::AcceptRole);
        box.setDefaultButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() != move)
            return done(false, path);
    }

    // The files, undone on a failure. Each target is looked at again right before its rename
    // (rename would replace a file that appeared since the plan).
    std::vector<const zub::songfiles::Rename*> renamed;
    const auto newDir = plan->files.front().to.parent_path();
    const bool newFolder = !std::filesystem::exists(newDir, ec);
    std::filesystem::create_directories(newDir, ec);
    QString failure;
    for (const auto& rename : plan->files) {
        if (std::filesystem::exists(rename.to, ec)) {
            failure = tr("%1 exists already.").arg(libraryPathText(rename.to));
            break;
        }
        std::filesystem::rename(rename.from, rename.to, ec);
        if (ec) {
            failure = tr("%1 could not be moved: %2")
                          .arg(libraryPathText(rename.from), toQString(ec.message()));
            break;
        }
        renamed.push_back(&rename);
    }
    if (failure.isEmpty() && plan->songText != *text) {
        if (auto written = zub::writeTextFileAtomic(plan->files.front().to, plan->songText);
            !written)
            failure = toQString(written.error());
    }
    if (!failure.isEmpty()) {
        QStringList stuck; // files the undo could not move back
        for (auto it = renamed.rbegin(); it != renamed.rend(); ++it) {
            std::filesystem::rename((*it)->to, (*it)->from, ec);
            if (ec)
                stuck << libraryPathText((*it)->to);
        }
        if (newFolder)
            removeIfEmpty(songbookRoot_, newDir);
        QMessageBox::warning(this, tr("Move Song"),
                             stuck.isEmpty()
                                 ? tr("%1 Nothing was changed.").arg(failure)
                                 : tr("%1 These files could not be moved back: %2.")
                                       .arg(failure, stuck.join(QStringLiteral(", "))));
        reloadSongbook();
        return done(false, stuck.isEmpty() ? path : plan->files.front().to);
    }
    removeIfEmpty(songbookRoot_, path.parent_path());
    // The songbooks' \input follow, where they may be written.
    QStringList notChanged;
    int renamedIn = 0;
    for (const auto& book : books) {
        if (book.locked || book.unsavedLatex)
            continue;
        const auto now = zub::readTextFile(book.file);
        if (!now || *now != book.text) {
            notChanged << book.name;
            continue;
        }
        const std::string edited =
            zub::songfiles::renameInput(book.text, plan->oldName, plan->newName);
        if (edited == book.text)
            continue;
        if (!zub::writeTextFileAtomic(book.file, edited)) {
            notChanged << book.name;
            continue;
        }
        ++renamedIn;
    }
    const auto newPath = plan->files.front().to;
    forgetSong(songbookRoot_, path);
    rememberSong(songbookRoot_, newPath);
    reloadSongbook();
    afterBooksWritten();
    QString message = tr("Moved to %1").arg(toQString(plan->newName));
    if (renamedIn > 0)
        message += tr("; renamed in %n songbook(s)", nullptr, renamedIn);
    if (!notChanged.isEmpty())
        message += tr("; not changed: %1").arg(notChanged.join(QStringLiteral(", ")));
    statusBar()->showMessage(message, 10000);
    return done(true, newPath);
}

std::string MainWindow::inputNameOf(const SongEditor* editor) const {
    return inputNameOfPath(editor->path());
}

std::string MainWindow::inputNameOfPath(const std::filesystem::path& path) const {
    // songs/<collection>/Artist/Title.tex -> "Artist/Title"
    const std::string collection = zub::collectionOf(songbookRoot_, path).value_or("chords");
    const auto relative =
        path.lexically_relative(songbookRoot_ / "songs" / collection).replace_extension();
    const auto u8 = relative.generic_u8string();
    return {u8.begin(), u8.end()};
}

QUrl MainWindow::wishSearchUrl(const HomeWish& wish) const {
    const QString text =
        wishSearchText(wish.text, wish.name, tr("chords", "a word of a web search"));
    return QUrl(QStringLiteral("https://www.google.com/search?q=") +
                QString::fromLatin1(QUrl::toPercentEncoding(text)));
}

void MainWindow::fulfilPendingWish(const std::filesystem::path& path) {
    if (!pendingWish_ || pendingWish_->song != path || songbookRoot_.empty())
        return;
    const HomeWish wish = pendingWish_->wish;
    pendingWish_.reset();
    if (auto done = changeWish(
            wish, [&] { return fulfilWish(songbookRoot_, wish, inputNameOfPath(path)); });
        done)
        statusBar()->showMessage(
            tr("The wish %1 is done.").arg(wishDisplayText(wish.text, wish.name)), 10000);
}

std::expected<void, QString>
MainWindow::changeWish(const HomeWish& wish,
                       const std::function<std::expected<void, QString>()>& change) {
    // One writer at a time: not a book with unsaved LaTeX edits on the Songbooks page.
    const QString busy = songbooksPage_->bookWithUnsavedLatex();
    std::expected<void, QString> result;
    if (!wish.bookId.isEmpty() && wish.bookId == busy)
        result = std::unexpected(tr("%1 has unsaved LaTeX edits on the Songbooks page: save or "
                                    "revert them first.")
                                     .arg(wish.bookTitle));
    else
        result = change();
    if (!result)
        QMessageBox::warning(this, tr("Wishes"), result.error());
    else if (!wish.bookId.isEmpty() && busy.isEmpty())
        songbooksPage_->reloadList(); // its book changed
    homeTimer_->start();
    return result;
}

void MainWindow::onFirstSave(const std::filesystem::path& path, const std::filesystem::path& root) {
    updateSongActions();
    // Not while closing, nor for a song of a library left meanwhile.
    if (closing_ || songbookRoot_.empty() || root != songbookRoot_ ||
        !zub::collectionOf(songbookRoot_, path))
        return;
    addToSongbooks(path, true);
}

void MainWindow::addToSongbooks(const std::filesystem::path& path, bool afterNew) {
    if (songbookRoot_.empty())
        return;
    if (bookAdder_->busy()) {
        statusBar()->showMessage(
            tr("Still adding a song to songbooks: try Add to Songbooks… again in a moment."),
            10000);
        return;
    }
    const int row = model_->rowOf(path);
    const QString title = row >= 0 ? model_->index(row, SongTableModel::Title).data().toString()
                                   : toQString(path.stem());
    const std::string name = inputNameOfPath(path);
    AddToBooksDialog dialog(songbookRoot_, name, title, songbooksPage_->bookWithUnsavedLatex(),
                            this, afterNew);
    if (afterNew && !dialog.anyAvailable())
        return;
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (const auto removals = dialog.removals(); !removals.empty()) {
        QStringList removed;
        QStringList notes;
        BookAdder::remove(name, removals, removed, notes);
        QStringList parts;
        if (!removed.isEmpty())
            parts << tr("Taken out of %1.").arg(removed.join(QStringLiteral(", ")));
        parts << notes;
        statusBar()->showMessage(parts.join(QLatin1Char(' ')), 15000);
        if (!notes.isEmpty() && removed.isEmpty())
            QMessageBox::warning(this, tr("Add to Songbooks"), notes.join(QLatin1Char('\n')));
        if (songbooksPage_->bookWithUnsavedLatex().isEmpty())
            songbooksPage_->reloadList();
        homeTimer_->start();
        if (!dialog.targets().empty())
            takenOutMessage_ = parts.join(QLatin1Char(' ')); // the adder's report replaces it
    }
    const auto targets = dialog.targets();
    if (!targets.empty())
        bookAdder_->add(name, targets);
}

void MainWindow::requestPreview(bool userAsked) {
    SongEditor* editor = editor_;
    if (!editor || songbookRoot_.empty()) {
        previewRunner_->cancel(); // a build for a closed song must not fill the pane
        preview_->clear();
        return;
    }

    std::string content = editor->content();
    // A reference to a score that exists nowhere would fail the build with a LaTeX error.
    for (const std::string& reference : zub::songbook::referencedFiles(content)) {
        const auto resolved = zub::songbook::resolveScoreReference(reference);
        if (!resolved || !scores_->scorePath(*resolved).empty())
            continue;
        const std::string& name = *resolved;
        if (scores_->scoreEditor(name))
            continue;
        previewRunner_->cancel();
        preview_->clear();
        PreviewResult missing;
        missing.inputName = inputNameOf(editor);
        missing.message = tr("The score %1 does not exist: create it, or remove its "
                             "\\lilypondfile line from the song.")
                              .arg(toQString(name));
        preview_->showResult(missing);
        return;
    }
    // Songs build with -shell-escape, so a song is code, and so are its scores. Unknown commands
    // (e.g. from an imported song) are never built automatically, and only after confirmation on
    // Rebuild.
    QString list;
    if (!approveBuild(editor, content, userAsked, &list)) {
        previewRunner_->cancel();
        preview_->clear(); // the PDF shown may be another song's
        PreviewResult blocked;
        blocked.inputName = inputNameOf(editor);
        blocked.message =
            tr("Not built automatically: the song uses %1, which songs normally don't. "
               "Building runs it with full access to your files. Check the song, then "
               "press Rebuild to build it anyway.")
                .arg(list);
        preview_->showResult(blocked);
        return;
    }

    zub::preview::Request request;
    request.songbookRoot = songbookRoot_;
    request.packageDir = packageDir_;
    request.workDir = previewWorkDir_;
    request.inputName = inputNameOf(editor);
    request.collection = zub::collectionOf(songbookRoot_, editor->path()).value_or("");
    request.songContent = std::move(content);
    request.documentClass = toStdString(preview_->documentClass());
    // Unsaved scores are built as they are in their editors.
    request.fileOverrides = scores_->unsavedScores();
    scores_->markPdfBuilt();
    previewRunner_->request(std::move(request));
}

bool MainWindow::approveBuild(SongEditor* editor, const std::string& content, bool askUser,
                              QString* unapprovedList, const QString& yesText,
                              const QString& noText) {
    return approveRisks(songBuildRisks(editor, content), askUser, unapprovedList, yesText, noText);
}

std::vector<MainWindow::RiskSource> MainWindow::songBuildRisks(SongEditor* editor,
                                                               const std::string& content) const {
    std::vector<RiskSource> sources;
    // The song's own commands and what its scores on disk would run, every copy a build could
    // find (zub::songbook::scoreRisks: also calls it cannot check, and files beside a score that
    // stand in for the package's includes).
    auto ownRisks = zub::safety::unknownConstructs(content);
    for (std::string& risk : zub::songbook::scoreRisks(songbookRoot_, editor->path(), content))
        ownRisks.push_back(std::move(risk));
    sources.push_back({editor->path(), {}, std::move(ownRisks)});
    // Files in the library's folders a build could load by name (a probed hyperref.cfg, ...).
    if (auto shadows = zub::songbook::texinputsShadows(songbookRoot_); !shadows.empty())
        sources.push_back({songbookRoot_, {}, std::move(shadows)});
    // Scores open in an editor are built as they are there (unsaved ones from override/).
    for (const std::string& reference : zub::songbook::referencedFiles(content)) {
        const auto resolved = zub::songbook::resolveScoreReference(reference);
        if (!resolved)
            continue; // reported by scoreRisks
        const SongEditor* score = scores_->scoreEditor(*resolved);
        if (!score)
            continue;
        RiskSource source{score->path(), toQString(*resolved),
                          zub::safety::lilypondRisks(score->content())};
        if (!source.risks.empty())
            sources.push_back(std::move(source));
    }
    return sources;
}

bool MainWindow::approveRisks(const std::vector<RiskSource>& sources, bool askUser,
                              QString* unapprovedList, const QString& yesText,
                              const QString& noText, bool forScore) {
    QStringList unapproved;
    std::vector<std::pair<std::filesystem::path, std::string>> toApprove;
    for (const RiskSource& source : sources) {
        const std::set<std::string>& approved = approvedConstructs_[source.key];
        for (const std::string& construct : source.risks) {
            if (approved.contains(construct))
                continue;
            toApprove.emplace_back(source.key, construct);
            unapproved << (source.label.isEmpty() ? QString()
                                                  : source.label + QStringLiteral(": ")) +
                              toQString(construct);
        }
    }
    if (unapproved.isEmpty())
        return true;
    const QString list = unapproved.join(QStringLiteral(", "));
    if (unapprovedList)
        *unapprovedList = list;
    bool build = false;
    if (askUser) {
        QMessageBox box(
            QMessageBox::Warning, forScore ? tr("Build this score?") : tr("Build this song?"),
            forScore ? tr("This score uses code that scores normally don't: %1").arg(list)
                     : tr("This song uses commands that songs normally don't: %1").arg(list),
            QMessageBox::Yes | QMessageBox::Cancel, this);
        if (!yesText.isEmpty())
            box.button(QMessageBox::Yes)->setText(yesText);
        if (!noText.isEmpty())
            box.button(QMessageBox::Cancel)->setText(noText);
        box.setDefaultButton(QMessageBox::Cancel);
        build = box.exec() == QMessageBox::Yes;
    }
    if (!build)
        return false;
    for (const auto& [key, construct] : toApprove)
        approvedConstructs_[key].insert(construct);
    return true;
}

namespace {

// The converter's file name (chords_converter.exe on Windows).
QString converterFileName() {
#ifdef Q_OS_WIN
    return QStringLiteral("chords_converter.exe");
#else
    return QStringLiteral("chords_converter");
#endif
}

bool usableConverter(const QString& path) {
    const QFileInfo info(path);
    // Absolute only: PATH may contain "." or empty entries.
    return !path.isEmpty() && info.isAbsolute() && info.isFile() && info.isExecutable();
}

} // namespace

std::filesystem::path MainWindow::builtInConverter() const {
    // Built from the external/chords_converter submodule and put next to the app by CMake
    // (in the build dir, and by cmake --install).
    const QString path = QDir(QApplication::applicationDirPath()).filePath(converterFileName());
    return usableConverter(path) ? toPath(path) : std::filesystem::path{};
}

QString MainWindow::noPackageText() const {
    return tr("No package to build the songs with: this app has no copy of the zubuvzpevnik "
              "package (external/zubuvzpevnik-package: git submodule update --init).");
}

std::filesystem::path MainWindow::bundledPackage() const {
    // Installed next to the app by cmake --install (share/zpevnikar/zubuvzpevnik), else, for a
    // program run from its build dir (the app, the tests), the external/zubuvzpevnik-package
    // submodule of the source tree it was built from. Never for an installed copy: on another
    // machine anyone could create the build machine's path (D:/a/... on Windows) and put code
    // there that builds run under -shell-escape.
    const QString appDir = QApplication::applicationDirPath();
    QStringList candidates{
        QDir(appDir).filePath(QStringLiteral("../share/zpevnikar/zubuvzpevnik"))};
#ifdef ZUB_BUNDLED_PACKAGE_DIR
    const QString fromBuild = QDir(QStringLiteral(ZUB_BUILD_DIR)).relativeFilePath(appDir);
    if (QDir::isRelativePath(fromBuild) && !fromBuild.startsWith(QLatin1String("..")))
        candidates << QStringLiteral(ZUB_BUNDLED_PACKAGE_DIR);
#endif
    for (const QString& candidate : candidates) {
        const auto path = toPath(QDir::cleanPath(candidate));
        if (zub::package::isPackage(path))
            return path;
    }
    return {};
}

void MainWindow::openSettings() {
    SettingsDialog::State state;
    QSettings settings;
    state.language = settings.value(languageKey).toString();
    state.colorScheme = appearance::key(appearance::stored());
    const SoundTools tools = findSoundTools();
    state.soundfont = toQString(tools.soundfont);
    state.soundfontChosen = !settings.value(soundfontKey).toString().isEmpty() &&
                            state.soundfont == settings.value(soundfontKey).toString();
    state.package = toQString(packageDir_);
    state.appImage = !desktopintegration::appImage().isEmpty();
    state.menuEntry = desktopintegration::enabled();
    state.keepBuildFiles = buildfiles::keep();
    state.buildFilesBytes = buildFilesSize();
    state.deleteBuildFiles = [this] { return deleteBuildFiles(); };
    state.gitInstalled = !gitprocess::program().isEmpty() && !songbookRoot_.empty();
    state.gitRepository = !songbookRoot_.empty() && zub::git::isRepository(songbookRoot_);
    state.showGitPage = settings.value(showGitPageKey, true).toBool();

    SettingsDialog dialog(state, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (dialog.colorScheme() != state.colorScheme) { // at once, no restart
        const auto scheme = appearance::fromKey(dialog.colorScheme());
        appearance::store(scheme);
        appearance::apply(scheme);
    }
    if (dialog.language() != state.language) {
        settings.setValue(languageKey, dialog.language());
        QMessageBox::information(this, tr("Language"),
                                 tr("The language changes when %1 is started again.")
                                     .arg(QApplication::applicationDisplayName()));
    }
    if (dialog.soundfontChanged()) {
        if (dialog.soundfont().isEmpty())
            settings.remove(soundfontKey);
        else
            settings.setValue(soundfontKey, dialog.soundfont());
        scores_->updateSoundAvailability();
    }
    if (state.appImage && dialog.menuEntry() != state.menuEntry) {
        desktopintegration::setEnabled(dialog.menuEntry());
        const bool done = dialog.menuEntry()
                              ? desktopintegration::install(desktopintegration::appImage(),
                                                            desktopintegration::bundled()) !=
                                    desktopintegration::Result::Failed
                              : desktopintegration::remove();
        if (!done)
            QMessageBox::warning(this, tr("Settings"),
                                 tr("The application menu entry %1 could not be changed.")
                                     .arg(desktopintegration::entryPath()));
    }
    if (dialog.showGitPage() != state.showGitPage) {
        settings.setValue(showGitPageKey, dialog.showGitPage());
        updateGitPage();
    }
    if (dialog.keepHistory()) {
        auto* init = new GitRunner(this);
        connect(init, &GitRunner::finished, this,
                [this, init, root = songbookRoot_](const GitRunner::Result& result) {
                    init->deleteLater();
                    if (!result.ok) {
                        QMessageBox::warning(this, tr("Settings"),
                                             tr("git init failed:\n%1")
                                                 .arg(QString::fromUtf8(result.error).trimmed()));
                        return;
                    }
                    if (root == songbookRoot_) {
                        updateGitPage();
                        if (gittrust::isTrusted(root))
                            songDates_->start(root);
                    }
                });
        init->run(QStringLiteral("init"), {zub::git::initCommand(songbookRoot_)});
    }
    if (dialog.keepBuildFiles() != state.keepBuildFiles) {
        buildfiles::setKeep(dialog.keepBuildFiles());
        // A running build drops its own when it ends (the setting is read then).
        if (!dialog.keepBuildFiles())
            deleteBuildFiles();
    }
}

bool MainWindow::gitAvailable() const {
    return !songbookRoot_.empty() && QSettings{}.value(showGitPageKey, true).toBool() &&
           zub::git::isRepository(songbookRoot_) && !gitprocess::program().isEmpty();
}

void MainWindow::updateGitPage() {
    const bool available = gitAvailable();
    activityBar_->setGitVisible(available);
    gitViewAction_->setVisible(available);
    for (QAction* action : gitMenuActions_)
        action->setVisible(available);
    gitPage_->setLibrary(available ? songbookRoot_ : std::filesystem::path());
    if (!available && pages_->currentWidget() == gitPage_)
        switchView(ActivityBar::View::Home);
}

int MainWindow::unsavedFileCount() const {
    int count = 0;
    if (editor_ && editor_->isModified())
        ++count;
    if (editor_)
        for (const SongEditor* score : scores_->scoreEditors())
            if (score->isModified())
                ++count;
    if (!songbooksPage_->bookWithUnsavedLatex().isEmpty())
        ++count;
    return count;
}

bool MainWindow::saveAll() {
    bool ok = true;
    std::vector<SongEditor*> editors;
    if (editor_) {
        editors.push_back(editor_);
        for (SongEditor* score : scores_->scoreEditors())
            editors.push_back(score);
    }
    for (SongEditor* editor : editors) {
        if (!editor->isModified())
            continue;
        if (auto saved = editor->save(); !saved) {
            QMessageBox::warning(this,
                                 editor == editor_ ? tr("Cannot save song") : tr("Cannot save score"),
                                 saved.error());
            ok = false;
        } else if (*saved != SongEditor::SaveResult::Saved) {
            ok = false;
        }
    }
    if (!songbooksPage_->bookWithUnsavedLatex().isEmpty() && !songbooksPage_->saveUnsavedLatex())
        ok = false;
    return ok;
}

qint64 MainWindow::buildFilesSize() const {
    qint64 bytes = buildfiles::size(buildfiles::songbooksDir());
    if (!previewWorkDir_.empty())
        bytes += buildfiles::size(toQString(previewWorkDir_ / "tmp-ly"));
    return bytes;
}

qint64 MainWindow::deleteBuildFiles() {
    if (!previewWorkDir_.empty() && !previewRunner_->isRunning())
        buildfiles::remove(toQString(previewWorkDir_ / "tmp-ly"));
    // While this window builds a book, all stay (the work dir of a build is per book file). A
    // build of another running instance is not known here: it may fail and has to run again.
    if (!songbooksPage_->buildingPdf()) {
        const QDir books(buildfiles::songbooksDir());
        for (const QString& name :
             books.entryList({QStringLiteral("repo-*")}, QDir::Dirs | QDir::NoDotAndDotDot))
            buildfiles::remove(books.filePath(name));
    }
    return buildFilesSize();
}

std::filesystem::path MainWindow::findConverter() const {
    // The built-in converter is the version this app is tested with. ZUB_CONVERTER (an absolute
    // path) overrides it, to try a converter build before its pin is bumped; PATH and
    // ~/.cargo/bin are fallbacks for an app built without it (ZUB_BUILD_CONVERTER=OFF).
    const auto builtIn = builtInConverter();
    QStringList candidates{
        qEnvironmentVariable("ZUB_CONVERTER"),
        builtIn.empty() ? QString{} : toQString(builtIn),
        QStandardPaths::findExecutable(QStringLiteral("chords_converter")),
        // cargo install puts it here, which is not always on PATH for GUI apps
        QDir::home().filePath(QStringLiteral(".cargo/bin/") + converterFileName()),
    };
    for (const QString& candidate : candidates) {
        if (usableConverter(candidate))
            return toPath(candidate);
    }
    return {};
}

std::optional<std::string>
MainWindow::askArtistFolder(QWidget* parent,
                            const std::vector<zub::songimport::ArtistFolder>& folders,
                            const QString& title) {
    // The converter names the folder after the whole credit, which the songbook never does.
    // Filing into an existing folder is the usual case, so only a folder to be made is marked.
    QStringList items;
    for (const auto& choice : folders) {
        const QString folder = toQString(choice.folder);
        items << (choice.exists ? folder : tr("%1 (new folder)").arg(folder));
    }
    bool ok = false;
    const QString answer = QInputDialog::getItem(
        parent, title.isEmpty() ? tr("Artist Folder") : title,
        tr("Which artist folder does the song go in?"), items, 0, true, &ok);
    if (!ok)
        return std::nullopt;
    if (const auto at = items.indexOf(answer); at >= 0)
        return folders[static_cast<std::size_t>(at)].folder;
    // An item edited rather than replaced keeps its mark, which is no part of the name.
    const QString typedName = answer.section(QStringLiteral(" ("), 0, 0).trimmed();
    auto typed = zub::songimport::fileNameOf(toStdString(typedName));
    if (typed.empty())
        return folders.front().folder;
    return typed;
}

void MainWindow::importSongFor(const std::optional<HomeWish>& wish) {
    if (songbookRoot_.empty()) {
        QMessageBox::information(this, tr("Import Song"), tr("Open a song library first."));
        return;
    }
    ImportDialog dialog(findConverter(), builtInConverter(), this);
    if (wish)
        dialog.setWish(wishDisplayText(wish->text, wish->name), wishSearchUrl(*wish));
    const int result = dialog.exec();
    if (result != QDialog::Accepted)
        return;
    const zub::songimport::Imported& imported = dialog.imported();
    const bool tidy = dialog.tidy();

    // A song of several artists goes in one artist's folder, or a duo's: asked, not the
    // converter's folder named after the whole credit.
    std::string inputName = imported.inputName;
    if (const auto meta = zub::parseSong(imported.content)) {
        const auto folders = zub::songimport::artistFolders(songbookRoot_, meta->value("by"));
        const auto slash = inputName.find('/');
        if (!folders.empty() && slash != std::string::npos) {
            const auto folder = askArtistFolder(this, folders);
            if (!folder)
                return;
            inputName = *folder + inputName.substr(slash);
        }
    }

    const auto dest = zub::songimport::destination(songbookRoot_, inputName);
    std::filesystem::path target = dest.path;
    if (const auto existing = zub::songimport::existingSong(songbookRoot_, inputName)) {
        QMessageBox box(QMessageBox::Question, tr("Song already exists"),
                        tr("The song library already has %1.")
                            .arg(toQString(existing->lexically_relative(songbookRoot_))),
                        QMessageBox::Cancel, this);
        box.setInformativeText(tr("Open the existing song, or open the import in its place "
                                  "(nothing is overwritten until you save, and saving asks)?"));
        QPushButton* openExisting = box.addButton(tr("Open Existing"), QMessageBox::AcceptRole);
        QPushButton* importAnyway =
            box.addButton(tr("Import Anyway"), QMessageBox::DestructiveRole);
        box.setDefaultButton(openExisting);
        box.exec();
        if (box.clickedButton() == openExisting) {
            openExistingSong(*existing);
            return;
        }
        if (box.clickedButton() != importAnyway)
            return;
        target = *existing;
    }

    // Only now, with the import accepted, is the open song closed (asking to save).
    if (!closeSong())
        return;
    // Downloaded content is untrusted: it must not inherit "build anyway" approvals given
    // earlier in the session to whatever was at this path.
    approvedConstructs_.erase(target);
    auto* editor = new SongEditor(target, *repository_);
    // Not ready for the songbook until the user says so (Mark Checked): a TODO line under the
    // header, which the song list can filter on.
    editor->openNew(zub::todo::addNotCheckedMark(imported.content));
    const auto meta = zub::parseSong(imported.content);
    const QString title =
        meta ? toQString(zub::latex::toDisplayText(meta->title)) : toQString(target.stem());
    showSong(editor, title, tr(" (imported, not saved)"));
    if (wish)
        pendingWish_ = PendingWish{target, *wish}; // fulfilled by the first save
    QStringList notes;
    for (const std::string& warning : imported.warnings)
        notes << toQString(warning);
    const QString message =
        notes.isEmpty()
            ? tr("Imported %1. Check it, then save with Ctrl+S.").arg(toQString(dest.inputName))
            : notes.join(QStringLiteral(" "));
    statusBar()->showMessage(message, 10000);
    // A separate step on the new editor, so Ctrl+Z shows the raw draft; its message keeps the
    // converter's warnings.
    if (tidy)
        songActions_->startTidy(message);
}

void MainWindow::goToSong() {
    if (songbookRoot_.empty()) {
        chooseSongbookFolder(); // nothing to go to yet
        return;
    }
    std::vector<GoToSongEntry> songs;
    songs.reserve(static_cast<std::size_t>(model_->rowCount()));
    for (int row = 0; row < model_->rowCount(); ++row) {
        if (const auto* song = model_->song(row))
            songs.push_back({model_->index(row, SongTableModel::Title).data().toString(),
                             model_->index(row, SongTableModel::Artist).data().toString(),
                             song->path});
    }
    std::vector<std::filesystem::path> recent;
    for (const auto& relative : rememberedSongs(songbookRoot_))
        recent.push_back(songbookRoot_ / relative); // as the model builds its paths
    GoToSongDialog dialog(std::move(songs), std::move(recent), this);
    if (dialog.exec() == QDialog::Accepted && !dialog.chosen().empty())
        openExistingSong(dialog.chosen());
}

bool MainWindow::openExistingSong(const std::filesystem::path& path) {
    // Already open: keep it as it is (edits, undo history, approvals).
    if (editor_ && editor_->path() == path) {
        noteSongOpenedFrom();
        rememberSong(songbookRoot_, path); // for Home's Continue editing
        editor_->textEdit()->setFocus();
        return true;
    }
    // Load first, so a song that fails to load doesn't cost the open one.
    SongEditor* editor = openEditor(path, {});
    if (!editor)
        return false;
    if (!closeSong()) {
        delete editor;
        return false;
    }
    showSong(editor, {}); // remembers it for Continue editing
    return true;
}

void MainWindow::newSongFor(const std::optional<HomeWish>& wish) {
    if (songbookRoot_.empty()) {
        QMessageBox::information(this, tr("New Song"), tr("Open a song library first."));
        return;
    }
    // The songbook's artists keep their folders (some are named by hand: "SuchySlitr").
    std::map<QString, QString> artistFolders;
    for (int row = 0; row < model_->rowCount(); ++row) {
        const auto* song = model_->song(row);
        if (!song)
            continue;
        const QString artist =
            model_->index(row, SongTableModel::Artist).data().toString().trimmed();
        if (!artist.isEmpty())
            artistFolders.emplace(artist, toQString(song->path.parent_path().filename()));
    }
    NewSongDialog dialog(artistFolders, zub::collections(songbookRoot_), this);
    if (wish) {
        // "PavelDobes/NecoOLasce": the artist's folder and the title's words; any other text
        // is the title.
        const qsizetype slash = wish->name.lastIndexOf(QLatin1Char('/'));
        if (wish->name.isEmpty())
            dialog.setSong(wish->text, {});
        else
            dialog.setSong(splitWords(wish->name.mid(slash + 1)),
                           splitWords(wish->name.left(slash)), wish->name.left(slash));
    }
    if (dialog.exec() != QDialog::Accepted)
        return;
    const std::string inputName = toStdString(dialog.inputName());
    if (const auto existing = zub::songimport::existingSong(songbookRoot_, inputName)) {
        QMessageBox box(QMessageBox::Question, tr("Song already exists"),
                        tr("The song library already has %1.")
                            .arg(toQString(existing->lexically_relative(songbookRoot_))),
                        QMessageBox::Cancel, this);
        QPushButton* openExisting = box.addButton(tr("Open Existing"), QMessageBox::AcceptRole);
        box.setDefaultButton(openExisting);
        box.exec();
        if (box.clickedButton() == openExisting)
            openExistingSong(*existing);
        return;
    }
    if (!closeSong())
        return;
    const auto dest =
        zub::songimport::destination(songbookRoot_, inputName, toStdString(dialog.collection()));
    approvedConstructs_.erase(dest.path); // nothing of an earlier file at this path carries over
    const auto song =
        zub::songimport::newSong(toStdString(dialog.title()), toStdString(dialog.artist()));
    auto* editor = new SongEditor(dest.path, *repository_);
    editor->openNew(song.text);
    showSong(editor, dialog.title(), tr(" (new, not saved)"));
    if (wish)
        pendingWish_ = PendingWish{dest.path, *wish}; // fulfilled by the first save
    editor->setCursorByteOffset(song.cursor);
    statusBar()->showMessage(
        tr("New song %1: write it, then save with Ctrl+S.").arg(toQString(dest.inputName)), 10000);
}
