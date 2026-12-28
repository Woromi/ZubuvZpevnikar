#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

// Changing what a staff of a score is for: notes on strings cannot become drums or the other way
// round, nor a guitar's a bass's, so a staff with notes either loses them or gets a new staff
// beside it. Positions are UTF-8 byte offsets, the text is the whole score, `staff` an index into
// zub::score::staves.
namespace zub::score {

enum class StaffKind { Guitar, Bass, Banjo, Drums };

// The staff whose text (`\new TabStaff { ... }`) the cursor is in or at the edge of, else the one
// that plays the variable the cursor is in, else the score's only one.
std::optional<std::size_t> staffAt(std::string_view text, std::size_t cursor);

// Is there music in the staff that would be lost: a note, or a variable of the text? Rests are
// none, nor is the one chord of a fresh score (newScore).
bool staffHasMusic(std::string_view text, std::size_t staff);

struct StaffEdit {
    std::string text;
    std::size_t cursor = 0; // before the rest of the new staff
};
// The staff becomes an empty one of `kind` (one bar of rest).
std::optional<StaffEdit> changeStaff(std::string_view text, std::size_t staff, StaffKind kind);
// An empty staff of `kind` below this one, played together with it.
std::optional<StaffEdit> addStaffBelow(std::string_view text, std::size_t staff, StaffKind kind);

} // namespace zub::score
