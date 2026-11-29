#pragma once

#include "HomeData.hpp"

#include "ActivityBar.hpp"
#include "ScoreTabs.hpp"

#include <QByteArray>
#include <QMainWindow>
#include <atomic>
#include <memory>
#include <QPoint>
#include <QPointer>
#include <QString>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include <zub/core/scoreregion.hpp>
#include <zub/core/songedit.hpp>
#include <zub/core/songimport.hpp>
#include <zub/core/songtidy.hpp>

class QAction;
class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QLockFile;
class QLineEdit;
class QModelIndex;
class QPoint;
class QSplitter;
class QStackedWidget;
class QTabWidget;
class QTimer;
class QToolBar;
class QToolButton;
class QTableView;
class QWidget;
class DiffView;
class SongListPage;
class PreviewPane;
class PreviewRunner;
class SongEditor;
class SongbookExporter;
class SongbookCheck;
class SongDatesRunner;
class SongbookSorter;
class SongbooksPage;
class BookAdder;
class HomePage;
class PathLabel;
class GitPage;
class QUrl;
class SongFilterProxy;
class SongTableModel;
class SongActions;

namespace KSyntaxHighlighting {
class Repository;
} // namespace KSyntaxHighlighting

class MainWindow : public QMainWindow {
    Q_OBJECT
    friend struct AppTestAccess;

public:
    // The syntax definitions and themes, shared by every editor of the app.
    static KSyntaxHighlighting::Repository& sharedRepository();
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    // Opens the songbook given on the command line, else the remembered one (QSettings); if
    // neither is set or valid, asks for a folder.
    void openInitialSongbook(const QString& commandLinePath);

protected:
    void closeEvent(QCloseEvent* event) override;
    // The mouse's back button anywhere in this window goes back, like in a browser.
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void createMenus();
    void createCentralWidget();
    void chooseSongbookFolder();
    // Ctrl+O: Go to Song, a search over the library's songs (GoToSongDialog).
    void goToSong();
    // The welcome page instead of the song list: at the first start (`path` empty), or with
    // why `path` cannot be opened.
    void showWelcome(const QString& path = {});
    void refreshHome();       // Home's cards from the model, the books and the remembered songs
    void newLibrary();       // New Song Library… (create or git clone), then opens it
    struct OpenOptions {
        bool showErrors = true;    // a message box when the folder is not a songbook
        bool remember = true;      // save it as the songbook for the next start
        bool closeEditors = false; // close open songs (asking to save) once the folder is valid
    };
    bool openSongbook(const std::filesystem::path& root, OpenOptions options);
    void reloadSongbook();
    void updateLanguageFilter();
    // The views of the activity bar: the song list, the open song (Song falls back to the list
    // without one) and the songbooks. Switching keeps the open song open.
    // Shows a view; the one it leaves goes onto the Back history.
    void showView(ActivityBar::View view);
    void switchView(ActivityBar::View view);            // the switch itself, no history
    std::optional<ActivityBar::View> currentView() const; // nullopt before any view is shown
    void openSettings(); // File → Settings…, the bar's gear
    // The Git view: shown for a library that is a git repository (and git installed) unless
    // Settings hides it; never for any other folder.
    bool gitAvailable() const;
    void updateGitPage();
    int unsavedFileCount() const; // the song, its scores, a book's LaTeX with unsaved edits
    bool saveAll();               // saves them all; false when one could not be saved
    // Build files (buildfiles): the song preview's LilyPond scores and the songbooks' work dirs.
    qint64 buildFilesSize() const;
    qint64 deleteBuildFiles(); // what no running build uses; returns buildFilesSize()
    void updateStatus();

    // The open song (one at a time)
    void openSong(const QModelIndex& proxyIndex);
    // Loads `path` into a new editor, warning on failure (nullptr). An empty `title` is taken
    // from the song header, else the file name.
    SongEditor* openEditor(const std::filesystem::path& path, const QString& title);
    // `suffix`: after the path while the song is not on disk (" (new, not saved)").
    void showSong(SongEditor* editor, const QString& title, const QString& suffix = {});
    void updateSongPath(); // the toolbar's path of the open song
    QString libraryPathText(const std::filesystem::path& path) const; // songs/chords/A/T.tex
    void showInFolder(const std::filesystem::path& file);
    void showPathMenu(const QPoint& at); // the toolbar path's menu
    // Delete Song…: the songs to the trash with their own scores, taken out of the songbooks
    // (asked first); false when nothing was deleted.
    bool deleteSongs(const std::vector<std::filesystem::path>& paths);
    // Move Song…: into another artist folder of its collection (asked), with its scores and its
    // \input in the songbooks; false when nothing was moved.
    bool moveSong(std::filesystem::path path);
    void afterBooksWritten(); // the Songbooks page and Home after Delete or Move wrote books
    void importSong() { importSongFor(std::nullopt); }
    // Import… of a Home wish: the dialog names the wish; the first save of the song fulfils it.
    void importSongFor(const std::optional<HomeWish>& wish);
    // Which folder a song credited to several artists goes in (zub::songimport::artistFolders,
    // the likeliest first, preselected). The list can be typed over, for a folder none of them
    // is, named the way the converter names one. nullopt when the user cancels.
    static std::optional<std::string>
    askArtistFolder(QWidget* parent, const std::vector<zub::songimport::ArtistFolder>& folders,
                    const QString& title = {});
    // After the first save of a new song (`path`): its pending wish is fulfilled, then Add to
    // Songbooks asks (not while the app is closing).
    void onFirstSave(const std::filesystem::path& path, const std::filesystem::path& root);
    // The first save of `path`: its pending wish fulfilled (no dialog unless it fails).
    void fulfilPendingWish(const std::filesystem::path& path);
    // A wish change (`change` writes) unless its book has unsaved LaTeX on the Songbooks page; a
    // failure is shown; the page reads a changed book again, Home refreshes.
    std::expected<void, QString>
    changeWish(const HomeWish& wish, const std::function<std::expected<void, QString>()>& change);
    // Add to Songbooks… for the saved song at `path`; `afterNew`: asked by the first save (no
    // dialog when no songbook can take it).
    void addToSongbooks(const std::filesystem::path& path, bool afterNew);
    std::string inputNameOfPath(const std::filesystem::path& path) const; // "Artist/Title"
    QUrl wishSearchUrl(const HomeWish& wish) const;
    void newSong() { newSongFor(std::nullopt); } // File → New Song…: an empty song by hand
    // New Song… of a Home wish: title and artist filled from it; the first save fulfils it.
    void newSongFor(const std::optional<HomeWish>& wish);
    // Shows the song at `path` (already open: kept as it is), closing the open one; false if
    // it could not be loaded or the user kept the open one.
    bool openExistingSong(const std::filesystem::path& path);
    std::filesystem::path findConverter() const;
    std::filesystem::path builtInConverter() const; // empty if the app was built without it
    std::filesystem::path bundledPackage() const;   // the app's copy of the package, or empty
    QString noPackageText() const; // why a build cannot run: no package anywhere
    void saveCurrent();
    bool closeSong();                      // false if the user cancelled
    // Back to the song list from the song page (closing the song) or the Songbooks page; the
    // mouse's back button and Alt+Left.
    // Back (Alt+Left, the mouse's back button, closing a song): to the view shown before, the
    // song only while it is still open; the song list when there is none.
    void goBack();
    bool confirmClose(SongEditor* editor); // asks Save/Discard/Cancel if modified
    bool confirmCloseAll();
    void replaceSongText(const std::string& after); // one undo step in the song editor
    void createSongToolBar();
    void updateSongActions();
    void updateEditState(); // Undo, Redo, Cut, Copy, Paste: from the current editor
    void createEditMenu(); // Edit: chords and parts
    // Ctrl+F / Ctrl+H: the search of the Songs page, or the find bar of the editor in view.
    void showFind(bool replaceMode);
    void moveChord(int direction, zub::songedit::Step step);
    void showPartMenu(); // Edit → Insert Part…, at the cursor

    // Scores (LilyPond): one tab per \lilypondfile of the open song, next to the song.
    // The editor of the current tab: the song's, a score's, or nullptr (no song, or a score
    // tab whose file is missing).
    SongEditor* currentEditor() const;
    bool onSongTab() const;
    bool onSongPage() const; // the song page is the one shown
    void showKeyboardShortcuts();
    void showAbout();
    // What Favourite and Labels… act on: the list's selected songs, or the open song.
    std::vector<std::filesystem::path> labelTargets() const;
    bool allFavourites(const std::vector<std::filesystem::path>& paths) const;
    void setFavourites(const std::vector<std::filesystem::path>& paths, bool favourite);
    void fillPartMenu(QMenu* menu); // Insert Part's entries for the open song
    bool anyModified() const;
    // Labels (the `tags` header option; "fav" = favourite). `change` maps a song's current tags to
    // its new ones. An open song gets the new header in its editor (one undo step, unsaved); any
    // other song is rewritten on disk, if it round-trips, and its table row updated. Returns an
    // error text, empty on success.
    QString writeSongTags(
        const std::filesystem::path& path,
        const std::function<std::vector<std::string>(const std::vector<std::string>&)>& change);
    // Applies `change` to every song, then lists the failures in a message box.
    void changeSongTags(
        const std::vector<std::filesystem::path>& paths,
        const std::function<std::vector<std::string>(const std::vector<std::string>&)>& change);
    void toggleFavourite(const std::filesystem::path& path);
    void editLabels(const std::vector<std::filesystem::path>& paths);
    std::vector<std::filesystem::path> selectedSongPaths() const; // in the song table
    void showTableMenu(const QPoint& position);
    void updateLabelActions(); // enabled state and ★ check of the song toolbar's actions
    void showFavourite(bool favourite); // the toolbar button's star
    void updateMarkChecked(); // enabled while the editor text has the "not checked yet" line
    void showSongbooks(); // the songbook assembler page
    void clearTidyChanges();
    void showChanges(bool show); // the diff of the saved file vs the editor text, or the editor
    void refreshChanges();
    QString noChangesText() const; // the Changes view's text when nothing changed
    void jumpToLine(int line);
    void updateWindowTitle();
    void refreshSongMetadata(SongEditor* editor, const std::string& content);

    // Preview
    void createPreview();
    // Builds the current editor's text; clears the pane without one. A song with commands
    // outside the song format is built only when `userAsked` (Rebuild) and confirmed.
    void requestPreview(bool userAsked = false);
    // Whether the song may be built: it has no commands outside the song format that the user
    // has not approved, or (askUser) the user approves them now (remembered while the song is
    // open). `unapproved` gets the commands that still need approval, comma-separated.
    bool approveBuild(SongEditor* editor, const std::string& content, bool askUser,
                      QString* unapproved = nullptr, const QString& yesText = {},
                      const QString& noText = {});
    // Same rule for score files: the .ly texts a build would run (`texts`: name, content).
    struct RiskSource {
        std::filesystem::path key; // approvals are remembered per file
        QString label;             // shown before the construct when it is not the song
        std::vector<std::string> risks;
    };
    bool approveRisks(const std::vector<RiskSource>& sources, bool askUser, QString* unapproved,
                      const QString& yesText, const QString& noText, bool forScore = false);
    // The risks of the song `content` and of the scores it references (editor text, and the
    // file on disk when that differs).
    std::vector<RiskSource> songBuildRisks(SongEditor* editor, const std::string& content) const;
    std::string inputNameOf(const SongEditor* editor) const; // "Artist/Title"

    SongTableModel* model_ = nullptr;
    SongFilterProxy* proxy_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    SongListPage* listPage_ = nullptr;
    ActivityBar* activityBar_ = nullptr;
    QWidget* songPage_ = nullptr;
    SongbooksPage* songbooksPage_ = nullptr; // the songbook assembler
    GitPage* gitPage_ = nullptr;             // the Git view (a git library only)
    QAction* gitViewAction_ = nullptr;       // View > Git
    std::vector<QAction*> gitMenuActions_;   // Library > Download, Publish, ... (with the page)
    HomePage* homePage_ = nullptr;           // Home: the start page (the welcome panel without a songbook)
    QTimer* homeTimer_ = nullptr;
    BookAdder* bookAdder_ = nullptr;         // Add to Songbooks…
    // Set when the window goes: the startup task skips its later probes.
    std::shared_ptr<std::atomic<bool>> windowGone_ = std::make_shared<std::atomic<bool>>(false);
    QString takenOutMessage_; // the removals of an Apply, shown with its additions
    QAction* addToBooksAction_ = nullptr;    // the song toolbar's Add to Songbooks…
    bool closing_ = false;                   // the window is closing: no more dialogs
    // An imported wish waiting for its song's first save.
    struct PendingWish {
        std::filesystem::path song;
        HomeWish wish;
    };
    std::optional<PendingWish> pendingWish_;
    std::vector<ActivityBar::View> viewHistory_; // the views left, the latest last (Back)
    // Where the open song was opened from (Close Song returns there); nullopt: unknown.
    std::optional<ActivityBar::View> songOpenedFrom_;
    void noteSongOpenedFrom(); // the current view, unless it is the song page            // refreshes Home a moment after the songs changed
    SongbookSorter* songbookSorter_ = nullptr;
    SongbookExporter* songbookExporter_ = nullptr;
    QToolBar* songToolBar_ = nullptr;
    QSplitter* songSplitter_ = nullptr; // editor area | preview
    bool songPageShown_ = false;        // the splitter has been laid out (its state is worth saving)
    QStackedWidget* editorArea_ = nullptr; // {editor, diff view}
    QTabWidget* tabs_ = nullptr;           // song tab (index 0) + one tab per score
    ScoreTabs* scores_ = nullptr;          // the tabs after the song's (LilyPond scores)
    ScoreTabs::Dirs scoreDirs_;            // chosen in createPreview, used for scores_
    QStackedWidget* previewStack_ = nullptr; // {song PDF preview, score preview}
    DiffView* diffView_ = nullptr;
    QWidget* tidyPanel_ = nullptr; // "Tidy changed:" list under the editor area
    QLabel* tidyTitle_ = nullptr; // "Tidy changed:" / "Make Smaller changed:"
    QListWidget* tidyList_ = nullptr;
    SongActions* songActions_ = nullptr;     // Tidy, Make Smaller, Join Lines, Check Song
    QAction* labelsAction_ = nullptr;      // Labels… of the open song
    QAction* favouriteAction_ = nullptr;   // ★ checkable: the open song is a favourite
    QTimer* favouriteTimer_ = nullptr;     // syncs the ★ with the editor text after typing
    QAction* markCheckedAction_ = nullptr; // removes the import's "not checked yet" TODO line
    SongbookCheck* songbookCheck_ = nullptr; // Songs → Check Songs…
    SongDatesRunner* songDates_ = nullptr;   // when the songs were added (git), for the Recent filter
    QAction* changesAction_ = nullptr;
    SongEditor* editor_ = nullptr;      // the open song, if any
    PathLabel* pathLabel_ = nullptr;  // the open song's file (songs/chords/A/T.tex), its menu
    QString pathSuffix_;              // " (new, not saved)" until the first save
    QAction* showInFolderAction_ = nullptr; // Song menu: the open song
    QAction* moveSongAction_ = nullptr;     // Song menu: Move Song… (F2)
    QAction* deleteSongAction_ = nullptr;   // Song menu: Delete Song…
    QAction* listMoveAction_ = nullptr;     // the Songs list: F2 on the selected song
    QAction* listDeleteAction_ = nullptr;   // the Songs list: Delete on the selected songs
    std::vector<QAction*> editActions_;     // Edit menu: enabled while the text can be edited
    std::vector<QAction*> songEditActions_; // ... and only those of the song (chords, parts)
    QAction* closeSongAction_ = nullptr;
    QAction* songViewAction_ = nullptr; // View > The Open Song: only with a song open
    QAction* saveAction_ = nullptr;
    QAction* undoAction_ = nullptr;
    QAction* redoAction_ = nullptr;
    QAction* cutAction_ = nullptr;
    QAction* copyAction_ = nullptr;
    QAction* pasteAction_ = nullptr;
    QAction* newScoreAction_ = nullptr; // Song > New Score…
    QMenu* songMenu_ = nullptr;
    QAction* rebuildPreviewAction_ = nullptr; // View > Rebuild Preview (Ctrl+R): the song's PDF
    // The song toolbar's song-only group (hidden on a score tab) and Mark Checked's button.
    std::vector<QAction*> songOnlyButtons_;
    QAction* markCheckedButton_ = nullptr;
    QAction* changesButton_ = nullptr;
    QAction* findAction_ = nullptr; // Edit > Find (Ctrl+F), also on the song toolbar
    QString listTitle_; // window title on the list page
    // Syntax definitions and themes, shared by all editors (must outlive them).
    // The app's one syntax repository (sharedRepository): it outlives every window and editor,
    // also editors deleted later (a closed song, a closed score tab) and the child widgets that
    // are destroyed after this window's members.
    KSyntaxHighlighting::Repository* repository_;
    PreviewPane* preview_ = nullptr;
    PreviewRunner* previewRunner_ = nullptr;
    std::filesystem::path previewWorkDir_;
    std::unique_ptr<QLockFile> previewLock_; // the work dir is this instance's while held
    // Per song, the unknown commands the user agreed to build anyway (this session only).
    std::map<std::filesystem::path, std::set<std::string>> approvedConstructs_;
    QLabel* countLabel_ = nullptr;
    QToolButton* issuesLabel_ = nullptr; // "⚠ N files with issues": a click lists them

    std::filesystem::path songbookRoot_;
    // The package that builds the songs: the songbook's own (zubuvzpevnik/, a submodule), else
    // the app's bundled copy; empty when neither is there (previews then fail with a message).
    std::filesystem::path packageDir_;
    int issueCount_ = 0;
};
