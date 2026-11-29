// The Git view: hidden unless the library is a git repository and git is installed; with real git
// (the hidden [.tools] cases) Publish commits and pushes to a local bare repository, Download
// fast-forwards, diverged histories are refused in plain words. Never a real server.
#include "AppTestAccess.hpp"
#include "SettingsDialog.hpp"
#include "SongTableModel.hpp"
#include "Support.hpp"

#include <QCheckBox>
#include <QDialog>
#include <QDir>
#include <QIcon>
#include <QStyleFactory>
#include <QTabWidget>
#include <QTest>
#include <QTranslator>
#include <QSettings>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>

using A = AppTestAccess;
using View = ActivityBar::View;

namespace {

// Runs git in `dir` with a fixed identity (the tests' HOME has no git config); returns stdout.
QString git(const std::filesystem::path& dir, const QStringList& arguments) {
    QProcess process;
    process.setWorkingDirectory(toQString(dir));
    process.start(QStringLiteral("git"),
                  QStringList{QStringLiteral("-c"), QStringLiteral("user.name=Other"),
                              QStringLiteral("-c"), QStringLiteral("user.email=o@example.org"),
                              QStringLiteral("-c"), QStringLiteral("commit.gpgsign=false"),
                              QStringLiteral("-c"), QStringLiteral("init.defaultBranch=main")} +
                      arguments);
    REQUIRE(process.waitForFinished(20000));
    INFO(process.readAllStandardError().toStdString());
    REQUIRE(process.exitCode() == 0);
    return QString::fromUtf8(process.readAllStandardOutput()).trimmed();
}

// The fixture as a repository with one commit, pushed to a bare "server" next to it.
struct Library {
    Library() {
        server = std::filesystem::path(toPath(dir.path())) / "server.git";
        git(toPath(dir.path()), {"init", "-q", "--bare", toQString(server)});
        root = fixture.root();
        git(root, {"init", "-q"});
        git(root, {"add", "-A"});
        git(root, {"commit", "-q", "-m", "start"});
        git(root, {"remote", "add", "origin", toQString(server)});
        git(root, {"push", "-q", "-u", "origin", "main"});
    }
    // Another clone of the server, where "someone else" works.
    std::filesystem::path otherClone() {
        const auto other = std::filesystem::path(toPath(dir.path())) / "other";
        if (!std::filesystem::exists(other))
            git(toPath(dir.path()), {"clone", "-q", toQString(server), toQString(other)});
        return other;
    }
    apptest::Fixture fixture;
    QTemporaryDir dir;
    std::filesystem::path root;
    std::filesystem::path server;
};

QTreeWidgetItem* findChange(QTreeWidget* tree, const QString& path) {
    for (int g = 0; g < tree->topLevelItemCount(); ++g)
        for (int i = 0; i < tree->topLevelItem(g)->childCount(); ++i)
            if (tree->topLevelItem(g)->child(i)->data(0, Qt::UserRole).toString() == path)
                return tree->topLevelItem(g)->child(i);
    return nullptr;
}

bool idle(GitPage& page) {
    return !A::gitBusy(page) && A::gitStatusKnown(page);
}

void requireGit() {
    if (QStandardPaths::findExecutable(QStringLiteral("git")).isEmpty())
        SKIP("git is not installed");
}

} // namespace

TEST_CASE("Git page: no git, no page", "[app][git]") {
    // The default run has no git on PATH: a folder with .git still shows no Git view.
    apptest::Fixture fixture;
    std::filesystem::create_directories(fixture / ".git");
    MainWindow window;
    REQUIRE(A::openSongbook(window, fixture.root()));
    CHECK(A::activityBar(window)->button(View::Git)->isHidden());
    CHECK_FALSE(A::gitViewAction(window)->isVisible());
    A::showView(window, View::Git);
    CHECK(A::activityBar(window)->button(View::Home)->isChecked());
}

TEST_CASE("Git page: only for a library that is a repository", "[.tools][app][git]") {
    requireGit();
    apptest::Fixture fixture;
    MainWindow window;
    window.show();
    REQUIRE(A::openSongbook(window, fixture.root()));
    CHECK(A::activityBar(window)->button(View::Git)->isHidden());

    // Settings → Keep history with git: git init, then the page is there.
    auto settings = apptest::answerDialog<SettingsDialog>([](SettingsDialog* dialog) {
        auto* keep = dialog->findChild<QCheckBox*>(QStringLiteral("settingsKeepHistory"));
        REQUIRE(keep);
        REQUIRE(keep->isVisible());
        keep->setChecked(true);
        dialog->accept();
    });
    A::openSettings(window);
    REQUIRE(settings.fired());
    REQUIRE(apptest::waitUntil(
        [&] { return !A::activityBar(window)->button(View::Git)->isHidden(); }, 20000));
    CHECK(std::filesystem::exists(fixture / ".git"));

    // Hidden again by the setting.
    auto hide = apptest::answerDialog<SettingsDialog>([](SettingsDialog* dialog) {
        dialog->findChild<QCheckBox*>(QStringLiteral("settingsShowGitPage"))->setChecked(false);
        dialog->accept();
    });
    A::openSettings(window);
    REQUIRE(hide.fired());
    CHECK(A::activityBar(window)->button(View::Git)->isHidden());
    QSettings{}.remove(QStringLiteral("git/showPage"));
}

TEST_CASE("Git page: publish, download, diverged", "[.tools][app][git]") {
    requireGit();
    Library library;
    MainWindow window;
    window.resize(1200, 800);
    window.show();
    REQUIRE(A::openSongbook(window, library.root));
    REQUIRE_FALSE(A::activityBar(window)->button(View::Git)->isHidden());
    A::showView(window, View::Git);
    GitPage& page = *A::gitPage(window);
    REQUIRE(apptest::waitUntil([&] { return idle(page); }, 20000));
    CHECK(A::gitStatus(page).changes.empty());
    CHECK(A::gitStatus(page).upstream.has_value());

    // A song edited, a song added, a stray file.
    const auto song = library.root / "songs" / "chords" / "Abba" / "OurLastSummer.tex";
    apptest::writeFile(song, apptest::slurp(song) + "% edited\n");
    const auto added = library.root / "songs" / "chords" / "Test" / "Nová píseň.tex";
    std::filesystem::create_directories(added.parent_path());
    apptest::writeFile(added, apptest::slurp(song));
    apptest::writeFile(library.root / "notes.txt", "x\n");
    page.refresh();
    REQUIRE(apptest::waitUntil([&] { return idle(page) && A::gitStatus(page).changes.size() == 3; },
                               20000));
    QTreeWidget* changes = A::gitChanges(page);
    QTreeWidgetItem* edited =
        findChange(changes, QStringLiteral("songs/chords/Abba/OurLastSummer.tex"));
    QTreeWidgetItem* fresh =
        findChange(changes, QStringLiteral("songs/chords/Test/Nová píseň.tex"));
    QTreeWidgetItem* notes = findChange(changes, QStringLiteral("notes.txt"));
    REQUIRE(edited);
    REQUIRE(fresh);
    REQUIRE(notes);
    CHECK(edited->checkState(0) == Qt::Checked);
    CHECK(fresh->checkState(0) == Qt::Checked);
    CHECK(notes->checkState(0) == Qt::Unchecked);
    CHECK(fresh->text(0) == QStringLiteral("Test/Nová píseň"));
    CHECK(A::gitMessage(page)->text().contains(QStringLiteral("Nová píseň")));
    CHECK(A::gitMessage(page)->text().contains(QStringLiteral("Our Last Summer")));
    CHECK(edited->text(0) == QStringLiteral("Our Last Summer – ABBA")); // as in the song list

    // Publish: who commits is asked once (the tests' HOME has no git identity).
    A::gitMessage(page)->setText(QStringLiteral("Two songs"));
    auto identity = apptest::answerDialog<QDialog>(
        [](QDialog* dialog) {
            dialog->findChild<QLineEdit*>(QStringLiteral("gitIdentityName"))
                ->setText(QStringLiteral("Zpěvák"));
            dialog->findChild<QLineEdit*>(QStringLiteral("gitIdentityEmail"))
                ->setText(QStringLiteral("z@example.org"));
            dialog->accept();
        },
        QStringLiteral("gitIdentityDialog"));
    page.publishAction()->trigger();
    REQUIRE(apptest::waitUntil(
        [&] { return identity.fired() && idle(page) && A::gitStatus(page).changes.size() == 1; },
        30000));
    INFO(A::gitErrorText(page)->text().toStdString());
    CHECK(A::gitErrorBar(page)->isHidden());
    CHECK(git(library.server, {"log", "-1", "--format=%s|%an"}) ==
          QStringLiteral("Two songs|Zpěvák"));
    CHECK(A::gitStatus(page).ahead == 0);
    CHECK(A::gitStatus(page).changes.front().path == "notes.txt");
    REQUIRE(apptest::waitUntil([&] { return A::gitHistory(page)->topLevelItemCount() == 2; }));

    // Someone else publishes a song: Download brings it into the library and the song list.
    const auto other = library.otherClone();
    const auto theirs = other / "songs" / "chords" / "Test" / "Jejich.tex";
    std::filesystem::create_directories(theirs.parent_path());
    apptest::writeFile(theirs, apptest::slurp(song));
    git(other, {"add", "-A"});
    git(other, {"commit", "-q", "-m", "theirs"});
    git(other, {"push", "-q"});
    page.downloadAction()->trigger();
    REQUIRE(apptest::waitUntil([&] { return idle(page); }, 30000));
    CHECK(A::gitErrorBar(page)->isHidden());
    CHECK(std::filesystem::exists(library.root / "songs" / "chords" / "Test" / "Jejich.tex"));
    const auto inList = [&](const std::filesystem::path& path) {
        SongTableModel* model = A::model(window);
        for (int row = 0; row < model->rowCount(); ++row)
            if (model->song(row)->path == path)
                return true;
        return false;
    };
    CHECK(apptest::waitUntil([&] { return inList(library.root / "songs" / "chords" / "Test" / "Jejich.tex"); }));

    // Publish downloads first: their new commit and ours join without a merge.
    apptest::writeFile(theirs, apptest::slurp(theirs) + "% theirs again\n");
    git(other, {"commit", "-q", "-am", "theirs again"});
    git(other, {"push", "-q"});
    apptest::writeFile(song, apptest::slurp(song) + "% mine again\n");
    page.refresh();
    REQUIRE(apptest::waitUntil([&] { return idle(page) && A::gitStatus(page).changes.size() == 2; },
                               20000));
    page.publishAction()->trigger();
    REQUIRE(apptest::waitUntil([&] { return idle(page) && A::gitStatus(page).changes.size() == 1; },
                               30000));
    INFO(A::gitErrorText(page)->text().toStdString());
    CHECK(A::gitErrorBar(page)->isHidden());
    CHECK(apptest::has(apptest::slurp(library.root / "songs" / "chords" / "Test" / "Jejich.tex"),
                       "theirs again"));

    // Both sides committed: refused in plain words, nothing merged.
    git(other, {"pull", "-q", "--ff-only"});
    apptest::writeFile(theirs, apptest::slurp(theirs) + "% third\n");
    git(other, {"commit", "-q", "-am", "third"});
    git(other, {"push", "-q"});
    apptest::writeFile(song, apptest::slurp(song) + "% mine third\n");
    page.refresh();
    REQUIRE(apptest::waitUntil([&] { return idle(page) && A::gitStatus(page).changes.size() == 2; },
                               20000));
    A::gitCommitOnly(page)->trigger(); // committed here only
    REQUIRE(apptest::waitUntil([&] { return idle(page) && A::gitStatus(page).ahead == 1; }, 30000));
    page.publishAction()->trigger();
    REQUIRE(
        apptest::waitUntil([&] { return idle(page) && !A::gitErrorBar(page)->isHidden(); }, 30000));
    CHECK(A::gitErrorText(page)->text().contains(QStringLiteral("git tool")));
    // A state now, not just an error: Download is off, the main button only commits.
    CHECK(A::gitStatus(page).ahead == 1);
    CHECK(A::gitStatus(page).behind == 1);
    CHECK_FALSE(page.downloadAction()->isEnabled());
    CHECK(page.publishAction()->text() == QStringLiteral("&Commit"));
    CHECK(A::gitStatusLabel(page)->text().contains(QStringLiteral("git tool")));
}

TEST_CASE("Git page: staged renames and deletions, a first push, the result shown",
          "[.tools][app][git]") {
    requireGit();
    Library library;
    git(library.root, {"config", "user.name", "Zpěvák"});
    git(library.root, {"config", "user.email", "z@example.org"});
    // A branch the server does not have yet: no upstream.
    git(library.root, {"switch", "-q", "-c", "songs"});
    // Renamed and deleted with git itself (staged), as a terminal user would.
    git(library.root, {"mv", "songs/chords/Abba/OurLastSummer.tex", "songs/chords/Abba/Summer.tex"});
    std::string removed;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(library.root / "songs"))
        if (entry.path().extension() == ".tex" && entry.path().filename() != "Summer.tex") {
            removed = toStdString(toQString(entry.path().lexically_relative(library.root)));
            break;
        }
    REQUIRE_FALSE(removed.empty());
    git(library.root, {"rm", "-q", toQString(removed)});

    MainWindow window;
    window.show();
    REQUIRE(A::openSongbook(window, library.root));
    A::showView(window, View::Git);
    GitPage& page = *A::gitPage(window);
    REQUIRE(apptest::waitUntil([&] { return idle(page) && A::gitStatus(page).changes.size() == 2; },
                               20000));
    CHECK_FALSE(A::gitStatus(page).upstream);
    A::gitCommitOnly(page)->trigger();
    REQUIRE(apptest::waitUntil([&] { return idle(page) && A::gitStatus(page).changes.empty(); },
                               30000));
    INFO(A::gitErrorText(page)->text().toStdString());
    CHECK(A::gitErrorBar(page)->isHidden());
    CHECK(A::gitStatusLabel(page)->text().startsWith(QStringLiteral("Committed")));
    const QString files = git(library.root, {"show", "--name-status", "--format=", "HEAD"});
    CHECK(files.contains(QStringLiteral("songs/chords/Abba/Summer.tex")));
    CHECK(files.contains(toQString(removed)));

    // Nothing checked, a commit the server lacks on a branch it does not have: Push, with -u.
    CHECK(page.publishAction()->isEnabled());
    CHECK(page.publishAction()->text() == QStringLiteral("&Push"));
    page.publishAction()->trigger();
    REQUIRE(apptest::waitUntil(
        [&] { return idle(page) && A::gitStatus(page).upstream.has_value(); }, 30000));
    CHECK(A::gitErrorBar(page)->isHidden());
    CHECK(A::gitStatusLabel(page)->text().startsWith(QStringLiteral("Pushed")));
    CHECK(git(library.server, {"log", "-1", "--format=%an", "songs"}) == QStringLiteral("Zpěvák"));
}

TEST_CASE("Git page: a library with hooks runs no git until trusted", "[.tools][app][git]") {
    requireGit();
    Library library;
    git(library.root, {"config", "user.name", "Zpěvák"});
    git(library.root, {"config", "user.email", "z@example.org"});
    // A library copied as a folder, with a hook that leaves a mark when it runs.
    const auto mark = library.root.parent_path() / "hook-ran";
    const auto hook = library.root / ".git" / "hooks" / "pre-commit";
    apptest::writeFile(hook, "#!/bin/sh\ntouch '" + toStdString(toQString(mark)) + "'\n");
    std::filesystem::permissions(hook, std::filesystem::perms::owner_all,
                                 std::filesystem::perm_options::add);
    QSettings{}.remove(QStringLiteral("git/trustedLibraries"));

    MainWindow window;
    window.show();
    REQUIRE(A::openSongbook(window, library.root));
    A::showView(window, View::Git);
    GitPage& page = *A::gitPage(window);
    auto* panel = page.findChild<QWidget*>(QStringLiteral("gitTrustPanel"));
    REQUIRE(panel);
    CHECK(panel->isVisible());
    CHECK(page.findChild<QLabel*>(QStringLiteral("gitTrustText"))
              ->text()
              .contains(QStringLiteral("hook pre-commit")));
    QTest::qWait(500);
    CHECK_FALSE(A::gitStatusKnown(page)); // not even git status ran
    CHECK_FALSE(A::model(window)->hasDates());

    // Trusted: git runs, and so does the library's hook.
    page.findChild<QPushButton*>(QStringLiteral("gitTrust"))->click();
    REQUIRE(apptest::waitUntil([&] { return idle(page); }, 20000));
    CHECK_FALSE(panel->isVisible());
    REQUIRE(apptest::waitUntil([&] { return A::model(window)->hasDates(); }, 20000));
    const auto song = library.root / "songs" / "chords" / "Abba" / "OurLastSummer.tex";
    apptest::writeFile(song, apptest::slurp(song) + "% edited\n");
    page.refresh();
    REQUIRE(apptest::waitUntil([&] { return idle(page) && !A::gitStatus(page).changes.empty(); },
                               20000));
    A::gitCommitOnly(page)->trigger();
    REQUIRE(apptest::waitUntil([&] { return idle(page) && A::gitStatus(page).changes.empty(); },
                               30000));
    CHECK(std::filesystem::exists(mark));

    // A new hook since: asked again.
    apptest::writeFile(library.root / ".git" / "hooks" / "post-merge", "#!/bin/sh\n");
    page.refresh();
    CHECK(panel->isVisible());
    QSettings{}.remove(QStringLiteral("git/trustedLibraries"));
}

TEST_CASE("Git page: a submodule's moved pin is listed, explained and committed",
          "[.tools][app][git]") {
    requireGit();
    Library library;
    git(library.root, {"config", "user.name", "Zpěvák"});
    git(library.root, {"config", "user.email", "z@example.org"});
    // A package repository, added as the library's submodule like zubuvzpevnik/ (the fixture has
    // a folder of that name already).
    const auto package = library.root.parent_path() / "package";
    std::filesystem::create_directories(package);
    git(package, {"init", "-q"});
    apptest::writeFile(package / "a.sty", "one\n");
    git(package, {"add", "-A"});
    git(package, {"commit", "-q", "-m", "one"});
    git(library.root, {"-c", "protocol.file.allow=always", "submodule", "add", "-q",
                       toQString(package), "pkg"});
    git(library.root, {"commit", "-q", "-m", "package"});
    // A new package commit, checked out in the submodule: the pin to bump.
    apptest::writeFile(package / "a.sty", "two\n");
    git(package, {"commit", "-q", "-am", "Strumming switches"});
    const auto sub = library.root / "pkg";
    git(sub, {"-c", "protocol.file.allow=always", "pull", "-q"});
    const QString newCommit = git(sub, {"rev-parse", "HEAD"});
    // Edits inside a submodule are never listed.
    apptest::writeFile(sub / "scratch.txt", "x\n");

    MainWindow window;
    window.show();
    REQUIRE(A::openSongbook(window, library.root));
    A::showView(window, View::Git);
    GitPage& page = *A::gitPage(window);
    REQUIRE(apptest::waitUntil([&] { return idle(page) && A::gitStatus(page).changes.size() == 1; },
                               20000));
    QTreeWidgetItem* moved = findChange(A::gitChanges(page), QStringLiteral("pkg"));
    REQUIRE(moved);
    CHECK(moved->parent()->text(0) == QStringLiteral("Submodules"));
    CHECK(moved->checkState(0) == Qt::Unchecked); // never committed by accident
    A::gitChanges(page)->setCurrentItem(moved);
    auto* diff = page.findChild<QPlainTextEdit*>(QStringLiteral("gitDiff"));
    REQUIRE(apptest::waitUntil([&] { return diff->toPlainText().contains("Strumming switches"); }));
    CHECK(diff->toPlainText().contains(QStringLiteral("forward by 1 commit")));

    moved->setCheckState(0, Qt::Checked);
    CHECK(A::gitMessage(page)->text() == QStringLiteral("pkg submodule"));
    A::gitCommitOnly(page)->trigger();
    REQUIRE(apptest::waitUntil([&] { return idle(page) && A::gitStatus(page).changes.empty(); },
                               30000));
    CHECK(git(library.root, {"rev-parse", "HEAD:pkg"}) == newCommit);

    // Checked out at an older commit (as after a pull that brought a new pin): a warning.
    git(sub, {"checkout", "-q", "HEAD~1"});
    page.refresh();
    REQUIRE(apptest::waitUntil([&] { return idle(page) && A::gitStatus(page).changes.size() == 1; },
                               20000));
    moved = findChange(A::gitChanges(page), QStringLiteral("pkg"));
    REQUIRE(moved);
    A::gitChanges(page)->setCurrentItem(moved);
    REQUIRE(apptest::waitUntil([&] { return diff->toPlainText().contains("pin back"); }));
}

TEST_CASE("Git page: unsaved edits block Publish", "[.tools][app][git]") {
    requireGit();
    Library library;
    MainWindow window;
    window.show();
    REQUIRE(A::openSongbook(window, library.root));
    const auto song = library.root / "songs" / "chords" / "Abba" / "OurLastSummer.tex";
    apptest::writeFile(song, apptest::slurp(song) + "% edited\n");
    REQUIRE(A::openExistingSong(window, song));
    A::editor(window)->textEdit()->insertPlainText(QStringLiteral("x"));
    A::showView(window, View::Git);
    GitPage& page = *A::gitPage(window);
    REQUIRE(apptest::waitUntil([&] { return idle(page) && !A::gitStatus(page).changes.empty(); },
                               20000));
    CHECK(A::gitUnsavedRow(page)->isVisible());
    CHECK_FALSE(page.publishAction()->isEnabled());
    CHECK_FALSE(page.downloadAction()->isEnabled());
}

// Screenshots for a design review (see test_screenshots.cpp): run with
// ZUB_SCREENSHOT_DIR=<folder> zub_app_tests "[.screens],[no-such-tools]" (git needs the real PATH).
TEST_CASE("Screenshots of the Git page", "[.screens]") {
    const QString shots = qEnvironmentVariable("ZUB_SCREENSHOT_DIR");
    if (shots.isEmpty())
        SKIP("ZUB_SCREENSHOT_DIR is not set");
    requireGit();
    QDir().mkpath(shots);
    QIcon::setThemeName(QStringLiteral("breeze"));
    if (QStyleFactory::keys().contains(QStringLiteral("Breeze")))
        QApplication::setStyle(QStringLiteral("Breeze"));
    QTranslator translator;
    if (const QString language = qEnvironmentVariable("ZUB_SCREENSHOT_LANG");
        !language.isEmpty()) {
        REQUIRE(translator.load(QLocale(language), QStringLiteral("zpevnikar"),
                                QStringLiteral("_"), QStringLiteral(":/i18n")));
        QApplication::installTranslator(&translator);
    }
    const auto save = [&](QWidget* widget, const QString& name) {
        QTest::qWait(200);
        widget->grab().save(QDir(shots).filePath(name + QStringLiteral(".png")));
    };
    Library library;
    git(library.root, {"config", "user.name", "Zpěvák"});
    git(library.root, {"config", "user.email", "z@example.org"});
    MainWindow window;
    bool widthSet = false;
    const int asked = qEnvironmentVariableIntValue("ZUB_SCREENSHOT_WIDTH", &widthSet);
    window.resize(widthSet ? asked : 1400, 860);
    window.show();
    REQUIRE(A::openSongbook(window, library.root));
    A::showView(window, View::Git);
    GitPage& page = *A::gitPage(window);
    REQUIRE(apptest::waitUntil([&] { return idle(page); }, 20000));
    save(&window, QStringLiteral("git-01-nothing-changed"));

    const auto song = library.root / "songs" / "chords" / "Abba" / "OurLastSummer.tex";
    std::string text = apptest::slurp(song);
    if (const auto at = text.find('\n', text.size() / 2); at != std::string::npos)
        text.insert(at + 1, "% a new line in the middle\n");
    apptest::writeFile(song, text);
    const auto added = library.root / "songs" / "chords" / "Nohavica" / "Petěrburg.tex";
    std::filesystem::create_directories(added.parent_path());
    apptest::writeFile(added, apptest::slurp(song));
    apptest::writeFile(library.root / "notes.txt", "x\n");
    page.refresh();
    REQUIRE(apptest::waitUntil([&] { return idle(page) && A::gitStatus(page).changes.size() == 3; },
                               20000));
    QTreeWidgetItem* edited =
        findChange(A::gitChanges(page), QStringLiteral("songs/chords/Abba/OurLastSummer.tex"));
    REQUIRE(edited);
    A::gitChanges(page)->setCurrentItem(edited);
    save(&window, QStringLiteral("git-02-changes"));

    A::gitCommitOnly(page)->trigger();
    REQUIRE(apptest::waitUntil([&] { return idle(page) && A::gitStatus(page).ahead == 1; }, 30000));
    save(&window, QStringLiteral("git-03-not-published"));
    A::gitPage(window)->findChild<QTabWidget*>(QStringLiteral("gitTabs"))->setCurrentIndex(1);
    REQUIRE(apptest::waitUntil([&] { return A::gitHistory(page)->topLevelItemCount() == 2; }));
    A::gitHistory(page)->setCurrentItem(A::gitHistory(page)->topLevelItem(0));
    save(&window, QStringLiteral("git-04-history"));
    A::gitPage(window)->findChild<QTabWidget*>(QStringLiteral("gitTabs"))->setCurrentIndex(0);

    // Someone else published meanwhile, and so did we: refused in plain words.
    const auto other = library.otherClone();
    apptest::writeFile(other / "wishes.txt", "Kryl/Bratříčku\n");
    git(other, {"add", "-A"});
    git(other, {"commit", "-q", "-m", "wish"});
    git(other, {"push", "-q"});
    page.publishAction()->trigger();
    REQUIRE(apptest::waitUntil([&] { return idle(page) && !A::gitErrorBar(page)->isHidden(); },
                               30000));
    save(&window, QStringLiteral("git-05-diverged"));

    // A song with unsaved edits.
    REQUIRE(A::openExistingSong(window, song));
    A::editor(window)->textEdit()->insertPlainText(QStringLiteral("x"));
    A::showView(window, View::Git);
    REQUIRE(apptest::waitUntil([&] { return idle(page); }, 20000));
    save(&window, QStringLiteral("git-06-unsaved"));
    A::editor(window)->textEdit()->undo();

    // A library that brings a hook: nothing runs until it is trusted.
    apptest::writeFile(library.root / ".git" / "hooks" / "pre-commit", "#!/bin/sh\n");
    QSettings{}.remove(QStringLiteral("git/trustedLibraries"));
    page.refresh();
    save(&window, QStringLiteral("git-07-trust"));
}
