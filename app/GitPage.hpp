#pragma once

#include "GitRunner.hpp"

#include <QDateTime>
#include <QWidget>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <zub/core/gitrepo.hpp>

class DiffView;
class QAction;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QTabWidget;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

// The Git view (only for a song library that is a git repository): the changed files with a
// diff, Publish (download what the server has, commit the checked files, push) and Download
// (pull --ff-only), the history. Every git command comes from zub::git and runs in GitRunner;
// nothing contacts the server unless the user clicks. No branches, merges or force: when git
// needs those, the page says to finish it in a git tool.
class GitPage : public QWidget {
    Q_OBJECT
    friend struct AppTestAccess;

public:
    struct Hooks {
        std::function<int()> unsavedCount; // open files with unsaved edits
        std::function<bool()> saveAll;     // false when something could not be saved
        std::function<void(const std::filesystem::path&)> openFile; // a double-clicked song
        std::function<void()> libraryChanged; // a download brought new commits
        std::function<void()> committed;      // a commit was made (the songs' dates changed)
        // A song's title and artist for display ("" when the library does not know the file).
        std::function<std::pair<QString, QString>(const std::filesystem::path&)> songTitle;
    };

    GitPage(Hooks hooks, QWidget* parent = nullptr);

    void setLibrary(const std::filesystem::path& root); // empty: none
    void refresh(); // reads the status and the history again (no network)

    QAction* downloadAction() const { return download_; }
    QAction* publishAction() const { return publish_; }
    QAction* commitOnlyAction() const { return commitOnly_; }

signals:
    void trusted(); // the user trusted the library: git may run in it (the dates too)


protected:
    void showEvent(QShowEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    enum class Stage { Identity, Fetch, FastForward, Commit, Push };

    void readStatus();
    void onStatusRead(const GitRunner::Result& result);
    void onLogRead(const GitRunner::Result& result);
    void onDiffRead(const GitRunner::Result& result);
    void onSubmoduleRead(const GitRunner::Result& result); // a moved pin: its commits
    void onAction(const GitRunner::Result& result);

    void fillChanges();
    void updateState();   // the status row, the buttons, the empty and unsaved lines
    void updateMessage(); // the prefilled message, while the user has not typed one
    void showDiff();
    void showCommitFiles();
    void showHistoryDiff();
    void onHistoryDiffRead(const GitRunner::Result& result);
    QString displayName(const std::string& path, const zub::git::Item& info) const;
    bool diverged() const; // both the library and the server have commits the other lacks
    std::vector<zub::git::Change> checkedChanges() const;

    void startPublish(bool push);
    void askIdentity(const QString& knownName, const QString& knownEmail);
    void takeRemoteState(const QByteArray& porcelain); // upstream, ahead, behind from a status
    void showTexts(DiffView* view, std::string before, std::string after);
    static QString pullText(zub::git::PullProblem problem);
    void runStage(Stage stage);
    void finishAction(const QString& message);
    void showError(const QString& text, const QByteArray& details = {});
    void clearError();
    void updateErrorShade(); // the error bar's colour for the palette
    void download();
    void setServer();
    bool busy() const;

    Hooks hooks_;
    std::filesystem::path root_;
    zub::git::Status status_;
    bool statusKnown_ = false;
    bool hasRemote_ = false;
    std::vector<zub::git::Commit> commits_;
    std::map<std::string, bool> choices_; // the user's checks by path, kept across refreshes
    bool messageEdited_ = false;
    bool filling_ = false;

    // The publish in progress.
    bool pushing_ = false;
    bool askingIdentity_ = false;
    std::filesystem::path publishRoot_; // the library the action in progress started in
    QString lastResult_;                // "Pushed", ...: shown until the next action
    zub::git::Change submoduleChange_;  // the moved pin shown in the diff pane
    std::string submoduleHead_;         // its checked-out commit
    std::vector<zub::git::Change> toCommit_;
    QString commitMessage_;

    GitRunner* statusRunner_;
    GitRunner* logRunner_;
    GitRunner* diffRunner_;
    GitRunner* actionRunner_;
    GitRunner* historyRunner_;

    QAction* download_ = nullptr;
    QAction* publish_ = nullptr;
    QAction* commitOnly_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QPushButton* setServer_ = nullptr;
    QToolButton* statusPublish_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QWidget* errorBar_ = nullptr;
    QLabel* errorText_ = nullptr;
    QToolButton* errorDetailsButton_ = nullptr;
    QPlainTextEdit* errorDetails_ = nullptr;
    QLabel* blockedLabel_ = nullptr; // a merge in progress, no branch: everything else hidden
    QWidget* trustPanel_ = nullptr;  // what the library would make git run; nothing runs before
    QLabel* trustText_ = nullptr;
    bool trustedNow_ = true;         // gittrust::isTrusted at the last refresh
    QTabWidget* tabs_ = nullptr;
    QWidget* unsavedRow_ = nullptr;
    QLabel* unsavedLabel_ = nullptr;
    QStackedWidget* changesStack_ = nullptr; // {nothing changed, the list}
    QTreeWidget* changes_ = nullptr;
    DiffView* diff_ = nullptr;
    QLineEdit* message_ = nullptr;
    QToolButton* publishButton_ = nullptr;
    QTreeWidget* history_ = nullptr;
    QListWidget* historyFiles_ = nullptr;
    DiffView* historyDiff_ = nullptr;
};
