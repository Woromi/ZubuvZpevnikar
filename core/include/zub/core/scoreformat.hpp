#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace zub::score {

// The score (LF line ends) with tidy white space, nothing else changed: two spaces of indent for
// each level of `{ }` and `<< >>` (the music after a `<<` alone on its line stays at its level,
// like the songbook's scores), one space between the tokens of a line, a space around bar checks,
// no spaces at line ends, at most one blank line. In drum music every bar has a line of its own,
// and so have the braces around several bars; elsewhere the line breaks stay (they follow the
// phrases of a tab). Comments, strings, Scheme, chords and markup are kept as they are, so their
// further lines are not indented anew. Nullopt when the braces do not match (or when more than
// white space would change).
std::optional<std::string> format(std::string_view text);

// Where a byte position of `text` is in `formatted`, the same text with other white space: before
// the same character, or, with `after` (the end of a selection) or in white space, right behind
// the last one before it.
std::size_t formattedPosition(std::string_view text, std::string_view formatted,
                              std::size_t position, bool after = false);

} // namespace zub::score
