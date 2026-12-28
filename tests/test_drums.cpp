#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <set>
#include <string>
#include <zub/core/drums.hpp>
#include <zub/core/drumvoices.hpp>
#include <zub/core/fretboard.hpp>
#include <zub/core/midi.hpp>
#include <zub/core/safety.hpp>
#include <zub/core/score.hpp>
#include <zub/core/scoreformat.hpp>
#include <zub/core/scoreregion.hpp>
#include <zub/core/scorestaff.hpp>
#include <zub/core/scoretiming.hpp>

namespace fs = std::filesystem;
namespace dr = zub::drums;
namespace fb = zub::fretboard;
namespace sc = zub::score;
namespace sr = zub::scoreregion;

namespace {

const std::string band =
    "\\include \"zubuvzpevnik.ily\"\n"
    "groove = \\drummode { bd4 sn }\n"
    "\\score { <<\n"
    "  \\new ChordNames { \\chordmode { e1:m } }\n"
    "  \\new TabStaff = \"guitar\" { \\tabFullNotation e,4\\6 e\\4 g\\3 r | }\n"
    "  \\new DrumStaff = \"drums\" { \\drummode { <bd hh>8 hh sn4 r2 | } }\n"
    ">> }\n";

// The texts of the music events of `text`.
std::vector<std::string> eventTexts(const std::string& text) {
    std::vector<std::string> out;
    for (const auto& e : sr::musicEvents(text))
        out.push_back(text.substr(e.begin, e.end - e.begin));
    return out;
}

} // namespace

TEST_CASE("drum names are read, and none is a note name", "[drums]") {
    CHECK(dr::isDrumName("bd"));
    CHECK(dr::isDrumName("snare"));
    CHECK(dr::isDrumName("cowbell"));
    CHECK_FALSE(dr::isDrumName("b"));
    CHECK_FALSE(dr::isDrumName("bes"));
    CHECK_FALSE(dr::isDrumName(""));
    for (const auto& piece : dr::kit()) {
        INFO(piece.name);
        CHECK(dr::isDrumName(piece.name));
        CHECK(dr::findPiece(piece.name) == &piece);
        for (int midi = 0; midi < 128; ++midi)
            for (const bool german : {false, true})
                for (const bool flats : {false, true})
                    REQUIRE(fb::pitchName(midi, german, flats) != piece.name);
    }
    REQUIRE(dr::findPiece("bassdrum"));
    CHECK(dr::findPiece("bassdrum")->name == "bd");
    CHECK(dr::findPiece("cowbell") == nullptr);
}

TEST_CASE("drum tokens are written from the feet up", "[drums]") {
    CHECK(dr::token({}).empty());
    CHECK(dr::token({"sn"}) == "sn");
    CHECK(dr::token({"cymc", "hh", "bd"}) == "<bd hh cymc>");
}

TEST_CASE("the scanner finds drum notes", "[drums][scoreregion]") {
    CHECK(eventTexts("\\drummode { <bd hh>8 hh sn4.-> r2 | \\grace sn8 snare4 }") ==
          std::vector<std::string>{"<bd hh>8", "hh", "sn4.->", "r2", "\\grace sn8", "snare4"});
    CHECK(fb::effectiveDuration("<bd hh>8 hh sn", 11) == "8");
    // Names of variables and contexts stay what they are.
    CHECK(eventTexts("bdPattern = 3 \\new DrumVoice = \"snare\" { \\snareRoll }").empty());
}

TEST_CASE("drums are inserted and replaced like notes", "[drums][fretboard]") {
    // The next drum carried the old length: it gets it written.
    CHECK(fb::insertNote("bd4 sn", 3, "<bd hh>", "8", "4").text == "bd4 <bd hh>8 sn4");
    CHECK(fb::insertNote("bd4 ", 4, "sn", "").text == "bd4 sn");

    const auto replaced = [](const std::string& text, const std::string& event,
                             const std::string& token) {
        const auto at = text.find(event);
        REQUIRE(at != std::string::npos);
        const auto r = fb::replacePitches(text, at, at + event.size(), token);
        REQUIRE(r);
        return std::string(text).replace(r->begin, r->end - r->begin, r->text);
    };
    CHECK(replaced("bd4 sn8-> hh", "sn8->", "<sn hh>") == "bd4 <sn hh>8-> hh");
    CHECK(replaced("bd4 <sn hh>8-> hh", "<sn hh>8->", "sn") == "bd4 sn8-> hh");
    CHECK(replaced("bd4 r1 |", "r1", "bd") == "bd4 bd1 |");
    CHECK_FALSE(fb::replacePitches("bd4", 0, 3, "nodrum"));
}

TEST_CASE("the drums of an event", "[drums]") {
    using Names = std::vector<std::string_view>;
    const std::string text = "\\drummode { <hh bd>8 snare4 <bd cb>4 r4 }";
    const auto names = [&](const std::string& event) {
        const auto at = text.find(event);
        return dr::namesOfEvent(text, at, at + event.size());
    };
    CHECK(names("<hh bd>8") == Names{"bd", "hh"});
    CHECK(names("snare4") == Names{"sn"});
    CHECK(names("<bd cb>4").empty()); // the cowbell is not on the kit: replacing would lose it
    CHECK(names("r4").empty());
}

TEST_CASE("drumsAt follows the staff at the cursor", "[drums]") {
    CHECK_FALSE(dr::drumsAt(band, 0));
    CHECK(dr::drumsAt(band, band.find("bd4 sn"))); // the definition of a drum variable
    CHECK_FALSE(dr::drumsAt(band, band.find("e,4")));
    CHECK_FALSE(dr::drumsAt(band, band.find("e1:m")));
    CHECK(dr::drumsAt(band, band.find("sn4 r2")));
    CHECK(dr::drumsAt(band, band.find("\\new DrumStaff") + 3));

    // A drums-only score: everywhere. While the closing brace is missing: from it on.
    const auto fresh = sc::newScore(sc::NewScoreKind::Drums);
    CHECK(dr::drumsAt(fresh.text, 0));
    CHECK(dr::drumsAt(fresh.text, fresh.cursor));
    CHECK(fresh.text.substr(fresh.cursor).starts_with("r1"));
    CHECK(dr::drumsAt("\\drummode { bd4 ", 16));
    CHECK_FALSE(dr::drumsAt("% \\drummode {\nc4 ", 17));
    CHECK_FALSE(dr::drumsAt("", 0));
}

TEST_CASE("a drum staff is a staff without an instrument to choose", "[drums][staves]") {
    const auto staves = sc::staves(band);
    REQUIRE(staves.size() == 2);
    CHECK_FALSE(staves[0].drums());
    CHECK(staves[1].drums());
    CHECK(staves[1].name == "drums");
    CHECK_FALSE(sc::saveStaffInstrument(band, 1, "banjo"));

    // `\new DrumStaff \drummode { ... }`: the block is the staff's music.
    const std::string bare = "\\score { \\new DrumStaff \\drummode { bd4 } }";
    REQUIRE(sc::staves(bare).size() == 1);
    CHECK(sc::staves(bare)[0].end == bare.size() - 2);

    // The choices of the playback never reach the drums; the guitar beside them gets its own.
    sc::MidiOptions options;
    options.staffInstruments = {"banjo", "flute"};
    const auto midi = sc::midiScore(band, options);
    REQUIRE(midi);
    CHECK(midi->find("midiInstrument = \"banjo\"") != std::string::npos);
    CHECK(midi->find("flute") == std::string::npos);
}

TEST_CASE("a flam on the drums is no bend", "[drums][midi]") {
    const std::string flam = "\\drummode { \\grace sn8 sn4 }";
    CHECK(sc::markBends(flam) == flam);
    CHECK(sc::markBends("{ a4\\3\\^ \\grace b8\\3 a4\\3 } " + flam).ends_with(flam));
}

TEST_CASE("a drum's sound is on the percussion channel", "[drums][midi]") {
    const auto file = zub::midi::drumFile(38, 500);
    CHECK(file.find(std::string("\x99\x26", 2)) != std::string::npos); // note on, channel 10
    CHECK(file.size() == zub::midi::noteFile(0, 38, 500).size());
}

// Hidden: needs lilypond and the package in the real ../ZubuvZpevnik checkout.
TEST_CASE("a drum score is engraved, played and timed", "[.integration][drums][score][midi]") {
#ifdef _WIN32
    SKIP("POSIX shell only");
#else
    const fs::path includes = fs::path{ZUB_REAL_SONGBOOK_DIR} / "zubuvzpevnik/lilypond";
    if (!fs::is_directory(includes))
        SKIP("no package at " << includes);
    if (std::system("command -v lilypond >/dev/null 2>&1") != 0)
        SKIP("lilypond is not installed");
    const fs::path work =
        fs::temp_directory_path() / ("zub-drums-" + std::to_string(std::random_device{}()));
    const auto read = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    const auto build = [&](const std::string& content, int transpose,
                           std::vector<std::string> instruments = {}) {
        sc::Request request;
        request.workDir = work;
        request.inputName = "Band/Drums.ly";
        request.content = content;
        request.includeDir = fs::weakly_canonical(includes);
        request.midi.emplace();
        request.midi->transpose = transpose;
        request.midi->staffInstruments = std::move(instruments);
        const auto cmd = sc::prepare(request);
        REQUIRE(cmd);
        REQUIRE_FALSE(cmd->midi.empty());
        std::string line = "cd '" + work.string() + "' && LC_ALL=C timeout 60 lilypond";
        for (const auto& argument : cmd->arguments)
            line += " '" + argument + "'";
        REQUIRE(std::system((line + " >log 2>&1 </dev/null").c_str()) == 0);
        CHECK(fs::exists(cmd->svg));
        return *cmd;
    };

    // Every piece of the kit, a flam, a repeat; with a capo, which must not move the drums.
    std::string all;
    for (const auto& piece : dr::kit())
        all += std::string(piece.name) + "4 ";
    const std::string kit = "\\include \"zubuvzpevnik.ily\"\n\\score { \\new DrumStaff { "
                            "\\drummode { " +
                            all + "\\grace sn8 <bd hh>4 \\repeat percent 2 { bd2 sn2 } } } }\n";
    CHECK(zub::safety::lilypondRisks(kit).empty());
    const auto cmd = build(kit, 3);
    const std::string midi = read(cmd.midi);
    for (const auto& piece : dr::kit()) {
        INFO(piece.name);
        const char on[] = {static_cast<char>(0x99), static_cast<char>(piece.key)};
        CHECK(midi.find(std::string(on, 2)) != std::string::npos);
    }

    const std::string copy = read(cmd.scoreCopy), notes = read(cmd.notes);
    zub::scoretiming::Source source;
    source.original = kit;
    source.copy = copy;
    source.copyFile = cmd.scoreCopy;
    source.generatedFromLine = cmd.generatedFromLine;
    source.notes = notes;
    source.midi = midi;
    const auto timeline = zub::scoretiming::buildTimeline(source);
    REQUIRE(timeline);
    CHECK(timeline->unmapped == 0);
    // The kit, the flam and its note, and the repeated bar twice.
    CHECK(timeline->cues.size() == dr::kit().size() + 2 + 4);

    // The distorted guitar beside the drums: they stay out of the amp's own MIDI file, and the
    // guitar out of theirs.
    const auto mixed = build(band, 0, {"amp", "auto"});
    REQUIRE_FALSE(mixed.ampMidi.empty());
    CHECK_FALSE(mixed.midiIsAmp);
    CHECK(read(mixed.midi).find("\x99\x24") != std::string::npos);
    CHECK(read(mixed.midi).find("\x90\x28") == std::string::npos);
    CHECK(read(mixed.ampMidi).find("\x99\x24") == std::string::npos);
    CHECK(read(mixed.ampMidi).find("\x90\x28") != std::string::npos);

    build(sc::newScore(sc::NewScoreKind::Drums).text, 0);
    std::error_code ec;
    fs::remove_all(work, ec);
#endif
}

// Hidden: needs lilypond, as above.
TEST_CASE("each played note knows its printed copy", "[.integration][score][scoretiming]") {
#ifdef _WIN32
    SKIP("POSIX shell only");
#else
    const fs::path includes = fs::path{ZUB_REAL_SONGBOOK_DIR} / "zubuvzpevnik/lilypond";
    if (!fs::is_directory(includes))
        SKIP("no package at " << includes);
    if (std::system("command -v lilypond >/dev/null 2>&1") != 0)
        SKIP("lilypond is not installed");
    const fs::path work =
        fs::temp_directory_path() / ("zub-copies-" + std::to_string(std::random_device{}()));
    const auto read = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    // The copies of `event` in the order they are played, and how many are printed.
    const auto played = [&](const std::string& music, const std::string& event) {
        const std::string text = "\\include \"zubuvzpevnik.ily\"\n" + music + "\n";
        sc::Request request;
        request.workDir = work;
        request.inputName = "Band/Copies.ly";
        request.content = text;
        request.includeDir = fs::weakly_canonical(includes);
        request.midi.emplace();
        const auto cmd = sc::prepare(request);
        REQUIRE(cmd);
        std::string line = "cd '" + work.string() + "' && LC_ALL=C timeout 60 lilypond";
        for (const auto& argument : cmd->arguments)
            line += " '" + argument + "'";
        REQUIRE(std::system((line + " >log 2>&1 </dev/null").c_str()) == 0);
        INFO(read(work / "log"));
        CHECK(read(work / "log").find("rror") == std::string::npos);
        const std::string copy = read(cmd->scoreCopy), notes = read(cmd->notes),
                          midi = read(cmd->midi);
        zub::scoretiming::Source source;
        source.original = text;
        source.copy = copy;
        source.copyFile = cmd->scoreCopy;
        source.generatedFromLine = cmd->generatedFromLine;
        source.notes = notes;
        source.midi = midi;
        const auto timeline = zub::scoretiming::buildTimeline(source);
        REQUIRE(timeline);
        CHECK(timeline->unmapped == 0);
        const auto at = text.find(event);
        REQUIRE(at != std::string::npos);
        std::string out;
        for (const auto& sound : timeline->sounds)
            if (sound.range.begin == at)
                out += std::to_string(sound.copy) + " ";
        int count = 1;
        for (const auto& copies : timeline->copies)
            if (copies.range.begin == at)
                count = copies.count;
        return out + "of " + std::to_string(count);
    };
    const auto drums = [](const std::string& body, const std::string& before = {}) {
        return before +
               "\\score { << \\new ChordNames { \\chordmode { c1 } } \\new DrumStaff { "
               "\\drummode { " +
               body + " } } >> }";
    };
    CHECK(played(drums("\\repeat volta 2 { bd1 | } sn |"), "bd1") == "0 0 of 1");
    CHECK(played(drums("\\repeat percent 3 { bd1 | } sn |"), "bd1") == "0 0 0 of 1");
    CHECK(played(drums("\\repeat unfold 3 { bd1 | } sn |"), "bd1") == "0 1 2 of 3");
    // Endings: an unfold prints its body before each of them.
    const std::string endings = "\\repeat unfold 2 { bd1 | } \\alternative { { sn1 | } { ss1 | } }";
    CHECK(played(drums(endings), "bd1") == "0 1 of 2");
    CHECK(played(drums(endings), "ss1") == "0 of 1");
    // Nested, in both ways.
    CHECK(played(drums("\\repeat unfold 2 { \\repeat volta 2 { bd1 | } sn | }"), "bd1") ==
          "0 0 1 1 of 2");
    CHECK(played(drums("\\repeat volta 2 { \\repeat unfold 2 { bd1 | } sn | }"), "bd1") ==
          "0 1 0 1 of 2");
    CHECK(played(drums("\\repeat unfold 2 { \\repeat unfold 2 { bd1 | } sn | }"), "bd1") ==
          "0 1 2 3 of 4");
    // The same section right after itself: each printed one is played twice.
    const std::string groove = "groove = \\drummode { \\repeat volta 2 { <bd hh>1 | } }\n";
    CHECK(played(drums("\\groove \\groove sn1 | \\groove", groove), "<bd hh>1") ==
          "0 0 1 1 2 2 of 3");
    // Chord names; a melody on a staff and as a tab is printed once (at one moment).
    CHECK(played("harmony = \\chordmode { g1:m | }\n\\score { << \\new ChordNames { \\harmony c1 "
                 "\\harmony } \\new DrumStaff { \\drummode { bd1 | sn | bd | } } >> }",
                 "g1:m") == "0 1 of 2");
    CHECK(played("melody = { c'1 | }\n\\score { << \\new Staff { \\melody \\melody } \\new "
                 "TabStaff { \\melody \\melody } >> }",
                 "c'1") == "0 1 of 2");
    // Of several scores only the first one is listed: no copies.
    CHECK(played(drums("\\groove \\groove", groove) + "\n" + drums("\\groove"), "<bd hh>1") ==
          "0 0 0 0 of 1");
    std::error_code ec;
    fs::remove_all(work, ec);
#endif
}

// Hidden: needs lilypond, as above.
TEST_CASE("the capo raises the guitar, not the bass", "[.integration][bass][score][midi]") {
#ifdef _WIN32
    SKIP("POSIX shell only");
#else
    const fs::path includes = fs::path{ZUB_REAL_SONGBOOK_DIR} / "zubuvzpevnik/lilypond";
    if (!fs::is_directory(includes))
        SKIP("no package at " << includes);
    if (std::system("command -v lilypond >/dev/null 2>&1") != 0)
        SKIP("lilypond is not installed");
    const fs::path work =
        fs::temp_directory_path() / ("zub-bass-" + std::to_string(std::random_device{}()));
    const auto read = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    // The pitches that are played; every note must still be found in the text.
    const auto pitches = [&](const std::string& text, bool german) {
        CHECK(zub::safety::lilypondRisks(text).empty());
        sc::Request request;
        request.workDir = work;
        request.inputName = "Band/Bass.ly";
        request.content = text;
        request.germanNames = german;
        request.includeDir = fs::weakly_canonical(includes);
        request.midi.emplace();
        request.midi->transpose = 2;
        const auto cmd = sc::prepare(request);
        REQUIRE(cmd);
        std::string line = "cd '" + work.string() + "' && LC_ALL=C timeout 60 lilypond";
        for (const auto& argument : cmd->arguments)
            line += " '" + argument + "'";
        REQUIRE(std::system((line + " >log 2>&1 </dev/null").c_str()) == 0);
        const std::string copy = read(cmd->scoreCopy), notes = read(cmd->notes),
                          midi = read(cmd->midi);
        zub::scoretiming::Source source;
        source.original = text;
        source.copy = copy;
        source.copyFile = cmd->scoreCopy;
        source.generatedFromLine = cmd->generatedFromLine;
        source.notes = notes;
        source.midi = midi;
        const auto timeline = zub::scoretiming::buildTimeline(source);
        REQUIRE(timeline);
        CHECK(timeline->unmapped == 0);
        std::set<int> found;
        for (const int pitch : {28, 30, 47, 49, 50, 52})
            for (int channel = 0; channel < 16; ++channel)
                if (midi.find(std::string{static_cast<char>(0x90 + channel),
                                          static_cast<char>(pitch)}) != std::string::npos)
                    found.insert(pitch);
        return found;
    };
    const std::string head = "\\include \"zubuvzpevnik.ily\"\n";
    const std::string bass = "\\new TabStaff \\with { stringTunings = #bass-tuning } { e,,1\\4 }";
    // The guitar's d (50) sounds two higher, the bass's lowest string as it is.
    CHECK(pitches(head + "\\score { << \\new TabStaff { d1\\4 } " + bass + " >> }\n", false) ==
          std::set<int>{28, 52});
    CHECK(pitches(head + "\\score { " + bass + " }\n", true) == std::set<int>{28});
    std::error_code ec;
    fs::remove_all(work, ec);
#endif
}

TEST_CASE("a staff becomes a bass", "[bass][staves]") {
    using enum sc::StaffKind;
    const auto fresh = sc::newScore(sc::NewScoreKind::Bass);
    CHECK(fresh.text.substr(fresh.cursor).starts_with("r1 |"));
    CHECK(zub::safety::lilypondRisks(fresh.text).empty());
    CHECK(sc::format(fresh.text) == fresh.text);
    const auto changed = sc::changeStaff(sc::newScore(sc::NewScoreKind::Guitar).text, 0, Bass);
    REQUIRE(changed);
    CHECK(changed->text == fresh.text);
    CHECK(changed->cursor == fresh.cursor);
    CHECK(fb::tuningAt(fresh.text, fresh.cursor).tuning == fb::bass());

    // Played by the electric bass, alone and beside a guitar.
    CHECK(sc::midiInstrument(fresh.text) == "electric bass (finger)");
    const std::string both = "\\score { << \\new TabStaff { d1\\4 } \\new TabStaff \\with { "
                             "stringTunings = #bass-tuning } { e,,1\\4 } >> }";
    CHECK(sc::midiInstrument(both) == "acoustic guitar (steel)");
    sc::MidiOptions options;
    options.transpose = 2;
    const auto midi = sc::midiScore(both, options);
    REQUIRE(midi);
    CHECK(midi->find("midiInstrument = \"electric bass (finger)\"") != std::string::npos);
    CHECK(midi->find("\\transpose d' c' \\new TabStaff \\with { stringTunings = #bass-tuning") !=
          std::string::npos);
}

// Hidden: needs lilypond, as above.
TEST_CASE("ghost notes are soft, and parts that do not fit are found",
          "[.integration][drums][score][scoretiming]") {
#ifdef _WIN32
    SKIP("POSIX shell only");
#else
    const fs::path includes = fs::path{ZUB_REAL_SONGBOOK_DIR} / "zubuvzpevnik/lilypond";
    if (!fs::is_directory(includes))
        SKIP("no package at " << includes);
    if (std::system("command -v lilypond >/dev/null 2>&1") != 0)
        SKIP("lilypond is not installed");
    const fs::path work =
        fs::temp_directory_path() / ("zub-parts-" + std::to_string(std::random_device{}()));
    const auto read = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    std::string midi;
    const auto mismatch = [&](const std::string& text) {
        sc::Request request;
        request.workDir = work;
        request.inputName = "Band/Parts.ly";
        request.content = text;
        request.includeDir = fs::weakly_canonical(includes);
        request.midi.emplace();
        const auto cmd = sc::prepare(request);
        REQUIRE(cmd);
        std::string line = "cd '" + work.string() + "' && LC_ALL=C timeout 60 lilypond";
        for (const auto& argument : cmd->arguments)
            line += " '" + argument + "'";
        REQUIRE(std::system((line + " >log 2>&1 </dev/null").c_str()) == 0);
        const std::string copy = read(cmd->scoreCopy), notes = read(cmd->notes);
        midi = read(cmd->midi);
        zub::scoretiming::Source source;
        source.original = text;
        source.copy = copy;
        source.copyFile = cmd->scoreCopy;
        source.generatedFromLine = cmd->generatedFromLine;
        source.notes = notes;
        source.midi = midi;
        REQUIRE(zub::scoretiming::buildTimeline(source));
        return zub::scoretiming::partMismatch(source);
    };
    const std::string head = "\\include \"zubuvzpevnik.ily\"\n";
    const auto two = [&](const std::string& chords, const std::string& drums) {
        return head + "\\score { << \\new ChordNames { " + chords + " } \\new DrumStaff { " +
               drums + " } >> }\n";
    };

    // The velocity of each snare: 45 less for a ghost note, wherever its brackets are.
    CHECK_FALSE(mismatch(two("\\chordmode { c1 }", "\\drummode { sn4 \\parenthesize sn "
                                                   "<hh \\parenthesize sn> <hh sn> }")));
    std::vector<int> velocities;
    for (std::size_t at = midi.find("\x99\x26"); at != std::string::npos;
         at = midi.find("\x99\x26", at + 1))
        if (midi.at(at + 2) != 0) // 0: the end of a note
            velocities.push_back(static_cast<unsigned char>(midi.at(at + 2)));
    REQUIRE(velocities.size() == 4);
    CHECK(velocities[1] == velocities[0] - 45);
    CHECK(velocities[2] == velocities[1]);
    CHECK(velocities[3] == velocities[0]);

    using What = zub::scoretiming::PartMismatch::What;
    // Repeats around different bars; the same bars, or another kind of repeat, are fine.
    auto found = mismatch(
        two("\\chordmode { c1 | g | f | g }", "\\drummode { \\repeat volta 2 { bd1 | sn } }"));
    REQUIRE(found);
    CHECK(found->what == What::Repeats);
    CHECK(found->bar == 3);
    CHECK(found->typeA == 'C');
    CHECK(found->typeB == 'D');
    CHECK(found->staffB == 1);
    CHECK_FALSE(mismatch(two("\\chordmode { \\repeat volta 2 { c1 | g } }",
                             "\\drummode { \\repeat volta 2 { bd1 | sn } }")));
    CHECK_FALSE(mismatch(
        two("\\chordmode { c1 | g | f | g }", "\\drummode { \\repeat percent 4 { bd1 } }")));
    CHECK_FALSE(mismatch(
        two("\\chordmode { \\repeat unfold 2 { c1 | g } }", "\\drummode { bd1 | sn | bd | sn }")));
    // A part may end earlier.
    CHECK_FALSE(mismatch(two("\\chordmode { c1 | g | f | g }", "\\drummode { bd1 | sn }")));

    // Full-bar rests are sections like others.
    found = mismatch(head + "chordsA = \\chordmode { c1 | g | }\nchordsB = \\chordmode { f1 | }\n"
                            "drumsA = \\drummode { bd1 | }\ndrumsB = \\drummode { R1 | }\n"
                            "\\score { << \\new ChordNames { \\chordsA \\chordsB } \\new DrumStaff { "
                            "\\drumsA \\drumsB } >> }\n");
    REQUIRE(found);
    CHECK(found->what == What::Played);
    CHECK(found->nameB == "drumsA");

    // Named sections: the one that differs is named.
    const auto sections = [&](const std::string& chords) {
        return head + "verseChords = \\chordmode { " + chords +
               " }\nchorusChords = \\chordmode { f1 | g }\n"
               "verseDrums = \\drummode { \\repeat unfold 2 { bd1 | sn } }\n"
               "chorusDrums = \\drummode { bd1 | bd }\n"
               "\\score { << \\new ChordNames { \\verseChords \\chorusChords \\verseChords } "
               "\\new DrumStaff { \\verseDrums \\chorusDrums \\verseDrums } >> }\n";
    };
    CHECK_FALSE(mismatch(sections("c1 | g | c | g")));
    found = mismatch(sections("c1 | g | c | g | c | g"));
    REQUIRE(found);
    CHECK(found->what == What::Played);
    CHECK(found->nameA == "verseChords");
    CHECK(found->nameB == "verseDrums");
    CHECK(found->barsA == 6);
    CHECK(found->barsB == 4);
    found = mismatch(sections("\\repeat volta 2 { c1 | g }"));
    REQUIRE(found);
    CHECK(found->what == What::Printed);
    CHECK(found->barsA == 2);
    CHECK(found->barsB == 4);
    std::error_code ec;
    fs::remove_all(work, ec);
#endif
}

// ---- Two voices (zub::drums::splitVoices, setMoment) ----

namespace {

// `music` in a drum score, split as a whole: the music that comes out.
std::string split(const std::string& music, dr::VoiceRule rule = dr::VoiceRule::HandsFeet,
                  int bars = -1, int skipped = 0) {
    const std::string head = "\\score { \\new DrumStaff { \\drummode {\n  ", tail = "\n} } }\n";
    const std::string text = head + music + tail;
    const auto result = dr::splitVoices(text, {0, text.size()}, rule);
    INFO(result.text);
    CHECK(result.skipped == skipped);
    if (bars >= 0)
        CHECK(result.bars == bars);
    REQUIRE(result.text.starts_with(head));
    REQUIRE(result.text.ends_with(tail));
    return result.text.substr(head.size(), result.text.size() - head.size() - tail.size());
}

// Clicks `names` at the moment of `event` (its n-th occurrence); `[ ]` around what is selected.
std::string atMoment(const std::string& music, const std::string& event,
                     const std::vector<std::string_view>& names, int n = 0) {
    std::size_t at = music.find(event);
    for (; n > 0; --n)
        at = music.find(event, at + 1);
    REQUIRE(at != std::string::npos);
    const auto r = dr::setMoment(music, at, at + event.size(), names, dr::VoiceRule::HandsFeet);
    if (!r)
        return "refused";
    std::string out = r->text;
    out.insert(r->selection.end, "]");
    out.insert(r->selection.begin, "[");
    return out;
}

} // namespace

TEST_CASE("a bar is split into two voices", "[drums][voices]") {
    using enum dr::VoiceRule;
    const std::string beat = "<bd hh>8 hh <sn hh> hh <bd hh> hh <sn hh> hh |";
    CHECK(split(beat) == "<< { hh8 hh <sn hh> hh hh hh <sn hh> hh } \\\\ { bd2 bd } >> |");
    CHECK(split(beat, CymbalsDrums) ==
          "<< { hh8 hh hh hh hh hh hh hh } \\\\ { bd4 sn bd sn } >> |");
    // Sorted by the other rule again, and nothing left to do the second time.
    CHECK(split(split(beat), CymbalsDrums) == split(beat, CymbalsDrums));
    CHECK(split(split(beat, CymbalsDrums)) == split(beat));
    CHECK(split(split(beat)) == split(beat));

    // A kick between two hi-hats: the hi-hat gets its eighth back.
    CHECK(split("<bd hh>8 hh <sn hh> hh16 bd <bd hh>8 hh <sn hh> hh |") ==
          "<< { hh8 hh <sn hh> hh hh hh <sn hh> hh } \\\\ { bd4. r16 bd bd2 } >> |");
    // A voice that begins later has rests; rests that were written are kept.
    CHECK(split("hh4 <bd hh> hh hh |") == "<< { hh4 hh hh hh } \\\\ { r4 bd2. } >> |");
    CHECK(split("<bd hh>4 r <sn hh> r |") == "<< { hh4 r <sn hh> r } \\\\ { bd4 r r2 } >> |");
    // Accents stay with their drum.
    CHECK(split("<bd hh>4 <sn hh>-> <bd hh> <sn hh>-> |", CymbalsDrums) ==
          "<< { hh4 hh hh hh } \\\\ { bd4 sn-> bd sn-> } >> |");
}

TEST_CASE("splitting bars: other meters, several bars, what stays", "[drums][voices]") {
    CHECK(split("\\time 3/4 <bd hh>4 hh hh |") == "\\time 3/4 << { hh4 hh hh } \\\\ { bd2. } >> |");
    // Each bar on its own line; the note after it had the old length without writing it.
    CHECK(split("<bd hh>4 hh hh hh | <bd hh> hh hh hh | bd sn bd sn |", dr::VoiceRule::HandsFeet,
                3) == "<< { hh4 hh hh hh } \\\\ { bd1 } >> | << { hh4 hh hh hh } \\\\ { bd1 } >> | "
                      "<< { r4 sn2 sn4 } \\\\ { bd2 bd } >> |");
    CHECK(split("<bd hh>4 hh hh hh | hh hh hh hh |") ==
          "<< { hh4 hh hh hh } \\\\ { bd1 } >> | hh4 hh hh hh |");
    // Two bars without a bar check between them; voices written for several bars at once.
    CHECK(split("<bd hh>2 hh <bd hh> hh |", dr::VoiceRule::HandsFeet, 2) ==
          "<< { hh2 hh } \\\\ { bd1 } >> |\n  << { hh2 hh } \\\\ { bd1 } >> |");
    CHECK(split("<< { hh2 hh | hh hh | } \\\\ { bd2 sn | bd sn | } >>") ==
          "<< { hh2 <sn hh> } \\\\ { bd1 } >> |\n  << { hh2 <sn hh> } \\\\ { bd1 } >>");
    // One voice is enough: unchanged, and no count.
    CHECK(split("hh8 hh hh hh hh4 sn16 sn sn sn |", dr::VoiceRule::HandsFeet, 0) ==
          "hh8 hh hh hh hh4 sn16 sn sn sn |");
    CHECK(split("\\repeat percent 3 { <bd hh>2 <sn hh> | }") ==
          "\\repeat percent 3 { << { hh2 <sn hh> } \\\\ { bd1 } >> | }");

    // What cannot be read stays and is counted.
    for (const std::string bar :
         {"\\grace <sn tomh>8 <bd sn>4 hh hh hh |", "<bd hh>4 hh hh |", "<bd hh>4( hh) hh hh |",
          "<bd hh>4 \\tuplet 3/2 { hh8 hh hh } hh4 hh |",
          "\\tuplet 3/2 { <bd hh>4 hh hh hh hh hh }", "<< { hh4 hh } \\\\ { bd1 } >> |",
          "<< { <bd hh>1 } { sn1 } >> |"}) {
        INFO(bar);
        const std::string head = "\\new DrumStaff \\drummode { ";
        const auto r = dr::splitVoices(head + bar + " }", {0, 999}, dr::VoiceRule::HandsFeet);
        CHECK(r.text == head + bar + " }");
        CHECK(r.bars == 0);
        CHECK(r.skipped > 0);
    }
    // Only the selected bars, never the guitar's.
    const std::string two = "\\drummode { <bd hh>1 | <bd hh>1 | }";
    const auto at = two.rfind("<bd");
    const auto second = dr::splitVoices(two, {at, at + 1}, dr::VoiceRule::HandsFeet);
    CHECK(second.text == "\\drummode { <bd hh>1 | << { hh1 } \\\\ { bd1 } >> | }");
    CHECK(
        second.text.substr(second.selection.begin, second.selection.end - second.selection.begin) ==
        "<< { hh1 } \\\\ { bd1 } >>");
    CHECK(dr::splitVoices(band, {0, band.find("\\new DrumStaff")}, dr::VoiceRule::HandsFeet).text ==
          band);
}

TEST_CASE("ghost notes and flams stay with their drum", "[drums][voices]") {
    const std::string bar =
        "<bd hh>8 \\parenthesize sn <hh \\parenthesize sn> hh \\slashedGrace sn8 <sn hh>4 hh |";
    CHECK(split(bar) ==
          "<< { hh8 \\parenthesize sn <\\parenthesize sn hh> hh \\slashedGrace sn8 <sn hh>4 hh } "
          "\\\\ { bd1 } >> |");
    CHECK(split(bar, dr::VoiceRule::CymbalsDrums) ==
          "<< { hh4 hh8 hh hh4 hh } \\\\ { bd8 \\parenthesize sn \\parenthesize sn4 "
          "\\slashedGrace sn8 sn2 } >> |");
    // The note after a flam writes its length even when it is the one before the flam.
    CHECK(split("<bd hh>4 \\grace sn8 sn4 <bd hh>4 sn |") ==
          "<< { hh4 \\grace sn8 sn4 hh sn } \\\\ { bd2 bd } >> |");
    const std::string joined = "<bd hh>8 \\parenthesize sn <\\parenthesize sn hh> hh "
                               "\\slashedGrace sn8 <sn hh>4 hh |";
    const std::string text = "\\drummode { " + joined + " }";
    const auto there = dr::splitVoices(text, {0, text.size()}, dr::VoiceRule::HandsFeet);
    CHECK(there.bars == 1);
    CHECK(dr::joinVoices(there.text, {0, there.text.size()}).text == text);

    // Another drum at such a moment: in one voice and in two. The mark stays on the snare.
    CHECK(atMoment("\\drummode { \\parenthesize sn8 hh }", "\\parenthesize sn8", {"sn", "hh"}) ==
          "\\drummode { [<\\parenthesize sn hh>8] hh }");
    CHECK(atMoment("\\drummode { \\slashedGrace sn8 sn4-> hh }", "sn4->", {"bd", "sn"}) ==
          "\\drummode { \\slashedGrace sn8 [<bd sn>4->] hh }");
    // Its drum goes, the flam with it; the length stays.
    CHECK(atMoment("\\drummode { hh4 \\slashedGrace sn8 <sn hh>4 hh }", "<sn hh>4", {"hh"}) ==
          "\\drummode { hh4 [hh4] hh }");
    CHECK(atMoment("\\drummode { << { hh4 \\slashedGrace sn8 sn4 hh hh } \\\\ { bd1 } >> | }",
                   "sn4", {"bd", "sn"}) ==
          "\\drummode { << { hh4 \\slashedGrace sn8 [sn4] hh hh } \\\\ { bd4 bd2. } >> | }");
}

TEST_CASE("ghost notes and flams are switched on and off", "[drums][voices]") {
    const auto toggle = [](bool flam, const std::string& music, const std::string& event) {
        const auto at = music.find(event);
        REQUIRE(at != std::string::npos);
        const zub::scoreregion::Range range{at, at + event.size()};
        const auto r = flam ? dr::toggleFlams(music, range) : dr::toggleGhosts(music, range);
        if (!r)
            return std::string("refused");
        // Again: as it was, but for a length that is written now.
        const auto back =
            flam ? dr::toggleFlams(r->text, r->selection) : dr::toggleGhosts(r->text, r->selection);
        REQUIRE(back);
        if (!flam)
            CHECK(back->text == music);
        else
            CHECK(back->text.find("Grace") == std::string::npos);
        std::string out = r->text;
        out.insert(r->selection.end, "]");
        out.insert(r->selection.begin, "[");
        return out.substr(std::string("\\drummode { ").size());
    };
    CHECK(toggle(false, "\\drummode { hh8 sn hh }", "sn") == "hh8 [\\parenthesize sn] hh }");
    CHECK(toggle(false, "\\drummode { <hh sn>8-> hh }", "<hh sn>8->") ==
          "[<hh \\parenthesize sn>8->] hh }");
    // With snares selected the hi-hats beside them stay; alone, a hi-hat is a note like any.
    CHECK(toggle(false, "\\drummode { hh8 sn hh sn }", "hh8 sn hh sn") ==
          "[hh8 \\parenthesize sn hh \\parenthesize sn] }");
    CHECK(toggle(false, "\\drummode { hh8 hh }", "hh8") == "[\\parenthesize hh8] hh }");
    CHECK(toggle(false, "\\drummode { \\tuplet 3/2 { sn8 sn sn } }", "sn sn") ==
          "\\tuplet 3/2 { sn8 [\\parenthesize sn \\parenthesize sn] } }");

    CHECK(toggle(true, "\\drummode { hh4 sn hh }", "sn") == "hh4 \\slashedGrace sn8 [sn4] hh }");
    CHECK(toggle(true, "\\drummode { <hh tomh>2 r }", "<hh tomh>2") ==
          "\\slashedGrace tomh8 [<hh tomh>2] r }");
    CHECK(toggle(true, "\\drummode { << { hh2 sn } \\\\ { bd1 } >> }", "sn") ==
          "<< { hh2 \\slashedGrace sn8 [sn2] } \\\\ { bd1 } >> }");
    // Off: also a flam written by hand, with only its grace note selected.
    const std::string hand = "\\drummode { hh4 \\acciaccatura sn8 sn hh }";
    const auto at = hand.find("\\acc");
    CHECK(dr::toggleFlams(hand, {at, at + 17})->text == "\\drummode { hh4 sn8 hh }");
    CHECK(dr::toggleGhosts("\\drummode { \\parenthesize <sn hh>4 }", {12, 30})->text ==
          "\\drummode { <sn hh>4 }");

    CHECK(toggle(false, "\\drummode { <bd hh>4 r }", "<bd hh>4 r") == "refused");
    CHECK_FALSE(dr::toggleFlams(band, {band.find("e\\4"), band.find("e\\4") + 3})); // the guitar
}

TEST_CASE("two voices are joined for editing", "[drums][voices]") {
    const auto join = [](const std::string& music) {
        const std::string head = "\\drummode {\n  ", tail = " }";
        const std::string text = head + music + tail;
        const auto r = dr::joinVoices(text, {0, text.size()});
        CHECK(dr::touchesTwoVoices(text, {0, text.size()}) == (r.bars + r.skipped > 0));
        return r.text.substr(head.size(), r.text.size() - head.size() - tail.size());
    };
    // There and back again.
    for (const std::string bar :
         {"<bd hh>8 hh <sn hh> hh <bd hh> hh <sn hh> <bd hh> |",
          "<bd hh>8 hh <sn hh> hh16 bd <bd hh>8 hh <sn hh> sn16 sn |", "<bd hh>4 r <sn hh> r |",
          "r4 <bd hh> hh2 |", "<bd hh>4 <sn hh>-> bd <sn hh>-> |",
          "\\time 3/4 <bd hh>4 hh8 hh hh4 |"}) {
        INFO(bar);
        CHECK(join(split(bar)) == bar);
        CHECK(join(split(bar, dr::VoiceRule::CymbalsDrums)) == bar);
    }
    CHECK(join("<< { hh8 hh hh hh hh hh hh hh } \\\\ { bd4 sn bd sn } >> | sn1 |") ==
          "<bd hh>8 hh <sn hh> hh <bd hh> hh <sn hh> hh | sn1 |");
    // Several bars in one passage; the note after it keeps its length.
    CHECK(join("<< { hh2 hh | hh hh } \\\\ { bd4 sn bd sn | bd2 bd } >> | sn sn |") ==
          "<bd hh>4 sn <bd hh> sn |\n  <bd hh>2 <bd hh> | sn sn |");
    // One voice stays; voices of different lengths are left alone.
    CHECK(join("<bd hh>1 |") == "<bd hh>1 |");
    const std::string uneven = "<< { hh2 hh } \\\\ { bd4 } >> |";
    CHECK(join(uneven) == uneven);
    // Only the selected bar.
    const std::string two =
        "\\drummode { << { hh1 } \\\\ { bd1 } >> | << { hh1 } \\\\ { sn1 } >> | }";
    const auto at = two.find("sn1");
    CHECK(dr::joinVoices(two, {at, at + 3}).text ==
          "\\drummode { << { hh1 } \\\\ { bd1 } >> | <sn hh>1 | }");
}

TEST_CASE("a drum is added at a moment, in its voice", "[drums][voices]") {
    const std::string bar = "\\drummode { << { hh8 hh hh hh hh hh hh hh } \\\\ { bd2 bd } >> | }";
    const auto names = [&](const std::string& event) {
        const auto at = bar.find(event);
        return dr::namesOfMoment(bar, at, at + event.size());
    };
    using Names = std::vector<std::string_view>;
    CHECK(names("hh8") == Names{"bd", "hh"}); // both voices
    CHECK(names("bd2") == Names{"bd", "hh"});
    CHECK_FALSE(dr::namesOfMoment("\\drummode { <bd hh>1 | }", 12, 20)); // one voice

    // The snare goes up with the hands, or down where the score has it there.
    CHECK(atMoment(bar, "hh", {"hh", "sn"}, 2) ==
          "\\drummode { << { hh8 hh [<sn hh>] hh hh hh hh hh } \\\\ { bd2 bd } >> | }");
    const std::string down = "\\drummode { << { hh4 hh hh hh } \\\\ { bd4 sn bd2 } >> | }";
    CHECK(atMoment(down, "hh", {"hh", "sn"}, 3) ==
          "\\drummode { << { hh4 hh hh [hh] } \\\\ { bd4 sn bd sn } >> | }");
    // The kick below, inside a longer note; the hi-hat's text stays as it is.
    CHECK(atMoment(bar, "hh", {"bd", "hh"}, 3) ==
          "\\drummode { << { hh8 hh hh [hh] hh hh hh hh } \\\\ { bd4. bd8 bd2 } >> | }");
    // From the lower voice, taking the hi-hat away above it.
    CHECK(atMoment(bar, "bd2", {"bd", "cymc"}) ==
          "\\drummode { << { cymc8 hh hh hh hh hh hh hh } \\\\ { [bd2] bd } >> | }");
    // Its only drum goes: the other voice's note is selected; an empty voice rests.
    CHECK(atMoment("\\drummode { << { hh2 hh } \\\\ { bd1 } >> | sn4 }", "bd1", {"hh"}) ==
          "\\drummode { << { [hh2] hh } \\\\ { r1 } >> | sn4 }");
    // A rest takes the drum, and the note after the bar keeps its length.
    CHECK(atMoment("\\drummode { << { hh4 hh hh hh } \\\\ { bd4 r bd r } >> | bd4 bd2. }", "r",
                   {"sn", "hh", "hhp"}, 1) != "refused");
    CHECK(atMoment("\\drummode { << { hh2 hh } \\\\ { bd2 bd } >> | sn sn | }", "bd",
                   {"bd", "hhp", "hh"},
                   1) == "\\drummode { << { hh2 hh } \\\\ { bd2 [<bd hhp>] } >> | sn sn | }");
    CHECK(atMoment("\\drummode { << { hh4 hh hh hh } \\\\ { bd2 bd } >> | sn sn | }", "hh",
                   {"bd", "hh"},
                   3) == "\\drummode { << { hh4 hh hh [hh] } \\\\ { bd2 bd4 bd } >> | sn2 sn | }");
    // A drum the kit does not have would be lost.
    CHECK(atMoment("\\drummode { << { <hh cb>1 } \\\\ { bd1 } >> }", "bd1", {"bd"}) == "refused");
}

// ---- A staff to and from the drums (zub::score::changeStaff) ----

TEST_CASE("a staff becomes a drum staff and back", "[drums][staves]") {
    using enum sc::StaffKind;
    // A fresh guitar score has nothing to lose, and turns into the fresh drum score and back.
    const std::string guitar = sc::newScore(sc::NewScoreKind::Guitar).text;
    const auto drums = sc::newScore(sc::NewScoreKind::Drums);
    CHECK_FALSE(sc::staffHasMusic(guitar, 0));
    CHECK_FALSE(sc::staffHasMusic(drums.text, 0));
    const auto changed = sc::changeStaff(guitar, 0, Drums);
    REQUIRE(changed);
    CHECK(changed->text == drums.text);
    CHECK(changed->cursor == drums.cursor);
    const auto back = sc::changeStaff(changed->text, 0, Guitar);
    REQUIRE(back);
    CHECK(back->text.find("\\new TabStaff {\n    {\n      \\tabFullNotation\n      r1 |") !=
          std::string::npos);
    const auto banjo = sc::changeStaff(changed->text, 0, Banjo);
    REQUIRE(banjo);
    REQUIRE(sc::staves(banjo->text).size() == 1);
    CHECK(sc::staves(banjo->text)[0].tuning == "banjo-open-g-tuning");
    CHECK(banjo->text.substr(banjo->cursor).starts_with("r1 |"));

    // Music: notes, or a variable of the text.
    CHECK(sc::staffHasMusic(band, 0));
    CHECK(sc::staffHasMusic(band, 1));
    const std::string named = "riff = { c'4\\2 }\n\\score { \\new TabStaff { \\riff } }";
    CHECK(sc::staffHasMusic(named, 0));
    CHECK_FALSE(sc::staffHasMusic("\\score { \\new TabStaff { \\tabFullNotation r1 } }", 0));
    CHECK_FALSE(sc::staffHasMusic(band, 7));
}

TEST_CASE("a drum staff is added below", "[drums][staves]") {
    const auto added = sc::addStaffBelow(band, 0, sc::StaffKind::Drums);
    REQUIRE(added);
    const auto staves = sc::staves(added->text);
    REQUIRE(staves.size() == 3);
    CHECK(staves[1].drums());
    CHECK(staves[1].begin < added->cursor);
    CHECK(added->cursor < staves[1].end);
    CHECK(added->text.substr(added->cursor).starts_with("r1 |"));
    CHECK(eventTexts(added->text).size() == eventTexts(band).size() + 1);

    // Alone in its score: both go into a `<< >>`.
    const auto alone =
        sc::addStaffBelow("\\score {\n  \\new TabStaff { c'4\\2 }\n}\n", 0, sc::StaffKind::Drums);
    REQUIRE(alone);
    CHECK(alone->text == "\\score {\n  <<\n  \\new TabStaff { c'4\\2 }\n  \\new DrumStaff {\n"
                         "    \\drummode {\n      r1 |\n    }\n  }\n  >>\n}\n");
    CHECK(sc::staves(alone->text).size() == 2);

    CHECK(sc::staffAt(band, band.find("e,4")) == 0U);
    CHECK(sc::staffAt(band, band.find("sn4 r2")) == 1U);
    CHECK_FALSE(sc::staffAt(band, 0));
    CHECK(sc::staffAt(alone->text, 0) == std::nullopt);
    CHECK(sc::staffAt("\\score { \\new TabStaff { c'4\\2 } }", 0) == 0U);
}
