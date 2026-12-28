#pragma once

// The variables of a score with music in braces (`verseDrums = \drummode { ... }`), shared by
// zub::scoretiming, zub::fretboard, zub::score and zub::fullscore. Private to core.

#include "scorescan.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace zub::score::detail {

struct Definition {
    std::string name;
    std::size_t begin = 0; // of the name
    std::size_t open = 0;  // the `{`
    std::size_t end = 0;   // after the `}`
};

// Those at the top level of the text, in order.
inline std::vector<Definition> definitions(std::string_view text) {
    namespace sd = fretboard::scan_detail;
    const sd::Scanner scanner{text, sd::Names::Any, {}};
    std::vector<Definition> found;
    std::size_t i = 0;
    while (i < text.size()) {
        const char c = text[i];
        if (c == '%') {
            i = scanner.skipComment(i);
        } else if (c == '"') {
            i = scanner.skipString(i);
        } else if (c == '#' || c == '$') {
            i = std::max(i + 1, scanner.skipScheme(i));
        } else if (c == '{') {
            i = std::max(i + 1, scanner.skipBraced(i));
        } else if (sd::isLetter(c) && (i == 0 || text[i - 1] != '\\')) {
            const std::size_t begin = i;
            while (i < text.size() && sd::isLetter(text[i]))
                ++i;
            const std::size_t equals = scanner.skipSpaces(i);
            if (equals >= text.size() || text[equals] != '=')
                continue;
            // Up to the brace only words: `\drummode`, `\relative c'`.
            const std::size_t open = text.find_first_of("{=\"%#<", equals + 1);
            if (open == std::string_view::npos || text[open] != '{')
                continue;
            const std::size_t end = scanner.skipBraced(open);
            found.push_back({std::string(text.substr(begin, i - begin)), begin, open, end});
            i = end;
        } else {
            ++i;
        }
    }
    return found;
}

// The `\name`s written in [begin, end), outside comments, strings and Scheme, in order.
struct Reference {
    std::string name;
    std::size_t begin = 0;
    std::size_t end = 0;
};
inline std::vector<Reference> references(std::string_view text, std::size_t begin,
                                         std::size_t end) {
    namespace sd = fretboard::scan_detail;
    const sd::Scanner scanner{text, sd::Names::Any, {}};
    std::vector<Reference> found;
    end = std::min(end, text.size());
    std::size_t i = begin;
    while (i < end) {
        const char c = text[i];
        if (c == '%') {
            i = scanner.skipComment(i);
        } else if (c == '"') {
            i = scanner.skipString(i);
        } else if (c == '#' || c == '$') {
            i = std::max(i + 1, scanner.skipScheme(i));
        } else if (c == '\\') {
            const std::size_t from = i++;
            while (i < end && sd::isLetter(text[i]))
                ++i;
            if (i > from + 1)
                found.push_back({std::string(text.substr(from + 1, i - from - 1)), from, i});
            else
                ++i; // `\\`, `\3`
        } else {
            ++i;
        }
    }
    return found;
}

} // namespace zub::score::detail
