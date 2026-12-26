#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Writing drum notes from a drum kit: LilyPond's drum names in `\drummode` (`bd4`, `<bd hh>8`).
// Positions are UTF-8 byte offsets, as in zub::fretboard, whose edit functions (insertNote,
// replacePitches, ...) take these tokens too.
namespace zub::drums {

// A sound of the drum kit that can be clicked.
struct Piece {
    std::string_view name; // LilyPond's short name: "bd"
    int key;               // General MIDI percussion key (channel 10)
    // Pieces of one group are played by one limb in one place (closed and open hi-hat): staging
    // one takes the place of the other. 0: no group.
    int group;
};

// The kit in the order the notes of a chord are written: from the feet up (`<bd hh>`).
const std::vector<Piece>& kit();

// The kit's piece with this name, also by its long name ("bassdrum" for "bd"); nullptr when the
// kit has none.
const Piece* findPiece(std::string_view name);

// Is `word` a drum of LilyPond's `\drummode` (short or long name; also those the kit does not
// have, like the cowbell)? None of them is a note name of the songbook's languages.
bool isDrumName(std::string_view word);

// `bd`, or `<bd hh>` for several (kit() names, written in the kit's order); "" for none.
std::string token(const std::vector<std::string_view>& names);

// The insides of the text's `\drummode { ... }` and `\drums { ... }` blocks (outside comments,
// strings and Scheme) as [begin, end); an unclosed one reaches to the end of the text.
std::vector<std::pair<std::size_t, std::size_t>> drumBlocks(std::string_view text);

// Is music written at `cursor` drum music? Inside a drum block or a `\new DrumStaff` of the first
// \score; outside every staff when all its staves are drum staves.
bool drumsAt(std::string_view text, std::size_t cursor);

// The kit's names of the ONE note or chord that spans exactly [begin, end) of the score text (an
// event of zub::scoreregion::musicEvents), in the kit's order. Empty unless every note of it is a
// drum of the kit (replacing the others would lose them).
std::vector<std::string_view> namesOfEvent(std::string_view text, std::size_t begin,
                                           std::size_t end);

} // namespace zub::drums
