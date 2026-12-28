#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <set>
#include <string>
#include <vector>
#include <zub/core/fretboard.hpp>
#include <zub/core/fullscore.hpp>
#include <zub/core/safety.hpp>
#include <zub/core/score.hpp>
#include <zub/core/scoreformat.hpp>
#include <zub/core/scorestaff.hpp>
#include <zub/core/scoretiming.hpp>

namespace fs = std::filesystem;
namespace full = zub::fullscore;
using zub::score::StaffKind;

namespace {

const std::string song = R"(\beginsong{Song}[by={Band}, lang={english}]
\begininstrumental
    | \[Em]\[] | \[Am]\[] |
\endinstrumental

\beginverse
    \[Em]Water dripping down my \[Am]shoulder,
    \[C]An a blurry scene
\endverse

\beginchorus
    Why is it qui\[Em]et "now" and then for a very long line of words
\endchorus

\beginverse
    ^Water once ^again
\endverse

\beginbridge
    \[C]I was sober
\endbridge

\insertchorus*

\endsong
)";

const std::vector<std::string> order = {"Intro",    "VerseOne", "Chorus",
                                        "VerseTwo", "Bridge",   "Chorus"};

std::vector<std::string> namesOf(const std::vector<full::Section>& sections) {
    std::vector<std::string> names;
    for (const auto& section : sections)
        names.push_back(section.name);
    return names;
}

// Arranged and formatted, as Tidy does it; a second time nothing changes.
std::string tidy(const std::string& text, const std::string& songText = song) {
    const auto sections = full::sections(songText);
    const auto once = full::arrange(text, sections);
    if (!once)
        return "error: " + once.error();
    const auto formatted = zub::score::format(once->text);
    REQUIRE(formatted);
    INFO(*formatted);
    const auto again = full::arrange(*formatted, sections);
    REQUIRE(again);
    CHECK(again->added.empty());
    CHECK(zub::score::format(again->text) == formatted);
    return *formatted;
}

bool contains(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

// The score is fine, but it has nothing for the instrument.
bool noPart(const std::string& text, StaffKind instrument) {
    const auto part = full::instrumentPart(text, instrument);
    return part && !*part;
}

} // namespace

TEST_CASE("the sections of a song", "[fullscore]") {
    const auto sections = full::sections(song);
    REQUIRE(namesOf(sections) == order);
    CHECK(sections[0].label.empty());
    CHECK(sections[0].firstLine.empty());
    CHECK(sections[1].label == "1.");
    CHECK(sections[1].firstLine == "Water dripping down my shoulder");
    CHECK(sections[2].label == "R:");
    // Not cut, whatever its length.
    CHECK(sections[2].firstLine ==
          "Why is it quiet \"now\" and then for a very long line of words");
    CHECK(sections[3].firstLine == "Water once again");
    CHECK(sections[4].label == "*");
    CHECK(sections[5].firstLine == sections[2].firstLine);

    const auto more =
        full::sections("\\begininstrumental\n\\[C]\n\\endinstrumental\n"
                       "\\beginchorus[2]\na\n\\endchorus\n"
                       "\\begininstrumental\n\\[C]\n\\endinstrumental\n"
                       "\\beginprechorus\np\n\\endprechorus\n\\insertchorus[2]\n"
                       "\\beginbridge\na\n\\endbridge\n\\beginbridge\nb\n\\endbridge\n"
                       "\\begininstrumental\n\\[C]\n\\endinstrumental\n");
    CHECK(namesOf(more) == std::vector<std::string>{"Intro", "ChorusTwo", "Instrumental",
                                                    "PreChorus", "ChorusTwo", "Bridge", "BridgeTwo",
                                                    "Outro"});
    CHECK(full::sections("").empty());
    CHECK(namesOf(full::sections("\\beginchorus\na\n\\endchorus\n"
                                 "\\iflargepaper\\insertchorus\\else\\insertchorus*\\fi\n")) ==
          std::vector<std::string>{"Chorus", "Chorus"});
}

TEST_CASE("a new full score", "[fullscore]") {
    const auto fresh = full::newText(full::sections(song), StaffKind::Drums);
    INFO(fresh.text);
    CHECK(tidy(fresh.text) == fresh.text);
    CHECK(fresh.text.substr(fresh.cursor).starts_with("s1 |"));
    CHECK(contains(fresh.text, "chordsIntro = \\chordmode {\n  s1 |\n}\n\nchordsVerseOne"));
    CHECK(contains(fresh.text, "drumsChorus = \\drummode {\n  R1 |\n}"));
    CHECK(contains(fresh.text, "wordsIntro = \\lyricmode {\n  \\skip 1\n}"));
    CHECK(contains(fresh.text, "wordsVerseOne = \\lyricmode {\n  \\set stanza = \"1.\"\n  "
                               "\"Water dripping down my shoulder...\"1\n}"));
    CHECK(contains(fresh.text, "\\\"now\\\""));
    CHECK(contains(fresh.text, "  \\new ChordNames {\n    \\chordsIntro \\break\n"
                               "    \\chordsVerseOne \\break\n    \\chordsChorus \\break\n"
                               "    \\chordsVerseTwo \\break\n    \\chordsBridge \\break\n"
                               "    \\chordsChorus\n  }\n"));
    CHECK(contains(fresh.text, "  \\new DrumStaff {\n    \\drumsIntro\n    \\drumsVerseOne\n"));
    CHECK(zub::safety::lilypondRisks(fresh.text).empty());
    for (const auto kind : {StaffKind::Bass, StaffKind::Guitar, StaffKind::Banjo}) {
        const auto other = full::newText(full::sections(song), kind);
        INFO(other.text);
        CHECK(tidy(other.text) == other.text);
        CHECK(contains(other.text, "    \\tabFullNotation\n    \\"));
        CHECK(zub::safety::lilypondRisks(other.text).empty());
    }
    // Another instrument: a staff added below gets all the parts, above the words.
    const auto two = zub::score::addStaffBelow(fresh.text, 0, StaffKind::Bass);
    REQUIRE(two);
    const std::string band = tidy(two->text);
    INFO(band);
    CHECK(contains(band, "bassIntro = {\n  R1 |\n}"));
    CHECK(contains(band, "    \\tabFullNotation\n    \\bassIntro\n    \\bassVerseOne\n"));
    CHECK(band.find("\\new TabStaff") < band.find("\\new Lyrics"));
    // A song without parts yet.
    CHECK(contains(full::newText({}, StaffKind::Drums).text, "chordsSong = "));
}

TEST_CASE("tidying keeps the music and completes the parts", "[fullscore]") {
    // The chords decide the length of everything that is still empty; a bass written in the
    // \score itself becomes the first section's.
    const std::string text = R"(\include "zubuvzpevnik.ily"
% our song

% the riff
chordsIntro = \chordmode {
  \repeat unfold 2 { e1:m | a:m | }
}

drumsChorus = \drummode { bd1 | } % loud
chordsChorus = \chordmode { e2:m a:m | c1 | }

\score {
  <<
  \new ChordNames { \chordmode { \chordsIntro \chordsChorus } }
  \new DrumStaff { \drummode { \drumsChorus \break } }
  \new TabStaff \with { stringTunings = #bass-tuning } {
    {
      \tabFullNotation
      e,,4\4 | a,,\3 |
    }
  }
  >>
}
)";
    const std::string out = tidy(text);
    INFO(out);
    CHECK(out.starts_with("\\include \"zubuvzpevnik.ily\"\n% our song\n\n% the riff\nchordsIntro"));
    CHECK(contains(out, "drumsIntro = \\drummode {\n  R1*4 |\n}"));
    CHECK(contains(out, "bd1 |\n  R1 |\n} % loud\n")); // shorter than the chords
    CHECK(contains(out, "bassIntro = {\n  e,,4\\4 | a,,\\3 |\n}"));
    CHECK(contains(out, "bassChorus = {\n  R1*2 |\n}"));
    CHECK(contains(out, "\\with { stringTunings = #bass-tuning } {\n    \\tabFullNotation\n"
                        "    \\bassIntro\n    \\bassVerseOne\n    \\bassChorus\n"));
    CHECK(contains(out, "\"Water dripping down my shoulder...\"1\n"));
    CHECK(contains(out, "wordsIntro = \\lyricmode {\n  \\skip 1*4\n}"));
    // The song's sections that were missing are where the song has them.
    CHECK(contains(out, "\\chordsIntro \\break\n    \\chordsVerseOne \\break\n    \\chordsChorus "
                        "\\break\n    \\chordsVerseTwo \\break\n    \\chordsBridge\n"));
    CHECK(out.find("chordsBridge = ") < out.find("drumsIntro = "));

    // Written further: the empty parts follow the chords' new length, others stay.
    std::string longer = out;
    const auto twice = longer.find("unfold 2");
    REQUIRE(twice != std::string::npos);
    longer.replace(twice, 8, "unfold 3");
    const std::string followed = tidy(longer);
    CHECK(contains(followed, "drumsIntro = \\drummode {\n  R1*6 |\n}"));
    CHECK(contains(followed, "bassIntro = {\n  e,,4\\4 | a,,\\3 |\n}"));
    CHECK(contains(followed, "\\skip 1*6"));

    // The fretboard and the drum kit follow the variables.
    const auto bass = zub::fretboard::tuningAt(out, out.find("e,,4"));
    CHECK(bass.tuning.isBass());
    CHECK(zub::score::staffAt(out, out.find("e,,4")) == 1U);
    CHECK(zub::score::staffAt(out, out.find("bd1")) == 0U);
}

TEST_CASE("an order of its own stays, words of its own too", "[fullscore]") {
    std::string text = full::newText(full::sections(song), StaffKind::Drums).text;
    const auto replace = [&text](const std::string& from, const std::string& to) {
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
    };
    // A solo the song does not have, the last chorus twice.
    replace("chordsBridge = ", "chordsSolo = \\chordmode { g1 | g | g | }\n\nchordsBridge = ");
    replace("    \\chordsBridge \\break\n    \\chordsChorus\n",
            "    \\chordsBridge \\break\n    \\chordsChorus\n    \\chordsChorus\n");
    replace("\"Water once again...\"1", "Wa4 -- ter once a2 -- gain");
    const std::string out = tidy(text);
    INFO(out);
    CHECK(contains(out, "    \\drumsVerseTwo\n    \\drumsSolo\n    \\drumsBridge\n"
                        "    \\drumsChorus\n    \\drumsChorus\n  }"));
    CHECK(contains(out, "drumsSolo = \\drummode {\n  R1*3 |\n}"));
    CHECK(contains(out, "Wa4 -- ter once a2 -- gain"));
    CHECK(contains(out, "wordsSolo = \\lyricmode {\n  \\skip 1*3\n}"));

    // A verse added to the song, and another first line.
    std::string longer = song;
    longer.replace(longer.find("\\insertchorus*"), 0, "\\beginverse\n Third one\n\\endverse\n");
    longer.replace(longer.find("I was sober"), 11, "I was tired");
    const std::string more = tidy(out, longer);
    INFO(more);
    CHECK(contains(more, "    \\drumsBridge\n    \\drumsVerseThree\n    \\drumsChorus\n"));
    CHECK(contains(more, "\"Third one...\"1"));
    CHECK(contains(more, "\"I was tired...\"1"));
    CHECK_FALSE(contains(more, "sober"));
}

TEST_CASE("an instrument has its own version of a section", "[fullscore]") {
    std::string text = full::newText(full::sections(song), StaffKind::Drums).text;
    const auto bass = zub::score::addStaffBelow(text, 0, StaffKind::Bass);
    REQUIRE(bass);
    text = tidy(bass->text);
    const auto replace = [&text](const std::string& from, const std::string& to) {
        const auto at = text.find(from);
        REQUIRE(at != std::string::npos);
        text.replace(at, from.size(), to);
    };
    replace("chordsChorus = \\chordmode {\n  s1 |", "chordsChorus = \\chordmode {\n  c1 | g |");
    replace("drumsChorus = \\drummode {\n  R1 |\n}",
            "drumsChorus = \\drummode {\n  bd1 |\n  bd |\n}\n\n"
            "drumsChorusLast = \\drummode {\n  bd1 |\n  sn |\n}");
    // Only the drums' last chorus is another one; nobody else gets anything.
    const std::string out = tidy(text);
    INFO(out);
    CHECK(contains(out, "    \\drumsVerseOne\n    \\drumsChorus\n    \\drumsVerseTwo\n"
                        "    \\drumsBridge\n    \\drumsChorusLast\n  }"));
    CHECK(contains(out, "\\chordsBridge \\break\n    \\chordsChorus\n  }"));
    CHECK(contains(out, "    \\bassBridge\n    \\bassChorus\n  }"));
    CHECK(contains(out, "    \\wordsBridge\n    \\wordsChorus\n  }"));
    for (const std::string part : {"chords", "bass", "words"})
        CHECK_FALSE(contains(out, part + "ChorusLast"));
    CHECK(out.find("drumsChorus = ") < out.find("drumsChorusLast = "));
    CHECK(out.find("drumsChorusLast = ") < out.find("drumsVerseTwo = "));

    // The place chosen in the \\score stays.
    text = out;
    replace("    \\drumsBridge\n    \\drumsChorusLast\n", "    \\drumsBridge\n    \\drumsChorus\n");
    replace("    \\drumsVerseOne\n    \\drumsChorus\n",
            "    \\drumsVerseOne\n    \\drumsChorusLast\n");
    CHECK(tidy(text) == text);

    // A chorus silent for one instrument is one too, as long as the others.
    text = out;
    replace("bassChorus = {\n  R1*2 |\n}",
            "bassChorus = {\n  c,1\\3 | c, |\n}\n\nbassChorusQuiet = {\n  R1 |\n}");
    replace("    \\bassVerseOne\n    \\bassChorus\n",
            "    \\bassVerseOne\n    \\bassChorusQuiet\n");
    const std::string quiet = tidy(text);
    CHECK(contains(quiet, "    \\bassVerseOne\n    \\bassChorusQuiet\n    \\bassVerseTwo\n"
                          "    \\bassBridge\n    \\bassChorus\n"));
    CHECK(contains(quiet, "bassChorusQuiet = {\n  R1*2 |\n}"));

    // Chords of another length: an ending everybody needs.
    text = out;
    replace("chordsVerseTwo = ",
            "chordsChorusLast = \\chordmode { c1 | g | c | }\n\nchordsVerseTwo = ");
    replace("\\chordsBridge \\break\n    \\chordsChorus\n",
            "\\chordsBridge \\break\n    \\chordsChorusLast\n");
    const std::string longer = tidy(text);
    INFO(longer);
    CHECK(contains(longer, "bassChorusLast = {\n  R1*3 |\n}"));
    CHECK(contains(longer, "    \\bassBridge\n    \\bassChorusLast\n  }"));
}

TEST_CASE("short parts are filled up with rests", "[fullscore]") {
    const auto text = [](const std::string& bass) {
        return "chordsIntro = \\chordmode { \\repeat unfold 3 { e1:m | a:m | c | b | } }\n\n"
               "bassIntro = {\n  " +
               bass +
               "\n}\n\n\\score { << \\new ChordNames { \\chordsIntro } \\new TabStaff \\with { "
               "stringTunings = #bass-tuning } { \\bassIntro } >> }\n";
    };
    const std::string intro = "\\begininstrumental\n\\[Em]\n\\endinstrumental\n";
    const auto once =
        full::arrange(text("e,,1\\4 | a,,\\3 | c,\\3 | b,,\\3 |"), full::sections(intro));
    REQUIRE(once);
    CHECK(once->filled == std::vector<std::string>{"bassIntro"});
    const std::string filled = "bassIntro = {\n  e,,1\\4 | a,,\\3 | c,\\3 | b,,\\3 |\n  R1*8 |\n}";
    CHECK(contains(tidy(text("e,,1\\4 | a,,\\3 | c,\\3 | b,,\\3 |"), intro), filled));
    // The next bar is written: one rest less. All of them: none.
    CHECK(contains(tidy(text("e,,1\\4 | a,,\\3 | c,\\3 | b,,\\3 | e,,\\4 |\n  R1*8 |"), intro),
                   "e,,\\4 |\n  R1*7 |\n}"));
    CHECK_FALSE(contains(tidy(text("\\repeat unfold 12 { e,,1\\4 | }\n  R1*8 |"), intro), "R1"));
    // An unfinished bar, rests of one's own, too many bars: left alone.
    for (const std::string kept :
         {"e,,1\\4 | a,,2\\3", "e,,1\\4 | r1*11 |", "\\repeat unfold 13 { e,,1\\4 | }"})
        CHECK(contains(tidy(text(kept), intro), "  " + kept + "\n}"));
}

TEST_CASE("a note keeps its length when its variable moves", "[fullscore]") {
    // LilyPond carries the length from one variable to the next: e,, is a whole note here.
    const std::string text =
        "drumsIntro = \\drummode { bd2 bd1 }\n\nbassIntro = { e,,\\4 | a,,\\3 | }\n\n"
        "wordsIntro = \\lyricmode { \"La\"1*2 }\n\n"
        "chordsIntro = \\chordmode { c | }\n\n"
        "\\score { << \\new ChordNames { \\chordsIntro } \\new DrumStaff { \\drumsIntro "
        "} \\new TabStaff { \\bassIntro } \\new Lyrics { \\wordsIntro } >> }\n";
    const std::string out = tidy(text, "\\begininstrumental\n\\[C]\n\\endinstrumental\n");
    INFO(out);
    CHECK(contains(out, "{ e,,1\\4 | a,,\\3 | }"));
    CHECK(contains(out, "chordsIntro = \\chordmode { c1*2 | }"));
    const auto arranged = full::arrange(text, {}, text.find("a,,"));
    REQUIRE(arranged);
    CHECK(arranged->text.substr(arranged->cursor).starts_with("a,,"));
}

TEST_CASE("one instrument's part of the full score", "[fullscore]") {
    std::string text = full::newText(full::sections(song), StaffKind::Drums).text;
    const auto bass = zub::score::addStaffBelow(text, 0, StaffKind::Bass);
    REQUIRE(bass);
    text = tidy(bass->text);
    // Nothing written yet: no part.
    CHECK(noPart(text, StaffKind::Drums));
    CHECK(full::instruments(text)->empty());
    CHECK(noPart(text, StaffKind::Guitar));
    const auto write = [&text](const std::string& name, const std::string& music) {
        const auto at = text.find(name + " = ");
        REQUIRE(at != std::string::npos);
        const auto open = text.find('{', at), close = text.find('}', at);
        text.replace(open, close - open + 1, "{ " + music + " }");
    };
    write("chordsIntro", "\\repeat unfold 9 { e1:m | }");
    write("chordsVerseOne", "\\repeat unfold 6 { e1:m | }");
    write("drumsIntro", "\\repeat unfold 9 { bd1 | }");
    text = tidy(text);
    const auto drums = full::instrumentPart(text, StaffKind::Drums);
    REQUIRE(drums);
    REQUIRE(*drums);
    INFO(**drums);
    CHECK(contains(**drums,
                   "\\new Devnull { s1*4 \\break s1*5 \\break s1*3 \\break s1*3 \\break s1 "));
    CHECK(contains(**drums, "\\new ChordNames {"));
    CHECK(contains(**drums, "\\new DrumStaff {"));
    CHECK(contains(**drums, "\\new Lyrics "));
    CHECK_FALSE(contains(**drums, "\\new TabStaff"));
    CHECK(zub::safety::lilypondRisks(**drums).empty());
    CHECK(noPart(text, StaffKind::Bass));

    // The bass has no capo: its chords as they sound, in the song's note names.
    write("bassIntro", "e,,1\\4 |");
    const auto sounding = full::instrumentPart(text, StaffKind::Bass, 3, true, true);
    REQUIRE(sounding);
    REQUIRE(*sounding);
    CHECK(contains(**sounding, "\\new ChordNames \\transpose c' es' {"));
    CHECK_FALSE(contains(**sounding, "\\new DrumStaff"));
    CHECK_FALSE(full::instrumentPart("{ c4 }", StaffKind::Bass));
    CHECK(*full::instruments(text) == std::set{StaffKind::Drums, StaffKind::Bass});
    CHECK_FALSE(full::instruments("{ c4 }"));
}

TEST_CASE("versions numbered by their place, and leftovers of rests", "[fullscore]") {
    // Two drum choruses and no plain one; empty versions of the others, listed or not, go.
    const std::string text = R"(chordsChorus = \chordmode { c1 | g | }

chordsChorusOne = \chordmode { s1 | }

drumsChorusOne = \drummode { bd1 | bd | }

drumsChorus = \drummode { R1 | }

drumsChorusTwo = \drummode { bd1 | sn | }

bassChorusOne = { R1*2 | }

wordsChorusOne = \lyricmode { \skip 1*2 }

bassChorusTwo = { R1*2 | } % later

\score {
  <<
  \new ChordNames { \chordsChorus \chordsChorus }
  \new DrumStaff { }
  \new TabStaff \with { stringTunings = #bass-tuning } { \bassChorusOne \bassChorusTwo }
  \new Lyrics { \wordsChorusOne }
  >>
}
)";
    const std::string out = tidy(text, "\\beginchorus\n One\n\\endchorus\n\\insertchorus\n");
    INFO(out);
    CHECK(contains(out, "    \\chordsChorus \\break\n    \\chordsChorus\n  }"));
    CHECK(contains(out, "    \\drumsChorusOne\n    \\drumsChorusTwo\n  }"));
    CHECK(contains(out, "    \\bassChorus\n    \\bassChorus\n  }"));
    CHECK(contains(out, "    \\wordsChorus\n    \\wordsChorus\n  }"));
    CHECK_FALSE(contains(out, "chordsChorusOne"));
    CHECK_FALSE(contains(out, "drumsChorus = "));
    CHECK_FALSE(contains(out, "bassChorusOne"));
    CHECK_FALSE(contains(out, "wordsChorusOne"));
    CHECK(contains(out, "% later")); // a comment stays, whatever it is at
}

TEST_CASE("helpers, other contexts and what cannot be read", "[fullscore]") {
    const std::string text = R"(\include "zubuvzpevnik.ily"

groove = \drummode { bd4 sn bd sn | }

drumsIntro = \drummode { \groove \groove }

chordsIntro = \chordmode { e1:m | a:m | }

\score {
  <<
  \new ChordNames { \chordsIntro }
  \new DrumStaff { \drumsIntro }
  \new Devnull = "vocal" { c'1 | c' | }
  >>
  \layout { }
}

\markup { "The end" }
)";
    const std::string out = tidy(text, "\\begininstrumental\n\\[Em]\n\\endinstrumental\n");
    INFO(out);
    CHECK(out.find("groove = ") < out.find("chordsIntro = "));
    CHECK(out.find("chordsIntro = ") < out.find("drumsIntro = "));
    CHECK_FALSE(contains(out, "\\drumsgroove"));
    CHECK(contains(out, "\\new Devnull = \"vocal\" { c'1 | c' | }"));
    CHECK(contains(out, "\\layout { }"));
    CHECK(contains(out, "\\markup { \"The end\" }"));
    CHECK_FALSE(contains(out, "\\new Lyrics")); // nothing is sung

    // Music between the variables is not the template's: the staff stays.
    const std::string mixed = "chordsIntro = \\chordmode { c1 | }\ndrumsIntro = \\drummode { bd1 | "
                              "}\n\\score { << \\new ChordNames { \\chordsIntro } \\new DrumStaff "
                              "{ \\drumsIntro \\drummode { sn1 | } } >> }\n";
    const auto kept = full::arrange(mixed, full::sections(song));
    REQUIRE(kept);
    CHECK(contains(kept->text, "{ \\drumsIntro \\drummode { sn1 | } }"));

    CHECK(tidy("{ c4 }").starts_with("error"));
    CHECK(tidy("\\score { << \\new Staff { c4 } ").starts_with("error"));
    CHECK(
        tidy("a = { c4 }\na = { d4 }\n\\score { << \\new Staff { \\a } >> }").starts_with("error"));
    // One staff without a << >>.
    CHECK(contains(tidy("\\score { \\new DrumStaff \\drummode { bd1 | } }"), "drumsIntro = "));
}

TEST_CASE("the cursor stays at its note", "[fullscore]") {
    const std::string text =
        "chordsChorus = \\chordmode { c1 | }\nchordsIntro = \\chordmode { e1:m "
        "| }\n\\score { << \\new ChordNames { \\chordsIntro \\chordsChorus } "
        ">> }\n";
    const auto arranged = full::arrange(text, full::sections(song), text.find("e1:m"));
    REQUIRE(arranged);
    CHECK(arranged->text.find("chordsIntro = ") < arranged->text.find("chordsChorus = "));
    CHECK(arranged->text.substr(arranged->cursor).starts_with("e1:m"));
}

// Hidden: needs lilypond and the package in the real ../ZubuvZpevnik checkout.
TEST_CASE("a full score is engraved and its parts fit", "[.integration][fullscore]") {
#ifdef _WIN32
    SKIP("POSIX shell only");
#else
    const fs::path includes = fs::path{ZUB_REAL_SONGBOOK_DIR} / "zubuvzpevnik/lilypond";
    if (!fs::is_directory(includes))
        SKIP("no package at " << includes);
    if (std::system("command -v lilypond >/dev/null 2>&1") != 0)
        SKIP("lilypond is not installed");
    const fs::path work =
        fs::temp_directory_path() / ("zub-full-" + std::to_string(std::random_device{}()));
    const auto read = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    std::string text = full::newText(full::sections(song), StaffKind::Drums).text;
    // Lengths the measuring has to get right: the empty drums must fit the chords.
    const auto put = [&text](const std::string& name, const std::string& music) {
        const auto at = text.find(name + " = \\chordmode {");
        REQUIRE(at != std::string::npos);
        const auto open = text.find('{', at), close = text.find('}', at);
        text.replace(open, close - open + 1, "{ " + music + " }");
    };
    put("chordsIntro",
        "\\repeat unfold 2 { e1:m | a:m | } \\alternative { { c | } { b2 b4 b | } }");
    put("chordsVerseOne", "e2.:m a4:m7.5- |");
    put("chordsChorus", "\\tuplet 3/2 { c2 g a } | e1*2:m |");
    put("chordsVerseTwo", "\\repeat percent 3 { c2 g | }");
    text.replace(text.find("drumsVerseTwo = "), 0,
                 "drumsChorusLast = \\drummode { bd1 | sn | bd | }\n\n");
    text = tidy(text);
    INFO(text);
    CHECK(contains(text, "R1*6 |"));
    CHECK(contains(text, "    \\drumsBridge\n    \\drumsChorusLast\n"));

    zub::score::Request request;
    request.workDir = work;
    request.inputName = "Band/SongFullScore.ly";
    request.content = text;
    request.includeDir = fs::weakly_canonical(includes);
    request.midi.emplace();
    const auto cmd = zub::score::prepare(request);
    REQUIRE(cmd);
    std::string line = "cd '" + work.string() + "' && LC_ALL=C timeout 60 lilypond";
    for (const auto& argument : cmd->arguments)
        line += " '" + argument + "'";
    REQUIRE(std::system((line + " >log 2>&1 </dev/null").c_str()) == 0);
    INFO(read(work / "log"));
    CHECK(read(work / "log").find("barcheck") == std::string::npos);
    const std::string copy = read(cmd->scoreCopy), notes = read(cmd->notes), midi = read(cmd->midi);
    zub::scoretiming::Source source;
    source.original = text;
    source.copy = copy;
    source.copyFile = cmd->scoreCopy;
    source.generatedFromLine = cmd->generatedFromLine;
    source.notes = notes;
    source.midi = midi;
    REQUIRE(zub::scoretiming::buildTimeline(source));
    const auto mismatch = zub::scoretiming::partMismatch(source);
    if (mismatch)
        FAIL_CHECK(mismatch->nameA << " " << mismatch->barsA << ", " << mismatch->nameB << " "
                                   << mismatch->barsB);
    std::error_code ec;
    fs::remove_all(work, ec);
#endif
}
