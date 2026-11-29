// A song's file: where it is (the song toolbar's path, the list's File column), Move Song…
// (another artist folder, its scores and the songbooks' \input follow) and Delete Song… (to the
// trash with its scores, out of the songbooks).
#include "AppTestAccess.hpp"
#include "SongTableModel.hpp"
#include "Support.hpp"

#include <QApplication>
#include <QDir>
#include <QIcon>
#include <QMenu>
#include <QInputDialog>
#include <QMessageBox>
#include <QStyleFactory>
#include <QTest>
#include <QTimer>
#include <QTranslator>
#include <catch2/catch_test_macros.hpp>
#include <zub/core/bookfile.hpp>

using A = AppTestAccess;
using apptest::has;
using apptest::slurp;

namespace {

const char* const book = "\\documentclass[chorded]{velkyzpevnik}\n"
                         "\\begin{document}\n"
                         "\\begin{songs}{obsah}\n"
                         "    \\input{Test/Cz}\n"
                         "    \\input{Test/En}\n"
                         "\\end{songs}\n"
                         "\\end{document}\n";

struct Window {
    explicit Window(apptest::Fixture& f) : fixture(f) {
        apptest::writeFile(fixture / "songbooks/mine/mine.tex", book);
        window.resize(1200, 800);
        window.show();
        REQUIRE(A::openSongbook(window, fixture.root()));
    }
    std::vector<std::string> inputs(const char* relative) {
        return zub::bookfile::inputs(slurp(fixture / relative));
    }
    apptest::Fixture& fixture;
    MainWindow window;
};

bool contains(const std::vector<std::string>& list, const std::string& item) {
    return std::ranges::find(list, item) != list.end();
}

} // namespace

TEST_CASE("Song files: the path on the song toolbar and in the File column", "[app][songfiles]") {
    apptest::Fixture fixture(apptest::Fixture::Extras::Yes);
    Window w(fixture);
    REQUIRE(A::openExistingSong(w.window, fixture / "songs/chords/Test/Cz.tex"));
    CHECK(A::pathLabel(w.window)->path() == QStringLiteral("songs/chords/Test/Cz.tex"));
    // Shown on the song page: the label has its room, the file name is in sight.
    A::showView(w.window, ActivityBar::View::Song);
    CHECK(apptest::waitUntil(
        [&] { return A::pathLabel(w.window)->text().contains(QStringLiteral("Cz.tex")); }));
    SongTableModel* model = A::model(w.window);
    CHECK(model->headerData(SongTableModel::File, Qt::Horizontal).toString() ==
          QStringLiteral("File"));
    const int row = model->rowOf(fixture / "songs/chords/Test/Cz.tex");
    REQUIRE(row >= 0);
    CHECK(model->index(row, SongTableModel::File).data().toString() ==
          QStringLiteral("songs/chords/Test/Cz.tex"));
}

TEST_CASE("Song files: Move Song takes the scores along and renames the songbooks' input",
          "[app][songfiles]") {
    apptest::Fixture fixture(apptest::Fixture::Extras::Yes);
    Window w(fixture);
    const auto old = fixture / "songs/chords/Test/Cz.tex";
    REQUIRE(A::openExistingSong(w.window, old));

    auto folder = apptest::answerInputDialog(QStringLiteral("Nový Interpret"));
    REQUIRE(A::moveSong(w.window, old));
    CHECK(folder.fired());
    // The typed name as the converter spells folders; the score follows, its reference too.
    const auto moved = fixture / "songs/chords/NovyInterpret/Cz.tex";
    CHECK(std::filesystem::exists(moved));
    CHECK(std::filesystem::exists(fixture / "songs/chords/NovyInterpret/Cz.ly"));
    CHECK_FALSE(std::filesystem::exists(old));
    CHECK_FALSE(std::filesystem::exists(fixture / "songs/chords/Test/Cz.ly"));
    CHECK(has(slurp(moved), "\\lilypondfile{NovyInterpret/Cz.ly}"));
    CHECK(std::filesystem::exists(fixture / "songs/chords/Test/En.tex")); // the others stay
    const auto inputs = w.inputs("songbooks/mine/mine.tex");
    CHECK(contains(inputs, "NovyInterpret/Cz"));
    CHECK_FALSE(contains(inputs, "Test/Cz"));
    CHECK(contains(inputs, "Test/En"));
    // The open song is open again at its new place.
    REQUIRE(A::editor(w.window) != nullptr);
    CHECK(A::editor(w.window)->path() == moved);
    CHECK(A::pathLabel(w.window)->path() == QStringLiteral("songs/chords/NovyInterpret/Cz.tex"));
    CHECK(A::model(w.window)->rowOf(moved) >= 0);
    CHECK(A::model(w.window)->rowOf(old) < 0);

    // A locked songbook would keep the old name: asked, and Cancel (the default) moves nothing.
    apptest::writeFile(fixture / "songbooks/locked/locked.tex",
                       zub::bookfile::setLocked(book, true));
    const auto en = fixture / "songs/chords/Test/En.tex";
    {
        auto again = apptest::answerInputDialog(QStringLiteral("Elsewhere"));
        auto warning = apptest::answerMessageBox(QMessageBox::Cancel);
        CHECK_FALSE(A::moveSong(w.window, en));
        CHECK(warning.fired());
    }
    CHECK(std::filesystem::exists(en));
    CHECK_FALSE(std::filesystem::exists(fixture / "songs/chords/Elsewhere"));
}

TEST_CASE("Song files: Delete Song sends the song and its scores to the trash",
          "[app][songfiles]") {
    apptest::Fixture fixture(apptest::Fixture::Extras::Yes);
    Window w(fixture);
    const auto cz = fixture / "songs/chords/Test/Cz.tex";
    const auto en = fixture / "songs/chords/Test/En.tex";

    // Cancel is the default: nothing happens.
    {
        auto cancel = apptest::answerMessageBox(QMessageBox::Cancel);
        CHECK_FALSE(A::deleteSongs(w.window, {cz}));
        CHECK(cancel.fired());
    }
    CHECK(std::filesystem::exists(cz));

    {
        auto confirm = apptest::answerMessageBoxText(QStringLiteral("Delete"));
        REQUIRE(A::deleteSongs(w.window, {cz}));
    }
    CHECK_FALSE(std::filesystem::exists(cz));
    CHECK_FALSE(std::filesystem::exists(fixture / "songs/chords/Test/Cz.ly"));
    CHECK(std::filesystem::exists(fixture / "songs/chords/Test/En.ly")); // another song's
    auto inputs = w.inputs("songbooks/mine/mine.tex");
    CHECK_FALSE(contains(inputs, "Test/Cz"));
    CHECK(contains(inputs, "Test/En"));
    CHECK(A::model(w.window)->rowOf(cz) < 0);

    // The open song with unsaved edits: closed first the usual way (Discard), then asked.
    REQUIRE(A::openExistingSong(w.window, en));
    A::editor(w.window)->textEdit()->insertPlainText(QStringLiteral("x"));
    {
        auto discard = apptest::answerMessageBox(QMessageBox::Discard);
        auto confirm = apptest::answerDialog<QMessageBox>(
            [](QMessageBox* box) {
                for (QAbstractButton* button : box->buttons())
                    if (button->text() == QStringLiteral("Delete"))
                        button->click();
            },
            QStringLiteral("deleteSongBox"));
        REQUIRE(A::deleteSongs(w.window, {en}));
        CHECK(discard.fired());
    }
    CHECK(A::editor(w.window) == nullptr);
    CHECK_FALSE(std::filesystem::exists(en));
    // The emptied artist folder goes too; the collection's folder never.
    CHECK_FALSE(std::filesystem::exists(fixture / "songs/chords/Test/Cz.tex"));
}

TEST_CASE("Song files: several songs deleted; locked books stay as they were",
          "[app][songfiles]") {
    apptest::Fixture fixture(apptest::Fixture::Extras::Yes);
    Window w(fixture);
    const std::string locked = zub::bookfile::setLocked(book, true);
    apptest::writeFile(fixture / "songbooks/locked/locked.tex", locked);
    const auto cz = fixture / "songs/chords/Test/Cz.tex";
    const auto en = fixture / "songs/chords/Test/En.tex";
    QString informative;
    {
        auto confirm = apptest::answerDialog<QMessageBox>(
            [&](QMessageBox* box) {
                informative = box->informativeText();
                for (QAbstractButton* button : box->buttons())
                    if (button->text() == QStringLiteral("Delete"))
                        button->click();
            },
            QStringLiteral("deleteSongBox"));
        REQUIRE(A::deleteSongs(w.window, {cz, en}));
    }
    CHECK(informative.contains(QStringLiteral("locked"))); // named as keeping them
    CHECK_FALSE(std::filesystem::exists(cz));
    CHECK_FALSE(std::filesystem::exists(en));
    const auto inputs = w.inputs("songbooks/mine/mine.tex");
    CHECK_FALSE(contains(inputs, "Test/Cz"));
    CHECK_FALSE(contains(inputs, "Test/En"));
    CHECK(slurp(fixture / "songbooks/locked/locked.tex") == locked); // byte for byte
}

TEST_CASE("Song files: Cancel in Move leaves the song open where it was", "[app][songfiles]") {
    apptest::Fixture fixture(apptest::Fixture::Extras::Yes);
    Window w(fixture);
    const auto cz = fixture / "songs/chords/Test/Cz.tex";
    REQUIRE(A::openExistingSong(w.window, cz));
    {
        auto cancel = apptest::Responder(
            [](QWidget* widget) { return qobject_cast<QInputDialog*>(widget) != nullptr; },
            [](QWidget* widget) { static_cast<QInputDialog*>(widget)->reject(); });
        CHECK_FALSE(A::moveSong(w.window, cz));
        CHECK(cancel.fired());
    }
    REQUIRE(A::editor(w.window) != nullptr);
    CHECK(A::editor(w.window)->path() == cz);
    CHECK(std::filesystem::exists(cz));
    CHECK(contains(w.inputs("songbooks/mine/mine.tex"), "Test/Cz"));
}

// Screenshots for a design review: ZUB_SCREENSHOT_DIR=<folder> zub_app_tests "[.screens]"
// (ZUB_SCREENSHOT_LANG=cs for the Czech texts).
TEST_CASE("Screenshots of the song's file actions", "[.screens]") {
    const QString shots = qEnvironmentVariable("ZUB_SCREENSHOT_DIR");
    if (shots.isEmpty())
        SKIP("ZUB_SCREENSHOT_DIR is not set");
    QDir().mkpath(shots);
    QIcon::setThemeName(QStringLiteral("breeze"));
    if (QStyleFactory::keys().contains(QStringLiteral("Breeze")))
        QApplication::setStyle(QStringLiteral("Breeze"));
    QTranslator translator;
    if (const QString language = qEnvironmentVariable("ZUB_SCREENSHOT_LANG"); !language.isEmpty()) {
        REQUIRE(translator.load(QLocale(language), QStringLiteral("zpevnikar"), QStringLiteral("_"),
                                QStringLiteral(":/i18n")));
        QApplication::installTranslator(&translator);
    }
    const auto save = [&](QWidget* widget, const QString& name) {
        QTest::qWait(200);
        widget->grab().save(QDir(shots).filePath(name + QStringLiteral(".png")));
    };
    apptest::Fixture fixture(apptest::Fixture::Extras::Yes);
    // A song in the folder a wrong import made.
    const auto wrong = fixture / "songs/chords/GlenHansardAndMarketaIrglova/FallingSlowly.tex";
    std::filesystem::create_directories(wrong.parent_path());
    apptest::writeFile(wrong, "\\beginsong{Falling Slowly}[\n    by={Glen Hansard, Markéta "
                              "Irglová},\n]\n\\beginverse\n    \\[C]I don't know you\n\\endverse\n"
                              "\\endsong\n");
    Window w(fixture);
    REQUIRE(A::openExistingSong(w.window, wrong));
    A::showView(w.window, ActivityBar::View::Song);
    save(&w.window, QStringLiteral("files-01-song-path"));
    // The path's menu, as a click on it shows it.
    auto* timer = new QTimer;
    QObject::connect(timer, &QTimer::timeout, timer, [&, timer] {
        if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
            save(menu, QStringLiteral("files-02-path-menu"));
            menu->close();
            timer->deleteLater();
        }
    });
    timer->start(50);
    emit A::pathLabel(w.window)->menuRequested(
        A::pathLabel(w.window)->mapToGlobal(QPoint(0, A::pathLabel(w.window)->height())));
    // The Delete question.
    auto box = apptest::answerDialog<QMessageBox>(
        [&](QMessageBox* b) {
            save(b, QStringLiteral("files-03-delete-question"));
            b->button(QMessageBox::Cancel)->click();
        },
        QStringLiteral("deleteSongBox"));
    A::deleteSongs(w.window, {fixture / "songs/chords/Test/Cz.tex"});
}
