// zub::songfiles: a song's own scores, moving it to another artist folder, renaming its \input.
#include "Unique.hpp"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <string>
#include <zub/core/songbook.hpp>
#include <zub/core/songfiles.hpp>

namespace sf = zub::songfiles;
namespace fs = std::filesystem;

namespace {

struct TempLibrary {
    TempLibrary() {
        root = fs::temp_directory_path() / ("zub-songfiles-" + zubtest::uniqueSuffix());
        fs::remove_all(root);
        fs::create_directories(root / "songs" / "chords" / "GlenHansardAndMarketaIrglova");
        fs::create_directories(root / "songs" / "chords" / "GlenHansard");
    }
    ~TempLibrary() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    void write(const fs::path& relative, const std::string& text) const {
        fs::create_directories((root / relative).parent_path());
        std::ofstream(root / relative, std::ios::binary) << text;
    }
    fs::path root;
};

const std::string song = "\\beginsong{Falling Slowly}[by={Glen Hansard, Markéta Irglová}]\n"
                         "\\lilypondfile{GlenHansardAndMarketaIrglova/FallingSlowlyIntro.ly}\n"
                         "\\lilypondfile{GlenHansardAndMarketaIrglova/Once.ly}\n"
                         "\\narrowlilypondfile{ GlenHansardAndMarketaIrglova/FallingSlowlyOutro }\n"
                         "\\lilypondfile{Other/Shared.ly}\n"
                         "\\endsong\n";

} // namespace

TEST_CASE("songfiles: a song's own scores are the referenced ones in its folder", "[songfiles]") {
    TempLibrary lib;
    const auto dir = lib.root / "songs/chords/GlenHansardAndMarketaIrglova";
    lib.write("songs/chords/GlenHansardAndMarketaIrglova/FallingSlowly.tex", song);
    lib.write("songs/chords/GlenHansardAndMarketaIrglova/FallingSlowlyIntro.ly", "{ c }");
    lib.write("songs/chords/GlenHansardAndMarketaIrglova/FallingSlowlyOutro.ly", "{ c }");
    lib.write("songs/chords/GlenHansardAndMarketaIrglova/Unreferenced.ly", "{ c }");
    lib.write("songs/chords/Other/Shared.ly", "{ c }"); // another song's: not its own
    // A score of the same folder named after another song: not this song's to move or delete.
    lib.write("songs/chords/GlenHansardAndMarketaIrglova/Once.ly", "{ c }");
    const auto scores = sf::ownScores(lib.root, dir / "FallingSlowly.tex", song);
    REQUIRE(scores.size() == 2);
    CHECK(scores[0] == dir / "FallingSlowlyIntro.ly");
    CHECK(scores[1] == dir / "FallingSlowlyOutro.ly"); // ".ly" added, spaces trimmed
}

TEST_CASE("songfiles: a move plan renames the song and its scores", "[songfiles]") {
    TempLibrary lib;
    const auto from = lib.root / "songs/chords/GlenHansardAndMarketaIrglova";
    const auto to = lib.root / "songs/chords/GlenHansard";
    lib.write("songs/chords/GlenHansardAndMarketaIrglova/FallingSlowly.tex", song);
    lib.write("songs/chords/GlenHansardAndMarketaIrglova/FallingSlowlyIntro.ly", "{ c }");
    lib.write("songs/chords/GlenHansardAndMarketaIrglova/FallingSlowlyOutro.ly", "{ c }");

    const auto plan = sf::planMove(lib.root, from / "FallingSlowly.tex", song, "GlenHansard");
    REQUIRE(plan);
    CHECK(plan->oldName == "GlenHansardAndMarketaIrglova/FallingSlowly");
    CHECK(plan->newName == "GlenHansard/FallingSlowly");
    REQUIRE(plan->files.size() == 3);
    CHECK(plan->files[0].from == from / "FallingSlowly.tex");
    CHECK(plan->files[0].to == to / "FallingSlowly.tex");
    CHECK(plan->files[1].to == to / "FallingSlowlyIntro.ly");
    CHECK(plan->files[2].to == to / "FallingSlowlyOutro.ly");
    // The song's own references follow it; another folder's stay.
    CHECK(plan->songText ==
          "\\beginsong{Falling Slowly}[by={Glen Hansard, Markéta Irglová}]\n"
          "\\lilypondfile{GlenHansard/FallingSlowlyIntro.ly}\n"
          "\\lilypondfile{GlenHansard/Once.ly}\n"
          "\\narrowlilypondfile{ GlenHansard/FallingSlowlyOutro }\n"
          "\\lilypondfile{Other/Shared.ly}\n"
          "\\endsong\n");

    // A new folder is fine; refusals.
    CHECK(sf::planMove(lib.root, from / "FallingSlowly.tex", song, "MarketaIrglova"));
    CHECK_FALSE(sf::planMove(lib.root, from / "FallingSlowly.tex", song,
                             "GlenHansardAndMarketaIrglova")); // already there
    for (const char* bad : {"", "..", ".hidden", "Glen/Hansard", "Glen Hansard", "Žák", "a\\b"})
        CHECK_FALSE(sf::planMove(lib.root, from / "FallingSlowly.tex", song, bad));
    lib.write("songs/chords/GlenHansard/FallingSlowlyIntro.ly", "{ d }");
    CHECK_FALSE(sf::planMove(lib.root, from / "FallingSlowly.tex", song, "GlenHansard"));
    // Not in an artist folder of a collection.
    CHECK_FALSE(sf::planMove(lib.root, lib.root / "songs/chords/Loose.tex", song, "GlenHansard"));
    CHECK_FALSE(sf::planMove(lib.root, lib.root / "elsewhere/A/B.tex", song, "GlenHansard"));
}

TEST_CASE("songfiles: renameInput renames exactly that song's inputs", "[songfiles]") {
    const std::string book = "\\begin{songs}{titleidx}\r\n"
                             "    % TODO: GlenHansardAndMarketaIrglova/FallingSlowly wish\r\n"
                             "    \\input{GlenHansardAndMarketaIrglova/FallingSlowly}\r\n"
                             "    \\input{ GlenHansardAndMarketaIrglova/FallingSlowly } % note\r\n"
                             "    % \\input{GlenHansardAndMarketaIrglova/FallingSlowly}\r\n"
                             "    \\input{GlenHansardAndMarketaIrglova/FallingSlowlyAgain}\r\n"
                             "    \\include{GlenHansardAndMarketaIrglova/FallingSlowly}\r\n"
                             "\\end{songs}\r\n";
    int renamed = 0;
    const auto out = sf::renameInput(book, "GlenHansardAndMarketaIrglova/FallingSlowly",
                                     "GlenHansard/FallingSlowly", &renamed);
    CHECK(renamed == 3);
    CHECK(out == "\\begin{songs}{titleidx}\r\n"
                 "    % TODO: GlenHansardAndMarketaIrglova/FallingSlowly wish\r\n"
                 "    \\input{GlenHansard/FallingSlowly}\r\n"
                 "    \\input{ GlenHansard/FallingSlowly } % note\r\n"
                 "    % \\input{GlenHansard/FallingSlowly}\r\n"
                 "    \\input{GlenHansardAndMarketaIrglova/FallingSlowlyAgain}\r\n"
                 "    \\include{GlenHansardAndMarketaIrglova/FallingSlowly}\r\n"
                 "\\end{songs}\r\n");
    CHECK(sf::renameInput(book, "Nobody/Nothing", "X/Y", &renamed) == book);
    CHECK(renamed == 0);
}

TEST_CASE("songfiles: retargetScores moves what ownScores moves, no more", "[songfiles]") {
    // "./Old/X.ly" is no in-tree score: neither retargeted nor (ownScores) moved.
    CHECK(sf::retargetScores("\\lilypondfile{./Old/X.ly} \\lilypondfile{ Old/Y }", "Old", "New") ==
          "\\lilypondfile{./Old/X.ly} \\lilypondfile{ New/Y }");
    CHECK_FALSE(zub::songbook::resolveScoreReference("./Old/X.ly"));
    // Another folder, or a folder whose name only starts the same: untouched.
    const std::string other = "\\lilypondfile{Older/X.ly} \\lilypondfile{Else/Old/X.ly}";
    CHECK(sf::retargetScores(other, "Old", "New") == other);
}
