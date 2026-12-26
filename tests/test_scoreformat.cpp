#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <string>
#include <zub/core/score.hpp>
#include <zub/core/scoreformat.hpp>
#include <zub/core/scoreregion.hpp>
#include <zub/core/textfile.hpp>

namespace fs = std::filesystem;
namespace sc = zub::score;

namespace {

std::string tidy(const std::string& text) {
    const auto out = sc::format(text);
    REQUIRE(out);
    CHECK(sc::format(*out) == out); // nothing left to do
    return *out;
}

} // namespace

TEST_CASE("a score is indented by its braces", "[scoreformat]") {
    CHECK(tidy("\\score {\n<<\n      \\new ChordNames {   \n\\chordmode {\n c1 |\n\t}\n }\n"
               "  \\new TabStaff { {\n \\tabFullNotation\n c4\\5   e\\4| \n} }\n>>\n   }\n") ==
          "\\score {\n  <<\n  \\new ChordNames {\n    \\chordmode {\n      c1 |\n    }\n  }\n"
          "  \\new TabStaff { {\n    \\tabFullNotation\n    c4\\5 e\\4 |\n  } }\n  >>\n}\n");
    // `<<` behind something indents like a brace; a \with before the music.
    CHECK(tidy("\\new Staff <<\n\\new Voice \\with {\n\\remove \"x\"\n} {\nc4\n}\n>>") ==
          "\\new Staff <<\n  \\new Voice \\with {\n    \\remove \"x\"\n  } {\n    c4\n  }\n>>");
    // Blank lines: one is enough.
    CHECK(tidy("a = { c4 }\n\n\n\n  b = { d4 }") == "a = { c4 }\n\nb = { d4 }");
    for (const auto kind : {sc::NewScoreKind::Guitar, sc::NewScoreKind::Drums}) {
        const std::string fresh = sc::newScore(kind).text;
        CHECK(tidy(fresh) == fresh);
    }
}

TEST_CASE("formatting leaves everything but white space alone", "[scoreformat]") {
    // Strings, comments, Scheme, markup and chords hold their own spaces and braces.
    for (const std::string text :
         {"c4 \"a  }  b\" d", "c4    % a  { comment", "%{ a  {\n      b %} c4",
          "\\override X.y = #'(1  .  2)", "#(define (f  x)\n      x)",
          "^\\markup { a|b  \\bold  {c} }", "<c e  g>4", "c4-> d-| e^\\strokeDown <c-> e>",
          "\\lyricmode { la|la  }"}) {
        INFO(text);
        const auto out = sc::format(text);
        REQUIRE(out);
        std::string expected = text;
        if (const auto at = expected.find("la  }"); at != std::string::npos)
            expected.replace(at, 5, "la }");
        CHECK(*out == expected);
    }
    // The line breaks of a tab are its phrases.
    CHECK(tidy("{ c4 d | e f | g\n a | }") == "{ c4 d | e f | g\n  a | }");
    CHECK(sc::format("").value() == "");
    for (const std::string broken : {"{ c4", "c4 }", "<< { c4 >> }", "{ << c4 } >>"}) {
        INFO(broken);
        CHECK_FALSE(sc::format(broken));
    }
}

TEST_CASE("each bar of the drums has its line", "[scoreformat][drums]") {
    CHECK(tidy("\\drummode {\n\\repeat volta 2 { <bd hh>8 hh | sn4  bd }  |\n"
               "bd2 r | << { hh4 hh } \\\\ { bd2 } >> | % fill\n sn1 |\n}") ==
          "\\drummode {\n  \\repeat volta 2 {\n    <bd hh>8 hh |\n    sn4 bd\n  } |\n"
          "  bd2 r |\n  << { hh4 hh } \\\\ { bd2 } >> | % fill\n  sn1 |\n}");
    // A short repeat stays on its line; so do voices of several bars.
    const std::string same = "\\drummode {\n  \\repeat percent 3 { bd4 sn bd sn | }\n"
                             "  << { hh1 | hh | } \\\\ { bd1 | bd | } >>\n}";
    CHECK(tidy(same) == same);
    CHECK(tidy("\\drummode { bd1 | }") == "\\drummode { bd1 | }");
    CHECK(tidy("\\drummode { bd1 | sn | }") == "\\drummode {\n  bd1 |\n  sn |\n}");
}

TEST_CASE("positions follow their notes through formatting", "[scoreformat]") {
    const std::string text = "{   c4   d|\n\n\n e }";
    const std::string out = tidy(text);
    REQUIRE(out == "{ c4 d |\n\n  e }");
    const auto moved = [&](const std::string& needle, bool after = false) {
        return sc::formattedPosition(text, out, text.find(needle) + (after ? needle.size() : 0),
                                     after);
    };
    CHECK(moved("c4") == out.find("c4"));
    CHECK(moved("c4", true) == out.find("c4") + 2);
    CHECK(moved("d", true) == out.find('d') + 1); // not behind the new space
    CHECK(moved("e ") == out.find('e'));
    CHECK(moved("  d") == out.find("c4") + 2); // in white space: behind the note before it
    CHECK(sc::formattedPosition(text, out, 0) == 0);
    CHECK(sc::formattedPosition(text, out, 999) == out.size());
}

// Hidden: reads the real ../ZubuvZpevnik checkout (read-only).
TEST_CASE("every real score can be formatted", "[.integration][scoreformat]") {
    const fs::path songs = fs::path{ZUB_REAL_SONGBOOK_DIR} / "songs";
    if (!fs::is_directory(songs))
        SKIP("no songbook checkout at " << songs);
    int count = 0;
    for (const auto& entry : fs::recursive_directory_iterator(songs)) {
        if (entry.path().extension() != ".ly")
            continue;
        INFO(entry.path());
        const auto file = zub::readTextFile(entry.path());
        REQUIRE(file);
        std::string text = *file;
        std::erase(text, '\r'); // the editor's text
        const std::string out = tidy(text);
        // The same notes with the same texts.
        const auto before = zub::scoreregion::musicEvents(text);
        const auto after = zub::scoreregion::musicEvents(out);
        REQUIRE(before.size() == after.size());
        const auto squeezed = [](std::string s) {
            std::erase_if(s, [](char c) { return c == ' ' || c == '\t' || c == '\n'; });
            return s;
        };
        CHECK(squeezed(text) == squeezed(out));
        ++count;
    }
    CHECK(count > 0);
}
