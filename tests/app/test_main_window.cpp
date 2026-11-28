// MainWindow: the views, the package lookup, the language filter and the papers offer.
#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFileInfo>
#include <QStandardPaths>
#include <QLabel>
#include <QLineEdit>
#include <QHeaderView>
#include <QMenu>
#include <QTest>
#include <QTimer>
#include <memory>
#include <QFile>
#include <QLocale>
#include <QSettings>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QStackedWidget>
#include <QTableView>
#include <QToolButton>
#include <catch2/catch_test_macros.hpp>
#include <zub/core/songheader.hpp>

#include "AppTestAccess.hpp"
#include "BuildFiles.hpp"
#include "DesktopIntegration.hpp"
#include "GoToSongDialog.hpp"
#include "SongListPage.hpp"
#include "PreviewRunner.hpp"
#include "SettingsDialog.hpp"
#include "SongFilterProxy.hpp"
#include "SongTableModel.hpp"
#include "Support.hpp"

using apptest::slurp;
using A = AppTestAccess;
using V = ActivityBar::View;

TEST_CASE("Views: the open song stays open while the other pages are shown", "[app][views]") {
    apptest::Fixture fixture;
    MainWindow w;
    w.resize(1300, 560);
    w.show();
    w.activateWindow(); // the Ctrl+2 shortcut needs the active window
    REQUIRE(QTest::qWaitForWindowActive(&w));
    REQUIRE(A::openSongbook(w, fixture.root()));
    ActivityBar* bar = A::activityBar(w);
    CHECK(!bar->button(V::Song)->isEnabled());

    A::openSong(w, A::proxy(w)->index(0, 0));
    CHECK(A::pages(w)->currentWidget() == A::songPage(w));
    CHECK(bar->button(V::Song)->isEnabled());
    CHECK(bar->button(V::Song)->isChecked());
    SongEditor* editor = A::editor(w);
    REQUIRE(editor != nullptr);
    editor->textEdit()->insertPlainText("% edit\n");

    // To the list: the song stays open, edited.
    bar->button(V::Songs)->click();
    CHECK(A::pages(w)->currentWidget() == A::listPage(w));
    CHECK(A::editor(w) == editor);
    CHECK(editor->isModified());

    // The same song from the list: shown again, not reloaded.
    A::openSong(w, A::proxy(w)->index(0, 0));
    CHECK(A::editor(w) == editor);
    CHECK(A::pages(w)->currentWidget() == A::songPage(w));

    // Songbooks with the song open, and back with Ctrl+2.
    bar->button(V::Songbooks)->click();
    CHECK(A::pages(w)->currentWidget() == static_cast<QWidget*>(A::songbooksPage(w)));
    QTest::keyClick(&w, Qt::Key_2, Qt::ControlModifier);
    CHECK(A::pages(w)->currentWidget() == A::songPage(w));

    // Closing asks (modified); Discard goes to the list with the song selected.
    {
        auto answer = apptest::answerMessageBox(QMessageBox::Discard);
        CHECK(A::closeSong(w));
        REQUIRE(answer.fired());
    }
    CHECK(A::editor(w) == nullptr);
    CHECK(A::pages(w)->currentWidget() == A::listPage(w));
    CHECK(!bar->button(V::Song)->isEnabled());
    CHECK(bar->button(V::Songs)->isChecked());
    CHECK(A::listPage(w)->table()->currentIndex().row() == 0);

    // The settings dialog opens and closes.
    auto settings = apptest::answerDialog<SettingsDialog>([](SettingsDialog* d) { d->reject(); });
    A::openSettings(w);
    CHECK(settings.fired());
}

TEST_CASE("Views: the Edit menu's song keys work on the song page only; Insert Part has the score",
          "[app][views]") {
    apptest::Fixture fixture;
    MainWindow w;
    w.resize(1300, 560);
    w.show();
    w.activateWindow();
    REQUIRE(QTest::qWaitForWindowActive(&w));
    REQUIRE(A::openSongbook(w, fixture.root()));
    A::openSong(w, A::proxy(w)->index(0, 0));
    SongEditor* editor = A::editor(w);
    REQUIRE(editor != nullptr);
    const std::string before = editor->content();
    const auto editAction = [&w](const QString& text) -> QAction* {
        for (QAction* action : w.findChildren<QAction*>())
            if (action->text() == text)
                return action;
        return nullptr;
    };
    QAction* insertChord = editAction(QStringLiteral("Insert Chord"));
    QAction* moveLeft = editAction(QStringLiteral("Move Chord Left"));
    REQUIRE(insertChord != nullptr);
    REQUIRE(moveLeft != nullptr);
    CHECK(insertChord->isEnabled());

    // On the list: the keys no longer reach the hidden song, and Alt+Left is Back's alone.
    A::showView(w, V::Songs);
    CHECK_FALSE(insertChord->isEnabled());
    CHECK_FALSE(moveLeft->isEnabled());
    QTest::keyClick(&w, Qt::Key_A, Qt::AltModifier);
    CHECK(editor->content() == before);
    // The Song menu's keys too (Ctrl+D: the favourite).
    QAction* favourite = editAction(QStringLiteral("&Favourite"));
    REQUIRE(favourite != nullptr);
    CHECK_FALSE(favourite->isEnabled());
    QTest::keyClick(&w, Qt::Key_D, Qt::ControlModifier);
    CHECK(editor->content() == before);
    A::showView(w, V::Song);
    CHECK(insertChord->isEnabled());
    CHECK(favourite->isEnabled());
    CHECK(favourite->toolTip().endsWith(QStringLiteral("(Ctrl+D)"))); // written from the key
    editor->textEdit()->setFocus();
    QTest::keyClick(&w, Qt::Key_D, Qt::ControlModifier);
    REQUIRE(apptest::waitUntil([&] { return editor->content() != before; }));
    CHECK(editor->content().find("fav") != std::string::npos);
    editor->textEdit()->undo();
    REQUIRE(editor->content() == before);

    // Insert Part (Ctrl+P) offers a score among the parts.
    editor->textEdit()->setFocus();
    QTest::keyClick(&w, Qt::Key_P, Qt::ControlModifier);
    QMenu* menu = nullptr;
    REQUIRE(apptest::waitUntil([&] {
        menu = editor->textEdit()->findChild<QMenu*>();
        return menu && menu->isVisible();
    }));
    QStringList items;
    for (QAction* action : menu->actions())
        items << action->text();
    INFO(items.join(QStringLiteral(" | ")).toStdString());
    // Numbered: Ctrl+P, then a digit, the same in every language.
    CHECK(items.value(0) == QStringLiteral("&1  Verse"));
    CHECK(items.indexOf(QStringLiteral("&9  New Score…")) ==
          items.indexOf(QStringLiteral("&8  Instrumental")) + 1);
    const std::string withoutPart = editor->content();
    QTest::keyClick(menu, Qt::Key_1);
    REQUIRE(apptest::waitUntil([&] { return editor->content() != withoutPart; }));
    CHECK(editor->content().find("\\beginverse") != std::string::npos);
}

TEST_CASE("Package: the app builds with its own copy, never with the song library's",
          "[app][package]") {
    apptest::Fixture fixture;
    MainWindow w;
    w.show();
    REQUIRE(A::openSongbook(w, fixture.root()));
    // The fixture's zubuvzpevnik/ has no zubuvzpevnik.sty: not a package checkout. Without the
    // submodule checked out the app has no copy either.
    if (A::packageDir(w).empty())
        SKIP("the bundled package (external/zubuvzpevnik-package) is not checked out");
    CHECK(A::packageDir(w).filename() == "zubuvzpevnik-package");

    // A library with a package checkout of its own still builds with the app's copy: that
    // package would run with the user's rights unchecked.
    apptest::writeFile(fixture / "zubuvzpevnik/zubuvzpevnik.sty", "x");
    apptest::writeFile(fixture / "zubuvzpevnik/scripts/build.sh", "x");
    REQUIRE(A::openSongbook(w, fixture.root()));
    CHECK(A::packageDir(w).filename() == "zubuvzpevnik-package");
}

TEST_CASE("Language filter: a song listing several languages is shown under each", "[app][language]") {
    apptest::Fixture fixture(apptest::Fixture::Extras::Yes);
    MainWindow w;
    w.show();
    REQUIRE(A::openSongbook(w, fixture.root()));
    QComboBox* combo = A::language(*A::listPage(w));
    QStringList items;
    for (int i = 0; i < combo->count(); ++i)
        items << combo->itemText(i);
    INFO(items.join(", ").toStdString());
    CHECK(items.contains("hebrew"));
    CHECK(items.contains("czech"));

    const auto shown = [&](const QString& lang) {
        combo->setCurrentIndex(combo->findData(lang));
        QStringList titles;
        for (int r = 0; r < A::proxy(w)->rowCount(); ++r)
            titles << A::proxy(w)->index(r, SongTableModel::Title).data().toString() + " [" +
                          A::proxy(w)->index(r, SongTableModel::Language).data().toString() + "]";
        return titles;
    };
    const QStringList hebrew = shown("hebrew");
    REQUIRE(hebrew.size() == 1);
    CHECK(hebrew[0] == "Bilingual [czech, hebrew]");
    const QStringList czech = shown("czech");
    CHECK(czech.contains("Bilingual [czech, hebrew]"));
    CHECK(czech.size() > 1);
}

TEST_CASE("Papers: the bar offers the measured papers; Mark writes them, typing closes it",
          "[app][papers]") {
    apptest::Fixture fixture(apptest::Fixture::Extras::Yes);
    MainWindow w;
    w.resize(1200, 800);
    w.show();
    REQUIRE(A::openSongbook(w, fixture.root()));
    REQUIRE(A::openExistingSong(w, fixture / "songs/chords/Test/En.tex"));
    SongEditor* ed = A::editor(w);
    REQUIRE(ed != nullptr);
    const std::string text = ed->content();
    REQUIRE(!zub::songheader::option(text, "pap").has_value());

    zub::songsuggest::Suggestions fits;
    fits.fits = true;
    fits.a4 = zub::songsuggest::Measured{1, true, {}, 0};
    fits.a5 = zub::songsuggest::Measured{1, true, {}, 0};
    A::offerPapers(w, ed, text, fits);
    CHECK(ed->suggestionShown());
    CHECK(!ed->textEdit()->isReadOnly());

    // The text changed since the measurement: no bar.
    ed->hideSuggestion();
    A::offerPapers(w, ed, text + "x", fits);
    CHECK(!ed->suggestionShown());

    A::offerPapers(w, ed, text, fits);
    auto* button = ed->findChild<QWidget*>("suggestionBar")->findChild<QPushButton*>();
    REQUIRE(button != nullptr);
    CHECK(button->text() == "Mark");
    QTest::mouseClick(button, Qt::LeftButton);
    CHECK(!ed->suggestionShown());
    const std::string after = ed->content();
    CHECK(zub::songheader::option(after, "pap") == "a4,a5");
    ed->textEdit()->undo(); // one undo step
    CHECK(ed->content() == text);

    // Typing closes the bar.
    A::offerPapers(w, ed, text, fits);
    CHECK(ed->suggestionShown());
    ed->textEdit()->insertPlainText("z");
    CHECK(!ed->suggestionShown());
    ed->textEdit()->undo();

    ed->textEdit()->document()->setModified(false);

    // The song is marked a4,a5 and a5 no longer fits: the bar offers to take it off.
    REQUIRE(A::openExistingSong(w, fixture / "songs/chords/Abba/OurLastSummer.tex"));
    ed = A::editor(w);
    const std::string marked = ed->content();
    REQUIRE(zub::songheader::option(marked, "pap") == "a4,a5");
    zub::songsuggest::Suggestions tooLong;
    tooLong.a5 = zub::songsuggest::Measured{2, false, {}, 0};
    A::offerPapers(w, ed, marked, tooLong);
    REQUIRE(ed->suggestionShown());
    auto* update = ed->findChild<QWidget*>("suggestionBar")->findChild<QPushButton*>();
    CHECK(update->text() == "Update");
    QTest::mouseClick(update, Qt::LeftButton);
    CHECK(zub::songheader::option(ed->content(), "pap") == "a4");
    ed->textEdit()->document()->setModified(false);
}

TEST_CASE("Build files: kept by default; Settings can drop them after every build",
          "[app][buildfiles]") {
    apptest::Fixture fixture;
    MainWindow w;
    REQUIRE(A::openSongbook(w, fixture.root()));
    CHECK(buildfiles::keep());
    apptest::KeepBuildFiles restore;
    const auto scores = A::previewWorkDir(w) / "tmp-ly";
    const auto book = std::filesystem::path(buildfiles::songbooksDir().toStdString()) / "repo-1";
    const auto makeFiles = [&] {
        apptest::writeFile(scores / "abc.pdf", "score");
        apptest::writeFile(book / "tmp-ly/abc.pdf", "book score");
    };
    makeFiles();

    // Kept: a preview build (no lualatex here: it does not start) leaves them.
    REQUIRE(A::openExistingSong(w, fixture / "songs/chords/Abba/OurLastSummer.tex"));
    REQUIRE(apptest::waitUntil(
        [&] { return A::status(*A::preview(w))->text().contains(QStringLiteral("failed")); },
        5000));
    CHECK(std::filesystem::exists(scores / "abc.pdf"));

    // The dialog shows their size; choosing "build everything again" deletes them.
    QString sizeText;
    const QString size = QLocale().formattedDataSize(A::buildFilesSize(w));
    auto settings = apptest::answerDialog<SettingsDialog>([&](SettingsDialog* d) {
        sizeText = d->findChild<QLabel*>(QStringLiteral("settingsBuildFilesSize"))->text();
        d->findChild<QRadioButton*>(QStringLiteral("settingsRebuildAll"))->setChecked(true);
        d->accept();
    });
    A::openSettings(w);
    REQUIRE(settings.fired());
    INFO(sizeText.toStdString());
    CHECK(sizeText.contains(size));
    CHECK(!buildfiles::keep());
    CHECK(!std::filesystem::exists(scores));
    CHECK(!std::filesystem::exists(book));

    // From now on a preview build drops the scores when it ends.
    apptest::writeFile(scores / "abc.pdf", "score");
    A::requestPreview(w);
    CHECK(apptest::waitUntil([&] { return !std::filesystem::exists(scores); }, 5000));

    // Delete Now, back to keeping them.
    makeFiles();
    auto again = apptest::answerDialog<SettingsDialog>([&](SettingsDialog* d) {
        auto* now = d->findChild<QPushButton*>(QStringLiteral("settingsDeleteBuildFiles"));
        CHECK(now->isEnabled());
        now->click();
        d->findChild<QRadioButton*>(QStringLiteral("settingsKeepBuilds"))->setChecked(true);
        d->accept();
    });
    A::openSettings(w);
    REQUIRE(again.fired());
    CHECK(!std::filesystem::exists(scores));
    CHECK(!std::filesystem::exists(book));
    CHECK(buildfiles::keep());
}

TEST_CASE("Build files: only the app's cache folders are deleted", "[app][buildfiles]") {
    apptest::Fixture fixture;
    MainWindow w;
    const auto cache = std::filesystem::path(buildfiles::cacheDir().toStdString());
    // Accepted: a tmp-ly in the cache, a repo-* in songbooks/.
    apptest::writeFile(cache / "preview/tmp-ly/a", "a");
    CHECK(buildfiles::remove(QString::fromStdString((cache / "preview/tmp-ly").string())));
    CHECK(!std::filesystem::exists(cache / "preview/tmp-ly"));
    const auto book = cache / "songbooks/repo-abc";
    apptest::writeFile(book / "book.tex", "x");
    CHECK(buildfiles::remove(QString::fromStdString(book.string())));
    CHECK(!std::filesystem::exists(book));
    // Links into the cache that point elsewhere are refused.
    const auto target = fixture / "target";
    apptest::writeFile(target / "keep", "k");
    std::filesystem::create_directory_symlink(target, cache / "preview/tmp-ly");
    std::filesystem::create_directory_symlink(target, cache / "songbooks/repo-link");
    CHECK(!buildfiles::remove(QString::fromStdString((cache / "preview/tmp-ly").string())));
    CHECK(!buildfiles::remove(QString::fromStdString((cache / "songbooks/repo-link").string())));
    CHECK(std::filesystem::exists(target / "keep"));
    // A repo-* deeper than songbooks/ is no work dir.
    apptest::writeFile(cache / "songbooks/x/repo-y/f", "f");
    CHECK(!buildfiles::remove(QString::fromStdString((cache / "songbooks/x/repo-y").string())));
    // The links go with the test (they would point nowhere once the fixture is gone).
    std::filesystem::remove(cache / "preview/tmp-ly");
    std::filesystem::remove(cache / "songbooks/repo-link");
    const auto elsewhere = fixture / "tmp-ly";
    apptest::writeFile(elsewhere / "x", "x");
    CHECK(!buildfiles::remove(QString::fromStdString(elsewhere.string())));
    CHECK(std::filesystem::exists(elsewhere / "x"));
    const auto other = std::filesystem::path(buildfiles::cacheDir().toStdString()) / "playback";
    apptest::writeFile(other / "x.wav", "x");
    CHECK(!buildfiles::remove(QString::fromStdString(other.string())));
    CHECK(std::filesystem::exists(other / "x.wav"));
}

TEST_CASE("Converter: ZUB_CONVERTER is the only way to choose one; Settings has no choice",
          "[app][converter]") {
    apptest::Fixture fixture;
    // A remembered converter of older versions is forgotten.
    QSettings().setValue("converter/path", "/usr/bin/true");
    MainWindow w;
    CHECK(!QSettings().contains("converter/path"));
    CHECK(A::findConverter(w).empty()); // empty PATH, nothing next to the test binary

#ifdef Q_OS_WIN
    const auto fake = fixture / "bin/chords_converter.exe"; // runnable by its name there
#else
    const auto fake = fixture / "bin/chords_converter";
#endif
    apptest::writeFile(fake, "#!/bin/sh\n");
    std::filesystem::permissions(fake, std::filesystem::perms::owner_all);
    qputenv("ZUB_CONVERTER", QFile::encodeName(QString::fromStdString(fake.string())));
    CHECK(A::findConverter(w) == fake);
    qputenv("ZUB_CONVERTER", "relative/chords_converter"); // only an absolute path counts
    CHECK(A::findConverter(w).empty());
    qunsetenv("ZUB_CONVERTER");

    bool noConverterRow = false;
    auto settings = apptest::answerDialog<SettingsDialog>([&](SettingsDialog* d) {
        noConverterRow = d->findChild<QWidget*>(QStringLiteral("settingsConverter")) == nullptr;
        d->reject();
    });
    A::openSettings(w);
    REQUIRE(settings.fired());
    CHECK(noConverterRow);
}

TEST_CASE("Desktop: an AppImage puts itself into the application menu", "[app][desktop]") {
    apptest::Fixture fixture;
    namespace di = desktopintegration;
    const QString app = QStringLiteral(ZUB_TEST_DATA_DIR "/../../app");
    di::Source source{app + QStringLiteral("/zpevnikar.desktop"),
                      {{48, app + QStringLiteral("/icons/zpevnikar-48.png")},
                       {256, app + QStringLiteral("/icons/zpevnikar-256.png")}}};
    const auto image = fixture / "Apps/Zpevnikar-1.0-x86_64.AppImage";
    apptest::writeFile(image, "not really an image");
    const QString imagePath = toQString(image);
    const auto entry = [] { return slurp(toPath(di::entryPath())); };

    CHECK(di::install(imagePath, source) == di::Result::Added);
    CHECK(entry().contains("Exec=\"" + image.generic_string() + "\"\n"));
    CHECK(entry().contains("Name=Zpěvníkář\n"));
    const QString data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    CHECK(QFileInfo(data + "/icons/hicolor/256x256/apps/zpevnikar.png").isFile());
    CHECK(di::install(imagePath, source) == di::Result::Unchanged);
    // Moved or updated: the entry follows it.
    const auto moved = fixture / "Zpevnikar-1.1-x86_64.AppImage";
    apptest::writeFile(moved, "newer");
    CHECK(di::install(toQString(moved), source) == di::Result::Updated);
    CHECK(entry().contains("TryExec=" + moved.generic_string() + "\n"));
    CHECK(di::remove());
    CHECK_FALSE(QFileInfo::exists(di::entryPath()));

    // An entry installed otherwise is left alone, also by remove().
    apptest::writeFile(toPath(di::entryPath()), "[Desktop Entry]\nExec=zpevnikar\n");
    CHECK(di::install(imagePath, source) == di::Result::NotOurs);
    CHECK_FALSE(di::remove());
    CHECK(entry() == "[Desktop Entry]\nExec=zpevnikar\n");

    // The Settings choice is shown only when running as an AppImage.
    MainWindow w;
    bool shown = true;
    auto settings = apptest::answerDialog<SettingsDialog>([&](SettingsDialog* d) {
        shown = d->findChild<QCheckBox*>(QStringLiteral("settingsMenuEntry"))->isVisibleTo(d);
        d->reject();
    });
    qunsetenv("APPIMAGE");
    A::openSettings(w);
    REQUIRE(settings.fired());
    CHECK_FALSE(shown);
}

TEST_CASE("Build files: kept scores stay while builds use them; unused ones go after 30 days",
          "[app][buildfiles]") {
    namespace fs = std::filesystem;
    apptest::Fixture fixture;
    const fs::path cache = buildfiles::cacheDir().toStdString();
    const auto old = fs::file_time_type::clock::now() - std::chrono::days{40};
    const auto age = [&](const fs::path& path) { fs::last_write_time(path, old); };
    const std::string used = "6a98dcfd07cdb2219f2e34fffa662cb6";
    const std::string unused = "1a3d62675ec021fe5f95964696f9e4bd";
    const std::string recent = "0228b01b6ac40837d68a17e56ed79309";
    const fs::path scores = cache / "preview/tmp-ly";
    for (const std::string& name : {used + ".pdf", used + "-1.eps", unused + ".pdf", std::string("notes.txt")}) {
        apptest::writeFile(scores / name, "x");
        age(scores / name);
    }
    apptest::writeFile(scores / (recent + ".pdf"), "x");

    buildfiles::keepUsed(QString::fromStdString(scores.string()),
                         "Compiling score tmp-ly/" + used + " with LilyPond executable");
    CHECK(fs::exists(scores / (used + ".pdf")));
    CHECK(fs::last_write_time(scores / (used + "-1.eps")) > old + std::chrono::days{1}); // used now
    CHECK_FALSE(fs::exists(scores / (unused + ".pdf")));
    CHECK(fs::exists(scores / (recent + ".pdf")));
    CHECK(fs::exists(scores / "notes.txt")); // not a score: left alone

    // Work dirs no build changed for long: a book's, another instance's preview; not the one in use.
    const fs::path books = cache / "songbooks";
    for (const char* name : {"repo-old", "repo-new", "repo-busy"})
        apptest::writeFile(books / name / "book.tex", "x");
    apptest::writeFile(cache / "preview-1234/preview.tex", "x");
    apptest::writeFile(cache / "score-1234/score.ly", "x");
    // This instance's own (a second instance's names), however old: never.
    const std::string pid = std::to_string(QCoreApplication::applicationPid());
    apptest::writeFile(cache / ("preview-" + pid) / "preview.tex", "x");
    apptest::writeFile(cache / ("score-" + pid) / "score.ly", "x");
    for (const fs::path& dir :
         {books / "repo-old", books / "repo-busy", cache / "preview-1234", cache / "preview",
          cache / "score-1234", cache / ("preview-" + pid), cache / ("score-" + pid)})
        age(dir);
    buildfiles::pruneWorkDirs(QString::fromStdString((books / "repo-busy").string()));
    CHECK_FALSE(fs::exists(books / "repo-old"));
    CHECK(fs::exists(books / "repo-new"));
    CHECK(fs::exists(books / "repo-busy"));
    CHECK_FALSE(fs::exists(cache / "preview-1234"));
    CHECK_FALSE(fs::exists(cache / "score-1234"));
    CHECK(fs::exists(cache / ("preview-" + pid)));
    CHECK(fs::exists(cache / ("score-" + pid)));
    CHECK(fs::exists(cache / "preview")); // this instance's own
}

TEST_CASE("Scan Songs: opening a song adds its missing fields as placeholders", "[app][scan]") {
    apptest::Fixture fixture(apptest::Fixture::Extras::Yes);
    MainWindow w;
    w.show();
    REQUIRE(A::openSongbook(w, fixture.root()));
    const auto path = fixture / "songs/chords/Test/En.tex";
    const std::string before = slurp(path);
    // As checksongs.py reports it.
    A::songActions(w)->setMetadataFinding(
        path, {{"warn", "missing-recommended", std::nullopt, "missing recommended: tem, tun"},
               {"warn", "bars-without-meter", std::nullopt,
                "measure bars but no met: the first bar shows no meter"},
               {"warn", "gtab-no-fingers", 12, "chord diagram without finger numbers: Am"}});
    REQUIRE(A::openExistingSong(w, path));
    SongEditor* ed = A::editor(w);
    REQUIRE(ed != nullptr);
    CHECK(ed->content() == "\\beginsong{Test En}[\n    by={Test},\n    % tun={},\n    % tem={},\n"
                           "    % met={},\n    lang={english},\n    key={Am},\n]\n" +
                               before.substr(before.find("]\n") + 2));
    CHECK(ed->textEdit()->textCursor().blockNumber() + 1 == 3); // on the first placeholder
    REQUIRE(ed->suggestionShown());
    const QString note = A::suggestionLabel(*ed)->text();
    INFO(note.toStdString());
    CHECK(note.contains(QStringLiteral("tun, tem, met")));
    // The file's line 12, below the three added placeholder lines in the editor.
    CHECK(note.contains(QStringLiteral("line 15: chord diagram without finger numbers: Am")));
    CHECK(slurp(path) == before); // nothing saved
    ed->textEdit()->undo();       // one undo step
    CHECK(ed->content() == before);
    ed->textEdit()->document()->setModified(false);

    // Shown once: opened again, the song stays as it is, and the note no longer says that
    // placeholders were added (the other issues stay until OK).
    REQUIRE(A::closeSong(w));
    REQUIRE(A::openExistingSong(w, path));
    CHECK(A::editor(w)->content() == before);
    REQUIRE(A::editor(w)->suggestionShown());
    const QString again = A::suggestionLabel(*A::editor(w))->text();
    INFO(again.toStdString());
    CHECK_FALSE(again.contains(QStringLiteral("added")));
    CHECK(again.contains(QStringLiteral("line 12: chord diagram without finger numbers: Am")));
}

TEST_CASE("Song list: the right-click menu copies the input name and opens the song",
          "[app][views]") {
    apptest::Fixture fixture;
    MainWindow w;
    w.resize(1300, 560);
    w.show();
    REQUIRE(A::openSongbook(w, fixture.root()));
    QTableView* table = A::listPage(w)->table();
    table->selectRow(0);
    const QPoint at = table->visualRect(A::proxy(w)->index(0, 0)).center();
    // Picks the entry whose text starts with `text` from the menu once it shows.
    const auto pick = [](const QString& text) {
        auto fired = std::make_shared<bool>(false);
        auto* timer = new QTimer;
        QObject::connect(timer, &QTimer::timeout, timer, [timer, text, fired] {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if (!menu)
                return;
            for (QAction* action : menu->actions())
                if (action->text().startsWith(text)) {
                    *fired = true;
                    menu->setActiveAction(action); // chosen like a user does: exec returns it
                    QTest::keyClick(menu, Qt::Key_Return);
                    break;
                }
            timer->deleteLater();
        });
        timer->start(20);
        return fired;
    };
    auto copied = pick(QStringLiteral("Copy"));
    A::showTableMenu(w, at);
    REQUIRE(*copied);
    const QString name = QApplication::clipboard()->text();
    INFO(name.toStdString());
    CHECK(name.count(QLatin1Char('/')) == 1);
    CHECK_FALSE(name.endsWith(QStringLiteral(".tex")));

    // Ctrl+D on the list: the selected song becomes a favourite (written to its file).
    w.activateWindow();
    REQUIRE(QTest::qWaitForWindowActive(&w));
    table->setFocus();
    const auto selected =
        A::model(w)->song(A::proxy(w)->mapToSource(A::proxy(w)->index(0, 0)).row())->path;
    const std::string beforeFavourite = apptest::slurp(selected);
    QTest::keyClick(&w, Qt::Key_D, Qt::ControlModifier);
    REQUIRE(apptest::waitUntil([&] { return apptest::slurp(selected) != beforeFavourite; }));
    CHECK(apptest::slurp(selected).find("fav") != std::string::npos);
    table->selectRow(0);

    auto opened = pick(QStringLiteral("Open Song"));
    A::showTableMenu(w, at);
    REQUIRE(*opened);
    REQUIRE(A::editor(w) != nullptr);
    const auto u8 = A::editor(w)->path().generic_u8string();
    const QString path = QString::fromUtf8(reinterpret_cast<const char*>(u8.data()),
                                           static_cast<qsizetype>(u8.size()));
    CHECK(path.endsWith(name + QStringLiteral(".tex")));
}

TEST_CASE("View menu: the editors' text size, the preview hidden", "[app][views]") {
    apptest::Fixture fixture;
    MainWindow w;
    w.resize(1300, 560);
    w.show();
    REQUIRE(A::openSongbook(w, fixture.root()));
    A::openSong(w, A::proxy(w)->index(0, 0));
    SongEditor* editor = A::editor(w);
    REQUIRE(editor != nullptr);
    const auto action = [&w](const QString& text) -> QAction* {
        for (QAction* a : w.findChildren<QAction*>())
            if (a->text() == text)
                return a;
        return nullptr;
    };
    QAction* bigger = action(QStringLiteral("&Bigger Text"));
    QAction* normal = action(QStringLiteral("&Normal Text Size"));
    QAction* preview = action(QStringLiteral("Show &Preview"));
    REQUIRE(bigger != nullptr);
    REQUIRE(normal != nullptr);
    REQUIRE(preview != nullptr);
    const qreal size = editor->textEdit()->font().pointSizeF();
    bigger->trigger();
    bigger->trigger();
    CHECK(editor->textEdit()->font().pointSizeF() == size + 2);
    normal->trigger();
    CHECK(editor->textEdit()->font().pointSizeF() == size);

    CHECK(preview->isChecked());
    QWidget* pane = A::preview(w)->parentWidget(); // the preview's stack
    REQUIRE(pane != nullptr);
    CHECK(pane->isVisible());
    preview->trigger();
    CHECK_FALSE(pane->isVisible());
    preview->trigger();
    CHECK(pane->isVisible());
}

TEST_CASE("Go to Song: Ctrl+O opens a song by its title; Open Song Library is Ctrl+Shift+O",
          "[app][views]") {
    apptest::Fixture fixture;
    MainWindow w;
    w.resize(1300, 560);
    w.show();
    w.activateWindow();
    REQUIRE(QTest::qWaitForWindowActive(&w));
    REQUIRE(A::openSongbook(w, fixture.root()));
    // The song to go to: one from the list, typed as its title.
    const QModelIndex first = A::proxy(w)->index(0, SongTableModel::Title);
    const QString title = first.data().toString();
    const auto path = A::model(w)->song(A::proxy(w)->mapToSource(first).row())->path;
    auto chosen = apptest::answerDialog<GoToSongDialog>([&](GoToSongDialog* d) {
        auto* search = d->findChild<QLineEdit*>(QStringLiteral("goToSongSearch"));
        search->setText(title);
        QTest::keyClick(search, Qt::Key_Return);
    });
    QTest::keyClick(&w, Qt::Key_O, Qt::ControlModifier);
    REQUIRE(A::editor(w) != nullptr);
    CHECK(A::editor(w)->path() == path);
    CHECK(A::pages(w)->currentWidget() == A::songPage(w));

    bool libraryKey = false;
    for (QAction* action : w.findChildren<QAction*>())
        if (action->text() == QStringLiteral("&Open Song Library…"))
            libraryKey = action->shortcut() == QKeySequence(QStringLiteral("Ctrl+Shift+O"));
    CHECK(libraryKey);
}

TEST_CASE("Song list: Key, Tabs and Labels by default; the header's menu shows the others",
          "[app][views]") {
    apptest::Fixture fixture;
    MainWindow w;
    w.resize(1300, 560);
    w.show();
    REQUIRE(A::openSongbook(w, fixture.root()));
    QTableView* table = A::listPage(w)->table();
    const auto shown = [table] {
        QList<int> columns;
        for (int c = 0; c < SongTableModel::ColumnCount; ++c)
            if (!table->isColumnHidden(c))
                columns << c;
        return columns;
    };
    using M = SongTableModel;
    CHECK(shown() == QList<int>{M::Favourite, M::Title, M::Artist, M::Key, M::Tabs, M::Labels});

    // Tempo switched on from the header's menu: shown, and remembered.
    auto* timer = new QTimer(&w);
    QObject::connect(timer, &QTimer::timeout, timer, [timer] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (!menu)
            return;
        for (QAction* action : menu->actions())
            if (action->text() == QStringLiteral("Tempo")) {
                menu->setActiveAction(action);
                QTest::keyClick(menu, Qt::Key_Return);
            }
        timer->stop();
    });
    timer->start(20);
    emit table->horizontalHeader()->customContextMenuRequested(QPoint(10, 5));
    CHECK(!table->isColumnHidden(M::Tempo));
    CHECK(QSettings().value(QStringLiteral("songList/columns")).toStringList().contains("tempo"));

    // "With TODOs" shows what the notes say.
    CHECK(table->isColumnHidden(M::Todo));
    A::listPage(w)->setShow(SongListPage::Todo);
    CHECK(!table->isColumnHidden(M::Todo));
    A::listPage(w)->setShow(SongListPage::All);
    CHECK(table->isColumnHidden(M::Todo));
    QSettings().remove(QStringLiteral("songList/columns"));
}
