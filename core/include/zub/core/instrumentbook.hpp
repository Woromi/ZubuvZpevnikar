#pragma once

#include <expected>
#include <string>
#include <string_view>
#include <vector>
#include <zub/core/bookfile.hpp>
#include <zub/core/songbook.hpp>

// A songbook for one instrument, made from another songbook for one preview or export only: an A4
// book of its songs that have a full score with that instrument (zub::fullscore::instrumentPart),
// each song being its header and that part. Nothing of it is written into the song library.
namespace zub::instrumentbook {

// The song's copy: its header, then only the score `scoreName` ("Artist/SongFullScore.ly").
// Strumming and chord diagrams go from the header (they are the chord sheet's), the guitar's tuning
// and capo too for another instrument (not `guitar`); the paper is marked as fitting (a long part
// may take two pages). Error when the text is no song.
std::expected<std::string, std::string> songCopy(std::string_view songText,
                                                 std::string_view scoreName, bool guitar);

// The book: a velkyzpevnik with the title "<title> – <instrument>", the author, the index and the
// sections of `of` (empty ones left out), its cover too when it is a velkyzpevnik itself.
std::expected<std::string, std::string> book(const bookfile::Settings& of,
                                             const std::vector<songbook::Section>& sections,
                                             std::string_view instrument);

} // namespace zub::instrumentbook
