#include <catch2/catch_test_macros.hpp>
#include <string>
#include <zub/core/bookfile.hpp>
#include <zub/core/instrumentbook.hpp>
#include <zub/core/safety.hpp>
#include <zub/core/song.hpp>

namespace ib = zub::instrumentbook;

TEST_CASE("a song's copy for an instrument is its header and the score", "[instrumentbook]") {
    const std::string song = "% checked\n\\beginsong{Tři [x] sestry}[\n    by={Kapela},\n"
                             "    cap={2}, tun={Drop D},\n    % key={},\n    key={Em}, % sure\n"
                             "    str={D DU}, chr={Em},\n]\n\n\\beginverse\n\\[Em]La ] la\n"
                             "\\endverse\n\\endsong\n";
    const auto copy = ib::songCopy(song, "Kapela/TriSestryFullScore.ly", false);
    REQUIRE(copy);
    INFO(*copy);
    CHECK(copy->starts_with("\\beginsong{Tři [x] sestry}["));
    CHECK(copy->ends_with("]\n\n\\lilypondfile{Kapela/TriSestryFullScore.ly}\n\n\\endsong\n"));
    CHECK(copy->find("beginverse") == std::string::npos);
    // A blank line in the header (a comment's) would end it for TeX.
    CHECK(copy->find("\n\n") == copy->find("]\n\n\\lilypondfile") + 1);
    const auto meta = zub::parseSong(*copy);
    REQUIRE(meta);
    CHECK(meta->value("by") == "Kapela");
    CHECK(meta->value("key") == "Em");
    CHECK(meta->value("pap") == "a4");
    for (const char* gone : {"cap", "tun", "str", "chr"})
        CHECK(meta->value(gone).empty());
    CHECK(zub::safety::unknownConstructs(*copy).empty());
    CHECK(ib::songCopy(song, "Kapela/X.ly", true)->find("cap={2}") != std::string::npos);
    CHECK(ib::songCopy("\\beginsong{A}\nla\n\\endsong", "K/X.ly", true));
    CHECK_FALSE(ib::songCopy("no song", "K/X.ly", true));
}

TEST_CASE("the instrument's book", "[instrumentbook]") {
    zub::bookfile::Settings of;
    of.bookClass = "malyzpevnik";
    of.title = "Kapela";
    of.author = "My";
    of.cover = "img/a5";
    const auto text =
        ib::book(of, {{"", {"A/One"}}, {"Empty", {}}, {"Slow", {"A/Two", "B/Three"}}}, "bicí");
    REQUIRE(text);
    INFO(*text);
    const auto settings = zub::bookfile::readSettings(*text);
    CHECK(settings.bookClass == "velkyzpevnik"); // A4, whatever the book is
    CHECK(settings.title == "Kapela – bicí");
    CHECK(settings.author == "My");
    CHECK(settings.cover.empty());
    CHECK_FALSE(settings.twoColumns);
    const auto book = zub::bookfile::parse(*text);
    REQUIRE(book);
    REQUIRE(book->environments.size() == 2);
    CHECK(book->environments[1].section == "Slow");
    CHECK(book->songs() == std::vector<std::string>{"A/One", "A/Two", "B/Three"});
    CHECK(zub::safety::unknownBookConstructs(*text).empty());
    of.bookClass = "velkyzpevnik";
    CHECK(zub::bookfile::readSettings(*ib::book(of, {{"", {"A/One"}}}, "bicí")).cover == "img/a5");
}
