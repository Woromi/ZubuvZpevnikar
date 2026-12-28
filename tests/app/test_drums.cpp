// The drum kit in the fretboard's place, New Score for drums, and which score tabs can be closed.
#include "AppTestAccess.hpp"
#include "Appearance.hpp"
#include "DrumKitWidget.hpp"
#include "FretboardWidget.hpp"
#include "ScoreInputBar.hpp"
#include "ScorePreviewPane.hpp"
#include "SongEditor.hpp"
#include "Support.hpp"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTabBar>
#include <QTabWidget>
#include <QTest>
#include <QToolButton>
#include <QTranslator>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <zub/core/scoreregion.hpp>

using A = AppTestAccess;
namespace fs = std::filesystem;

namespace {

constexpr const char* bandScore =
    "\\include \"zubuvzpevnik.ily\"\n"
    "\n"
    "\\score {\n"
    "  <<\n"
    "  \\new TabStaff { { \\tabFullNotation e,4\\6 e\\4 g\\3 r | } }\n"
    "  \\new DrumStaff {\n"
    "    \\drummode {\n"
    "      <bd hh>8 hh sn4 r2 |\n"
    "    }\n"
    "  }\n"
    "  >>\n"
    "}\n";

void write(const fs::path& path, const std::string& text) {
    std::ofstream(path, std::ios::binary) << text;
}

// A song with a guitar and a drum staff in one score, its score tab shown.
struct BandWindow {
    BandWindow() : fixture(apptest::Fixture::Extras::Yes) {
        write(fixture / "songs/chords/Test/Band.ly", bandScore);
        write(
            fixture / "songs/chords/Test/Band.tex",
            "\\beginsong{Band}[by={Test}, cap={2}]\n\n\\lilypondfile{Test/Band.ly}\n\n\\endsong\n");
        window.resize(1500, 900);
        window.show();
        window.activateWindow();
        REQUIRE(QTest::qWaitForWindowActive(&window));
        REQUIRE(A::openSongbook(window, fixture.root()));
        REQUIRE(A::openExistingSong(window, fixture / "songs/chords/Test/Band.tex"));
        A::syncScoreTabs(window);
        REQUIRE(A::scoreTabs(window).size() == 1);
        A::tabs(window)->setCurrentIndex(1);
    }
    auto& tab() { return A::scoreTabs(window)[0]; }
    DrumKitWidget& kit() { return *tab().drumKit; }
    QPlainTextEdit* edit() { return tab().editor->textEdit(); }
    QString text() { return edit()->toPlainText(); }
    void select(const QString& needle) {
        const auto at = text().indexOf(needle);
        REQUIRE(at >= 0);
        QTextCursor c(edit()->document());
        c.setPosition(static_cast<int>(at));
        c.setPosition(static_cast<int>(at + needle.size()), QTextCursor::KeepAnchor);
        edit()->setTextCursor(c);
        QTest::qWait(300); // the kit follows the cursor on a timer
    }
    void go(const QString& needle, int offset = 0) {
        const auto at = text().indexOf(needle);
        REQUIRE(at >= 0);
        QTextCursor c(edit()->document());
        c.setPosition(static_cast<int>(at) + offset);
        edit()->setTextCursor(c);
        edit()->setFocus();
        QTest::qWait(300);
    }
    void click(std::string_view piece) {
        QTest::mouseClick(&kit(), Qt::LeftButton, Qt::NoModifier, kit().pieceCenter(piece));
    }
    ~BandWindow() {
        if (tab().editor)
            edit()->document()->setModified(false);
    }

    apptest::Fixture fixture;
    MainWindow window;
};

using Names = DrumKitWidget::Names;

QToolButton* closeButton(MainWindow& w, int index) {
    QTabBar* bar = A::tabs(w)->tabBar();
    for (const auto side : {QTabBar::LeftSide, QTabBar::RightSide})
        if (auto* button = qobject_cast<QToolButton*>(bar->tabButton(index, side)))
            return button;
    return nullptr;
}

void newScore(MainWindow& w, const QString& part, int instrument) {
    A::tabs(w)->setCurrentIndex(0);
    auto answer = apptest::answerDialog<QDialog>([&](QDialog* d) {
        d->findChild<QLineEdit*>()->setText(part);
        d->findChild<QComboBox*>("newScoreInstrument")->setCurrentIndex(instrument);
        d->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    });
    A::newScore(w);
    REQUIRE(answer.fired());
}

} // namespace

TEST_CASE("Drum kit: every piece can be hit, at any width", "[app][score][drums]") {
    DrumKitWidget kit;
    for (const int width : {400, 640, 1100}) {
        kit.resize(width, kit.sizeHint().height());
        for (const auto& piece : zub::drums::kit()) {
            INFO(width << " " << piece.name);
            CHECK(kit.pieceAt(kit.pieceCenter(piece.name)) == piece.name);
        }
    }
    CHECK(kit.pieceAt({1, 1}).empty());

    // One of a group at a time by hand; loading a chord keeps what it has.
    kit.toggleStaged("hh");
    kit.toggleStaged("bd");
    kit.toggleStaged("hho");
    CHECK(kit.staged() == Names{"bd", "hho"});
    kit.setStaged({"hho", "hh"});
    CHECK(kit.staged() == Names{"hh", "hho"});
}

TEST_CASE("Drum kit: it follows the staff at the cursor, the combo forces it",
          "[app][score][drums]") {
    BandWindow s;
    FretboardWidget* fretboard = s.tab().fretboard;
    QAction* toggle = A::scores(s.window)->fretboardAction();
    s.go("e\\4");
    CHECK(fretboard->isVisible());
    CHECK(!s.kit().isVisible());
    CHECK(toggle->text() == "Fretboard");
    fretboard->stage(1, 3);

    s.go("sn4");
    CHECK(!fretboard->isVisible());
    CHECK(s.kit().isVisible());
    CHECK(toggle->text() == "Drum Kit");
    CHECK(fretboard->staged().empty()); // nothing staged out of sight
    s.click("bd");
    CHECK(s.kit().staged() == Names{"bd"});

    // Forced on a staff it fits, it stays when the cursor moves on.
    auto* combo = s.tab().inputBar->findChild<QComboBox*>("scoreTuning");
    REQUIRE(combo);
    const QString before = s.text();
    combo->setCurrentIndex(static_cast<int>(ScoreInputBar::TuningChoice::Drums));
    s.go("e\\4");
    CHECK(s.kit().isVisible());
    CHECK(s.text() == before);
}

TEST_CASE("Drum kit: staging, inserting, replacing", "[app][score][drums]") {
    BandWindow s;
    s.go("r2 |");
    const QString before = s.text();
    auto* insert = s.tab().inputBar->findChild<QToolButton*>("scoreInsert");
    REQUIRE(insert);

    // Two drums are one chord, in one undo step; the length is the one in force.
    s.click("hh");
    s.click("bd");
    CHECK(s.text() == before);
    CHECK(insert->isEnabled());
    QTest::keyClick(s.edit(), Qt::Key_N, Qt::AltModifier);
    CHECK(s.text().contains("sn4 <bd hh> r2 |"));
    CHECK(s.kit().staged().empty());
    s.edit()->undo();
    CHECK(s.text() == before);

    // Another length; a double-click inserts at once.
    s.go("r2 |");
    s.tab().inputBar->pickLength("8");
    QTest::mouseDClick(&s.kit(), Qt::LeftButton, Qt::NoModifier, s.kit().pieceCenter("cymc"));
    CHECK(s.text().contains("sn4 cymc8 r2 |"));
    s.edit()->undo();
    CHECK(s.text() == before);

    // The selected chord is shown and replaced, its length stays.
    s.select("<bd hh>8");
    CHECK(s.kit().marked() == Names{"bd", "hh"});
    CHECK(s.kit().staged() == Names{"bd", "hh"});
    CHECK(insert->text() == "Replace");
    s.click("hho"); // instead of the closed one
    insert->click();
    CHECK(s.text().contains("<bd hho>8 hh sn4"));
    s.click("hho");
    insert->click();
    CHECK(s.text().contains("bd8 hh sn4"));

    // Escape drops what is staged; the note keys work on the kit.
    s.go("r2 |");
    s.click("sn");
    QTest::keyClick(&s.kit(), Qt::Key_Escape);
    CHECK(s.kit().staged().empty());
    s.kit().setFocus();
    QTest::keyClick(&s.kit(), Qt::Key_8);
    CHECK(s.tab().inputBar->duration() == "8");
}

TEST_CASE("Instruments: a drum staff has nothing to choose", "[app][score][drums]") {
    BandWindow s;
    auto* pane = A::scorePreview(s.window);
    REQUIRE(A::staves(*pane).size() == 2);
    CHECK(!A::staves(*pane)[0].drums);
    CHECK(A::staves(*pane)[1].drums);
    const auto combos = A::instrumentsPopup(*pane)->findChildren<QComboBox*>("scoreInstrument");
    REQUIRE(combos.size() == 2);
    CHECK(combos[0]->isEnabled());
    CHECK(!combos[1]->isEnabled());
    CHECK(pane->staffChoices() == QStringList{"auto", "auto"});
}

TEST_CASE("Score tabs: only a score that goes for good can be closed", "[app][score]") {
    BandWindow s;
    MainWindow& w = s.window;
    CHECK(closeButton(w, 0) == nullptr);
    CHECK(closeButton(w, 1) == nullptr); // the song has it: there is nothing to close
    SongEditor* song = A::editor(w);

    // A new score, discarded: the tab and the song's line go.
    newScore(w, "Drums", 2);
    REQUIRE(A::scoreTabs(w).size() == 2);
    CHECK(A::scoreTabs(w)[1].editor->textEdit()->toPlainText().contains("\\new DrumStaff"));
    CHECK(A::scoreTabs(w)[1].drumKit->isVisible());
    CHECK(song->textEdit()->toPlainText().contains("BandDrums.ly"));
    REQUIRE(closeButton(w, 2));
    {
        auto answer = apptest::answerMessageBox(QMessageBox::Discard);
        closeButton(w, 2)->click();
        CHECK(answer.fired());
    }
    CHECK(A::scoreTabs(w).size() == 1);
    CHECK(!song->textEdit()->toPlainText().contains("BandDrums.ly"));

    // Saved from the question: it belongs to the song now, so it stays, without a button.
    newScore(w, "Solo", 0);
    REQUIRE(closeButton(w, 2));
    {
        auto answer = apptest::answerMessageBox(QMessageBox::Save);
        closeButton(w, 2)->click();
        CHECK(answer.fired());
    }
    REQUIRE(A::scoreTabs(w).size() == 2);
    CHECK(fs::exists(s.fixture / "songs/chords/Test/BandSolo.ly"));
    CHECK(closeButton(w, 2) == nullptr);

    // Its own score left out of the song: the tab stays and says so, changed or not.
    s.edit()->appendPlainText("% changed");
    QString text = song->textEdit()->toPlainText();
    song->textEdit()->setPlainText(text.remove("\\lilypondfile{Test/Band.ly}"));
    A::syncScoreTabs(w);
    REQUIRE(A::scoreTabs(w).size() == 2);
    CHECK(closeButton(w, 1) == nullptr);
    s.edit()->document()->setModified(false);
    A::syncScoreTabs(w);
    REQUIRE(A::scoreTabs(w).size() == 2);
    auto* width = s.tab().page->findChild<QLabel*>("scoreWidthLabel");
    REQUIRE(width);
    CHECK(width->text() == "Not in the song");
    CHECK(A::tabs(w)->tabToolTip(1).contains("Test/Band.ly"));
    CHECK(A::tabs(w)->tabToolTip(2).isEmpty());

    // Another song's score: here only while this song includes it, or while it has changes.
    const auto include = [&](const QString& line) {
        song->textEdit()->setPlainText(line + "\n" + text);
        A::syncScoreTabs(w);
    };
    include("\\lilypondfile{Test/Band.ly} \\lilypondfile{Test/Cz.ly}");
    REQUIRE(A::scoreTabs(w).size() == 3);
    CHECK(width->text() == "Width in song:");
    CHECK(closeButton(w, 3) == nullptr);
    A::scoreTabs(w)[2].editor->textEdit()->appendPlainText("% changed");
    include("");
    REQUIRE(A::scoreTabs(w).size() == 3);
    CHECK(closeButton(w, 3) != nullptr);
    A::scoreTabs(w)[2].editor->textEdit()->document()->setModified(false);
    A::syncScoreTabs(w);
    CHECK(A::scoreTabs(w).size() == 2);
    song->textEdit()->document()->setModified(false);
}

// Hidden: needs lilypond. ZUB_SCREENSHOT_DIR=<folder> also saves pictures.
TEST_CASE("Drum notes of the preview are selected and shown on the kit",
          "[.tools][app][score][drums]") {
    if (QStandardPaths::findExecutable("lilypond").isEmpty())
        SKIP("lilypond not found");
    appearance::setUp(); // the icons, as the app starts
    // ZUB_SCREENSHOT_LANG=cs: the Czech texts.
    QTranslator translator;
    if (const QString language = qEnvironmentVariable("ZUB_SCREENSHOT_LANG"); !language.isEmpty()) {
        REQUIRE(translator.load(QLocale(language), "zpevnikar", "_", ":/i18n"));
        QApplication::installTranslator(&translator);
    }
    BandWindow s;
    const auto fresh = [&] {
        return apptest::waitUntil(
            [&] {
                return A::scoreLinksFresh(s.window) &&
                       !A::scorePreview(s.window)->notePositions().isEmpty();
            },
            40000);
    };
    const auto save = [&](const QString& name) {
        if (const QString dir = qEnvironmentVariable("ZUB_SCREENSHOT_DIR"); !dir.isEmpty())
            s.window.grab().save(dir + "/" + name + ".png");
    };
    REQUIRE(fresh());
    auto* pane = A::scorePreview(s.window);
    const auto event = zub::scoreregion::eventAt(A::scoreEvents(s.window),
                                                 s.text().toStdString().find("<bd hh>8"));
    REQUIRE(event);
    const QPoint link = A::eventLink(s.window).at(*event);
    QTest::mouseDClick(pane->scoreView(), Qt::LeftButton, Qt::NoModifier,
                       pane->noteViewPosition(link.y(), link.x()));
    QTest::qWait(400);
    CHECK(s.kit().staged() == Names{"bd", "hh"});
    save("drums-selected");

    // Bars and the note cursor work on drums too: every note has a time.
    CHECK(A::timeline(s.window).unmapped == 0);
    CHECK(A::timeline(s.window).cues.size() == 6); // three on each staff
    s.go("e\\4");
    save("drums-guitar-staff");
    s.window.resize(1180, 800);
    s.select("<bd hh>8 hh sn4");
    save("drums-split-button");
    s.go("hh sn4");
    s.click("sn");
    s.click("cymc");
    save("drums-narrow");
    appearance::apply(appearance::Scheme::Dark);
    QTest::qWait(300);
    save("drums-dark");
    appearance::apply(appearance::Scheme::Light);
    A::tabs(s.window)->setCurrentIndex(0);
    auto answer = apptest::answerDialog<QDialog>([](QDialog* d) {
        if (const QString dir = qEnvironmentVariable("ZUB_SCREENSHOT_DIR"); !dir.isEmpty())
            d->grab().save(dir + "/drums-new-score.png");
        d->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    });
    A::newScore(s.window);
    CHECK(answer.fired());
    save("drums-new-score-tab");
    A::scoreTabs(s.window)[1].editor->textEdit()->document()->setModified(false);
    A::editor(s.window)->textEdit()->document()->setModified(false);
}

// Hidden: needs lilypond. A click used to take the hi-hat above the note that was clicked.
TEST_CASE("The preview picks the note of the voice that is clicked",
          "[.tools][app][score][drums]") {
    if (QStandardPaths::findExecutable("lilypond").isEmpty())
        SKIP("lilypond not found");
    BandWindow s;
    s.edit()->setPlainText(
        "\\include \"zubuvzpevnik.ily\"\n\\score { \\new DrumStaff { \\drummode {\n"
        "  << { hh8 hh hh hh hh hh hh hh } \\\\ { bd4 sn bd sn } >> |\n"
        "  << { hh8 hh <sn hh> hh hh hh <sn hh> hh } \\\\ { bd2 bd } >> |\n"
        "} } }\n");
    QTest::qWait(1000); // the old preview's notes are gone, the new build has begun
    REQUIRE(apptest::waitUntil(
        [&] {
            return A::scoreLinksFresh(s.window) &&
                   !A::scorePreview(s.window)->notePositions().isEmpty();
        },
        40000));
    auto* pane = A::scorePreview(s.window);
    const auto events = A::scoreEvents(s.window);
    const auto links = A::eventLink(s.window);
    REQUIRE(events.size() == 8 + 4 + 8 + 2);
    for (std::size_t i = 0; i < events.size(); ++i) {
        const QPoint link = links.at(i);
        QTest::mouseDClick(pane->scoreView(), Qt::LeftButton, Qt::NoModifier,
                           pane->noteViewPosition(link.y(), link.x()));
        const auto selected = s.tab().editor->selectedByteRange();
        REQUIRE(selected);
        INFO("event " << i << " at " << events[i].begin << ", selected " << selected->first);
        CHECK(selected->first == events[i].begin);
        CHECK(selected->second == events[i].end);
    }
}

TEST_CASE("Drums: the selected bars are split, the kit writes into both voices",
          "[app][score][drums]") {
    BandWindow s;
    QSettings().remove("score/drumVoices");
    s.edit()->setPlainText("\\score { \\new DrumStaff { \\drummode {\n"
                           "  <bd hh>8 hh <sn hh> hh <bd hh> hh <sn hh> hh |\n"
                           "  \\tuplet 3/2 { sn2 sn sn } |\n} } }\n");
    const QString before = s.text();
    const auto action = [&](const char* name) {
        for (QAction* a : A::regionActions(s.window))
            if (a->objectName() == name)
                return a;
        return static_cast<QAction*>(nullptr);
    };
    const auto button = [&](const char* name) {
        return s.tab().regionBar->findChild<QToolButton*>(name);
    };

    // The buttons are the drums'.
    s.select("<bd hh>8 hh");
    CHECK(action("SplitVoices")->isVisible());
    CHECK(button("scoreRegionSplitVoices")->isVisible());
    CHECK(button("scoreRegionRepeat")->isVisible());
    CHECK(!button("scoreRegionSlur")->isVisible());

    const QString split = "  << { hh8 hh <sn hh> hh hh hh <sn hh> hh } \\\\ { bd2 bd } >> |\n";
    action("SplitVoices")->trigger();
    CHECK(s.text().contains(split));
    s.edit()->undo();
    CHECK(s.text() == before);

    // The other rule, from the menu; it is remembered.
    s.select("<bd hh>8 hh");
    action("SplitVoices")->menu()->actions().at(1)->trigger();
    CHECK(s.text().contains("\\\\ { bd4 sn bd sn } >> |"));
    s.select("hh8 hh");
    action("SplitVoices")->menu()->actions().at(0)->trigger();
    CHECK(s.text().contains(split));

    // A moment shows the drums of both voices; a new one goes into its own.
    s.select("<sn hh>");
    CHECK(s.kit().staged() == Names{"sn", "hh"});
    s.click("bd");
    auto* insert = s.tab().inputBar->findChild<QToolButton*>("scoreInsert");
    CHECK(insert->text() == "Replace");
    insert->click();
    CHECK(s.text().contains("<< { hh8 hh <sn hh> hh hh hh <sn hh> hh } \\\\ { bd4 bd bd2 } >> |"));
    CHECK(s.kit().staged() == Names{"bd", "sn", "hh"}); // still selected: go on
    s.click("bd");
    insert->click();
    CHECK(s.text().contains(split));

    // Back to one voice to edit it there; Join is only offered where there are two.
    CHECK(action("JoinVoices")->isVisible());
    CHECK(button("scoreRegionJoinVoices")->isVisible());
    action("JoinVoices")->trigger();
    CHECK(s.text() == before);
    CHECK(!action("JoinVoices")->isVisible());
    action("SplitVoices")->trigger(); // the same bars are still selected
    CHECK(s.text().contains(split));

    // The marks of a note: on, off, and the note stays selected for the next one.
    s.select("<sn hh>");
    CHECK(button("scoreRegionGhostNote")->isVisible());
    action("GhostNote")->trigger();
    CHECK(s.text().contains("{ hh8 hh <\\parenthesize sn hh> hh"));
    action("Flam")->trigger();
    CHECK(s.text().contains("{ hh8 hh \\slashedGrace sn8 <\\parenthesize sn hh>8 hh"));
    CHECK(s.edit()->textCursor().selectedText() == "<\\parenthesize sn hh>8");
    QTest::qWait(300);
    CHECK(s.kit().staged() == Names{"sn", "hh"});
    action("Flam")->trigger();
    action("GhostNote")->trigger();
    CHECK(s.text().contains("{ hh8 hh <sn hh>8 hh"));

    // What cannot be split stays.
    const QString now = s.text();
    s.select("sn2 sn");
    QSignalSpy messages(A::scores(s.window), &ScoreTabs::statusMessage);
    action("SplitVoices")->trigger();
    CHECK(s.text() == now);
    REQUIRE(messages.count() == 1);
    CHECK(messages[0][0].toString().startsWith("1 passage"));
    QSettings().remove("score/drumVoices");
}

TEST_CASE("Tidy formats the score on its tab", "[app][score][drums]") {
    BandWindow s;
    QAction* tidy = A::songActions(s.window)->tidyAction();
    const QString messy = "\\score {\n\\new DrumStaff { \\drummode {\n"
                          "bd4   sn bd sn| <bd hh>4 sn bd sn |\n} }\n}\n";
    s.edit()->setPlainText(messy);
    s.select("<bd hh>4 sn");
    CHECK(tidy->isEnabled()); // also without the converter
    tidy->trigger();
    CHECK(s.text() == "\\score {\n  \\new DrumStaff { \\drummode {\n"
                      "    bd4 sn bd sn |\n    <bd hh>4 sn bd sn |\n  } }\n}\n");
    CHECK(s.edit()->textCursor().selectedText() == "<bd hh>4 sn");
    s.edit()->undo();
    CHECK(s.text() == messy);

    // Broken brackets: nothing changes, and it says so.
    s.edit()->setPlainText("\\score {   ");
    QSignalSpy messages(A::scores(s.window), &ScoreTabs::statusMessage);
    tidy->trigger();
    CHECK(s.text() == "\\score {   ");
    REQUIRE(messages.count() == 1);
    CHECK(messages[0][0].toString().startsWith("Not tidied"));
    s.edit()->document()->setModified(false);
}

// Hidden: needs lilypond. A section that is used twice used to be marked at both places at once,
// and Play from the second one started at the first.
TEST_CASE("Playback marks the printed copy that sounds", "[.tools][app][score][playback]") {
    if (QStandardPaths::findExecutable("lilypond").isEmpty())
        SKIP("lilypond not found");
    BandWindow s;
    // Printed: groove (bars 1, 2), fill (3), groove (4, 5), an unfold (6, 7); the groove's second
    // bar is played twice: bars 1 2 2 | 3 | 4 5 5 | 6 7 of the print.
    s.edit()->setPlainText("\\include \"zubuvzpevnik.ily\"\n"
                           "groove = \\drummode { <bd hh>1 | \\repeat volta 2 { bd2 ss | } }\n"
                           "harmony = \\chordmode { e1:m | a:m | }\n"
                           "\\score { <<\n"
                           "  \\new ChordNames { \\harmony g1 | \\harmony }\n"
                           "  \\new DrumStaff { \\groove \\drummode { sn1 | } \\groove\n"
                           "    \\drummode { \\repeat unfold 2 { tomh1 | } } }\n"
                           ">> }\n");
    QTest::qWait(1000);
    auto* pane = A::scorePreview(s.window);
    REQUIRE(apptest::waitUntil(
        [&] { return A::scoreLinksFresh(s.window) && !pane->notePositions().isEmpty(); }, 40000));
    const std::string text = s.text().toStdString();
    const auto positionOf = [&](const std::string& note) {
        const auto event = zub::scoreregion::eventAt(A::scoreEvents(s.window), text.find(note));
        REQUIRE(event);
        return A::eventLink(s.window).at(*event);
    };
    const auto drawnAt = [&](const std::string& note, int copy) {
        const QPoint p = positionOf(note);
        return pane->noteViewPosition(p.y(), p.x(), copy);
    };
    // The copies are drawn one after another.
    CHECK(drawnAt("<bd hh>1", 0).x() < drawnAt("sn1", 0).x());
    CHECK(drawnAt("sn1", 0).x() < drawnAt("<bd hh>1", 1).x());
    CHECK(drawnAt("tomh1", 0).x() < drawnAt("tomh1", 1).x());

    // A click on the second one: Play starts there, not at the first.
    const double bar = A::timeline(s.window).bars.at(1);
    const auto click = [&](const std::string& note, int copy) {
        QTest::mouseClick(pane->scoreView(), Qt::LeftButton, Qt::NoModifier,
                          drawnAt(note, copy) + QPoint(-3, 0));
        QTest::qWait(150);
        return std::lround(A::startSeconds(s.window).value_or(-1) / bar);
    };
    CHECK(click("<bd hh>1", 1) == 4);
    CHECK(click("<bd hh>1", 0) == 0);
    CHECK(click("bd2 ss", 1) == 5);
    CHECK(click("tomh1", 1) == 8);
    CHECK(click("tomh1", 0) == 7);
    QTest::mouseDClick(pane->scoreView(), Qt::LeftButton, Qt::NoModifier, drawnAt("<bd hh>1", 1));
    CHECK(std::lround(A::startSeconds(s.window).value_or(-1) / bar) == 4);

    // Playing: the boxes are at that copy only.
    const auto boxed = [&](double bars, const std::string& note) {
        A::showSounding(s.window, bars * bar + 0.05);
        const QPoint p = positionOf(note);
        const auto box = pane->soundingBox(p);
        return box ? box->center().toPoint() : QPoint();
    };
    const auto near = [](const QPoint& a, const QPoint& b) {
        return (a - b).manhattanLength() < 12;
    };
    CHECK(near(boxed(0, "<bd hh>1"), drawnAt("<bd hh>1", 0)));
    CHECK(near(boxed(4, "<bd hh>1"), drawnAt("<bd hh>1", 1)));
    CHECK(near(boxed(2, "bd2 ss"), drawnAt("bd2 ss", 0))); // the volta's second pass
    CHECK(near(boxed(6, "bd2 ss"), drawnAt("bd2 ss", 1)));
    CHECK(near(boxed(8, "tomh1"), drawnAt("tomh1", 1)));
    A::showSounding(s.window, 8 * bar + 0.05);
    CHECK(pane->soundingNoteCount() == 1);
    if (const QString dir = qEnvironmentVariable("ZUB_SCREENSHOT_DIR"); !dir.isEmpty()) {
        A::showSounding(s.window, 4 * bar + 0.05);
        s.window.grab().save(dir + "/copies.png");
    }
}

TEST_CASE("Instrument box: choosing drums changes the staff", "[app][score][drums]") {
    using Choice = ScoreInputBar::TuningChoice;
    BandWindow s;
    auto* combo = s.tab().inputBar->findChild<QComboBox*>("scoreTuning");
    REQUIRE(combo);
    const auto choose = [&](Choice choice) {
        combo->setCurrentIndex(static_cast<int>(choice));
        QTest::qWait(100);
    };
    const QString before = s.text();

    // Notes would be lost: it asks. Cancel leaves everything, also the box.
    s.go("e\\4");
    {
        auto answer = apptest::answerMessageBox(QMessageBox::Cancel);
        choose(Choice::Drums);
        REQUIRE(answer.fired());
    }
    CHECK(s.text() == before);
    CHECK(combo->currentIndex() == static_cast<int>(Choice::Automatic));
    CHECK(!s.kit().isVisible());

    // A new staff below, ready to write into; one undo step.
    {
        auto answer = apptest::answerMessageBoxText("Add a Staff Below");
        choose(Choice::Drums);
        REQUIRE(answer.fired());
    }
    CHECK(s.text().count("\\new DrumStaff") == 2);
    CHECK(s.text().contains("e\\4 g\\3 r |"));
    CHECK(s.kit().isVisible());
    s.click("bd");
    CHECK(s.kit().staged() == Names{"bd"});
    CHECK(A::scores(s.window)->insertStagedAction()->isEnabled());
    CHECK(s.tab().inputBar->findChild<QToolButton*>("scoreInsert")->isEnabled());
    s.tab().inputBar->findChild<QToolButton*>("scoreInsert")->click();
    CHECK(s.text().contains(QRegularExpression("bd\\d* r1 \\|")));
    s.edit()->undo();
    s.edit()->undo();
    CHECK(s.text() == before);

    // Or in place of the notes.
    s.go("e\\4");
    {
        auto answer = apptest::answerMessageBoxText("Replace the Notes");
        choose(Choice::Drums);
        REQUIRE(answer.fired());
    }
    CHECK(!s.text().contains("\\new TabStaff"));
    CHECK(s.text().count("\\new DrumStaff") == 2);

    // An empty staff changes at once, both ways.
    choose(Choice::Guitar);
    CHECK(s.text().contains("\\new TabStaff"));
    CHECK(s.text().count("\\new DrumStaff") == 1);
    CHECK(s.tab().fretboard->isVisible());
    choose(Choice::Drums);
    CHECK(s.text().count("\\new DrumStaff") == 2);
    CHECK(s.kit().isVisible());
}

// Hidden: needs lilypond.
TEST_CASE("Parts that do not fit together are named under the score", "[.tools][app][score]") {
    if (QStandardPaths::findExecutable("lilypond").isEmpty())
        SKIP("lilypond not found");
    BandWindow s;
    auto* pane = A::scorePreview(s.window);
    const auto notice = [&](const QString& chords, const QString& drums) {
        s.edit()->setPlainText("\\include \"zubuvzpevnik.ily\"\n\\score { <<\n"
                               "  \\new ChordNames { \\chordmode { " +
                               chords +
                               " } }\n"
                               "  \\new DrumStaff { \\drummode { " +
                               drums + " } }\n>> }\n");
        QTest::qWait(1000);
        REQUIRE(apptest::waitUntil(
            [&] { return A::scoreLinksFresh(s.window) && !pane->notePositions().isEmpty(); },
            40000));
        QStringList lines;
        for (auto* list : pane->findChildren<QListWidget*>())
            for (int i = 0; list->isVisible() && i < list->count(); ++i)
                lines << list->item(i)->text();
        return lines.join('\n');
    };
    CHECK(notice("c1 | g | f | g |", "\\repeat volta 2 { bd1 | bd | } ").contains("bar 3"));
    if (const QString dir = qEnvironmentVariable("ZUB_SCREENSHOT_DIR"); !dir.isEmpty()) {
        s.go("bd1 | bd");
        s.click("cymc");
        s.window.grab().save(dir + "/mismatch.png");
    }
    CHECK(notice("c1 | g | f | g |", "\\repeat unfold 2 { bd1 | bd | } ").isEmpty());
}

TEST_CASE("The fretboard is a bass's in a bass staff", "[app][score][bass]") {
    using Choice = ScoreInputBar::TuningChoice;
    BandWindow s;
    MainWindow& w = s.window;
    newScore(w, "Bass", 1);
    REQUIRE(A::scoreTabs(w).size() == 2);
    auto& tab = A::scoreTabs(w)[1];
    QTest::qWait(300);
    FretboardWidget* fretboard = tab.fretboard;
    CHECK(fretboard->isVisible());
    CHECK(fretboard->tuning() == zub::fretboard::bass());
    tab.inputBar->pickLength("8");
    QTest::mouseDClick(fretboard, Qt::LeftButton, Qt::NoModifier, fretboard->cellCenter(4, 3));
    const auto text = [&] { return tab.editor->textEdit()->toPlainText(); };
    CHECK(text().contains("g,,8\\4 r1 |"));
    REQUIRE(A::staves(*A::scorePreview(w)).size() == 1);
    CHECK(A::staves(*A::scorePreview(w))[0].label == "Staff 1 (bass tab)");

    // To the guitar: its notes are for other strings, so it asks.
    auto* combo = tab.inputBar->findChild<QComboBox*>("scoreTuning");
    {
        auto answer = apptest::answerMessageBoxText("Add a Staff Below");
        combo->setCurrentIndex(static_cast<int>(Choice::Guitar));
        REQUIRE(answer.fired());
    }
    QTest::qWait(100);
    CHECK(text().count("\\new TabStaff") == 2);
    CHECK(fretboard->tuning() == zub::fretboard::guitar());
    // Bass for the new, empty staff: at once.
    combo->setCurrentIndex(static_cast<int>(Choice::Bass));
    QTest::qWait(100);
    CHECK(text().count("#bass-tuning") == 2);
    CHECK(fretboard->tuning() == zub::fretboard::bass());
    // A forced tuning does not change a guitar's staff.
    combo->setCurrentIndex(static_cast<int>(Choice::Drums));
    combo->setCurrentIndex(static_cast<int>(Choice::Guitar));
    const QString before = text();
    combo->setCurrentIndex(static_cast<int>(Choice::Banjo));
    CHECK(text() == before);
    CHECK(fretboard->tuning() == zub::fretboard::banjoOpenG());
    if (const QString dir = qEnvironmentVariable("ZUB_SCREENSHOT_DIR"); !dir.isEmpty()) {
        combo->setCurrentIndex(static_cast<int>(Choice::Automatic));
        QTextCursor c = tab.editor->textEdit()->textCursor();
        c.setPosition(static_cast<int>(text().indexOf("g,,8")));
        tab.editor->textEdit()->setTextCursor(c);
        QTest::qWait(300);
        fretboard->stage(3, 2);
        w.grab().save(dir + "/bass.png");
    }
    tab.editor->textEdit()->document()->setModified(false);
    A::editor(w)->textEdit()->document()->setModified(false);
}

// Hidden: needs lilypond. Play from a rest used to jump ahead to the staff's next note.
TEST_CASE("Playback starts at a rest, its silence is played", "[.tools][app][score][playback]") {
    if (QStandardPaths::findExecutable("lilypond").isEmpty())
        SKIP("lilypond not found");
    BandWindow s;
    s.edit()->setPlainText("\\include \"zubuvzpevnik.ily\"\n"
                           "intro = \\drummode { r1 | r | bd1 | }\n"
                           "\\score { <<\n"
                           "  \\new ChordNames { \\chordmode { e1:m | a:m | c | g | d | } }\n"
                           "  \\new DrumStaff { \\intro \\drummode { sn1 | R1 | } }\n"
                           "  \\new TabStaff { e4\\4 e\\4 e\\4 e\\4 | e1\\4 | e | e | e | }\n"
                           ">> }\n");
    QTest::qWait(1000);
    REQUIRE(apptest::waitUntil(
        [&] {
            return A::scoreLinksFresh(s.window) &&
                   !A::scorePreview(s.window)->notePositions().isEmpty();
        },
        40000));
    REQUIRE(A::timeline(s.window).bars.size() == 5);
    const double bar = A::timeline(s.window).bars.at(1);
    const auto from = [&](const QString& text) {
        s.select(text);
        return std::lround(A::startSeconds(s.window).value_or(-1) / bar);
    };
    CHECK(from("r1 | r | bd1") == 0); // the whole staff's music, from its silence on
    CHECK(from("r | bd1") == 1);
    CHECK(from("bd1") == 2);
    CHECK(from("R1") == 4);
}

TEST_CASE("New Score: the full score has a name of its own", "[app][score]") {
    BandWindow s;
    MainWindow& w = s.window;
    const QString song = A::editor(w)->textEdit()->toPlainText();
    // The name cannot be typed.
    A::tabs(w)->setCurrentIndex(0);
    {
        auto answer = apptest::answerDialog<QDialog>([&](QDialog* d) {
            auto* ok = d->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            auto* part = d->findChild<QLineEdit*>();
            auto* full = d->findChild<QRadioButton*>("newScoreFull");
            part->setText("Solo");
            CHECK(ok->isEnabled());
            part->setText("full score");
            CHECK(!ok->isEnabled());
            CHECK(full->isEnabled());
            full->setChecked(true);
            CHECK(ok->isEnabled());
            CHECK(!part->isEnabled());
            if (const QString dir = qEnvironmentVariable("ZUB_SCREENSHOT_DIR"); !dir.isEmpty())
                d->grab().save(dir + "/full-score.png");
            ok->click();
        });
        A::newScore(w);
        REQUIRE(answer.fired());
    }
    // Its tab, but no line in the song: the chord sheet does not print it.
    REQUIRE(A::scoreTabs(w).size() == 2);
    auto& tab = A::scoreTabs(w)[1];
    CHECK(tab.name == "Test/BandFullScore.ly");
    CHECK(A::editor(w)->textEdit()->toPlainText() == song);
    CHECK(tab.page->findChild<QLabel*>("scoreWidthLabel")->text() == "Full score");
    A::syncScoreTabs(w);
    REQUIRE(A::scoreTabs(w).size() == 2); // not saved yet: it stays all the same
    REQUIRE(A::scoreTabs(w)[1].editor->save().has_value());
    CHECK(fs::exists(s.fixture / "songs/chords/Test/BandFullScore.ly"));
    CHECK(closeButton(w, 2) == nullptr);

    // There is only one.
    A::tabs(w)->setCurrentIndex(0);
    auto answer = apptest::answerDialog<QDialog>([&](QDialog* d) {
        CHECK(!d->findChild<QRadioButton*>("newScoreFull")->isEnabled());
        d->reject();
    });
    A::newScore(w);
    CHECK(answer.fired());
}

TEST_CASE("The full score is a template that Tidy completes", "[app][score]") {
    BandWindow s;
    MainWindow& w = s.window;
    QPlainTextEdit* song = A::editor(w)->textEdit();
    song->setPlainText("\\beginsong{Band}[by={Test}]\n\n\\beginverse\n  \\[C]One line\n"
                       "\\endverse\n\n\\beginchorus\n  \\[G]All\n\\endchorus\n\n"
                       "\\endsong\n");
    A::tabs(w)->setCurrentIndex(0);
    auto answer = apptest::answerDialog<QDialog>([&](QDialog* d) {
        d->findChild<QRadioButton*>("newScoreFull")->setChecked(true);
        d->findChild<QComboBox*>("newScoreInstrument")->setCurrentIndex(2);
        d->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    });
    A::newScore(w);
    REQUIRE(answer.fired());
    QPlainTextEdit* score = A::scoreTabs(w)[1].editor->textEdit();
    CHECK(score->toPlainText().contains("    \\drumsVerseOne\n    \\drumsChorus\n  }"));
    CHECK(score->toPlainText().contains("\"One line...\"1"));

    // A new verse in the song (not saved): Tidy adds it to every instrument, behind the chorus.
    song->setPlainText(
        song->toPlainText().replace("\\endsong", "\\beginverse\n  Two\n\\endverse\n\n\\endsong"));
    const QString before = score->toPlainText();
    const auto at = static_cast<int>(before.indexOf("R1 |", before.indexOf("drumsChorus =")));
    QTextCursor c(score->document());
    c.setPosition(at);
    c.setPosition(at + 4, QTextCursor::KeepAnchor);
    score->setTextCursor(c);
    QSignalSpy messages(A::scores(w), &ScoreTabs::statusMessage);
    QAction* tidy = A::songActions(w)->tidyAction();
    tidy->trigger();
    CHECK(score->toPlainText().contains(
        "    \\drumsVerseOne\n    \\drumsChorus\n    \\drumsVerseTwo\n  }"));
    CHECK(score->textCursor().selectedText() == "R1 |");
    REQUIRE(messages.count() == 1);
    CHECK(messages[0][0].toString().startsWith("Tidied, 3 missing part"));
    tidy->trigger();
    CHECK(messages[1][0].toString().startsWith("The score is tidy already"));
    score->undo(); // one step
    CHECK(score->toPlainText() == before);

    // What cannot be put in order still gets its spaces tidied, and it says why not.
    score->setPlainText("bd = { c1 }\nbd   = { c1 }\n\\score { \\new Staff { \\bd } }\n");
    tidy->trigger();
    CHECK(score->toPlainText().contains("bd = { c1 }\nbd = { c1 }"));
    CHECK(messages[2][0].toString().startsWith("The parts were not put in order"));
    score->document()->setModified(false);
    song->document()->setModified(false);
}
