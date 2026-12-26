#include "zub/core/scoreformat.hpp"

#include "scorescan.hpp"
#include "zub/core/drums.hpp"

#include <algorithm>
#include <vector>

namespace zub::score {

namespace {

namespace sd = zub::fretboard::scan_detail;

enum class Kind { Text, Comment, Open, Close, OpenBoth, CloseBoth, Bar };

// A piece of the score that is written as it is, with the white space before it.
struct Token {
    Kind kind = Kind::Text;
    std::string_view text;
    std::size_t begin = 0;
    std::string_view space; // as written
    int lines = 0;          // line breaks before it
    bool spaced = false;    // white space before it, on the same line
    // Filled in by match():
    std::size_t parent = npos;  // the opening token around it
    std::size_t partner = npos; // of an opening or closing token
    static constexpr std::size_t npos = static_cast<std::size_t>(-1);
};

bool opens(const Token& t) {
    return t.kind == Kind::Open || t.kind == Kind::OpenBoth;
}
bool closes(const Token& t) {
    return t.kind == Kind::Close || t.kind == Kind::CloseBoth;
}

// The end of the chord `<...>` at `i`; `i` when it is not closed.
std::size_t chordEnd(const sd::Scanner& scanner, std::size_t i) {
    const std::string_view s = scanner.s;
    std::size_t j = i + 1;
    while (j < s.size()) {
        const char c = s[j];
        if (c == '>')
            return j + 1;
        if (c == '%')
            j = scanner.skipComment(j);
        else if (c == '"')
            j = scanner.skipString(j);
        else if (c == '#' || c == '$')
            j = scanner.skipScheme(j);
        else if (c == '\\' ||
                 ((c == '-' || c == '^' || c == '_') && j + 1 < s.size() && s[j + 1] == '>'))
            j += 2;
        else if (c == '{' || c == '}' || c == '<')
            return i; // no chord
        else
            ++j;
    }
    return i;
}

std::vector<Token> tokens(std::string_view s) {
    const sd::Scanner scanner{s, sd::Names::Any, {}};
    std::vector<Token> out;
    std::size_t i = 0;
    while (true) {
        const std::size_t spaceBegin = i;
        i = scanner.skipSpaces(i);
        if (i >= s.size())
            break;
        Token t;
        t.begin = i;
        t.space = s.substr(spaceBegin, i - spaceBegin);
        t.lines = static_cast<int>(std::ranges::count(t.space, '\n'));
        t.spaced = !t.space.empty();
        const char c = s[i];
        std::size_t end = i + 1;
        if (c == '%') {
            t.kind = Kind::Comment;
            end = scanner.skipComment(i);
        } else if (c == '"') {
            end = scanner.skipString(i);
        } else if (c == '#' || c == '$') {
            end = std::max(end, scanner.skipScheme(i));
        } else if (c == '{') {
            t.kind = Kind::Open;
        } else if (c == '}') {
            t.kind = Kind::Close;
        } else if (c == '|') {
            t.kind = Kind::Bar;
        } else if (s.substr(i).starts_with("<<")) {
            t.kind = Kind::OpenBoth;
            end = i + 2;
        } else if (s.substr(i).starts_with(">>")) {
            t.kind = Kind::CloseBoth;
            end = i + 2;
        } else if (c == '<') {
            end = std::max(end, chordEnd(scanner, i));
        } else if (c == '\\') {
            if (end < s.size() && sd::isLetter(s[end])) {
                while (end < s.size() && sd::isLetter(s[end]))
                    ++end;
                const std::string_view word = s.substr(i + 1, end - i - 1);
                if (word == "markup" || word == "markuplist")
                    end = scanner.skipMarkupArgument(end);
            } else {
                end = std::min(i + 2, s.size()); // `\\`, `\(`, `\3`
            }
        } else if ((c == '-' || c == '^' || c == '_') && end < s.size() &&
                   (s[end] == '>' || s[end] == '|')) {
            end = i + 2; // an articulation
        } else {
            constexpr std::string_view special = "%\"#${}|<>\\-^_";
            while (end < s.size() && !sd::isSpace(s[end]) &&
                   special.find(s[end]) == std::string_view::npos)
                ++end;
        }
        t.text = s.substr(i, end - i);
        if (t.kind == Kind::Comment)
            while (!t.text.empty() && sd::isSpace(t.text.back()))
                t.text.remove_suffix(1);
        out.push_back(t);
        i = end;
    }
    return out;
}

// Finds each token's parent and the pairs of braces; false when they do not match.
bool match(std::vector<Token>& all) {
    std::vector<std::size_t> open;
    for (std::size_t i = 0; i < all.size(); ++i) {
        Token& t = all[i];
        if (closes(t)) {
            if (open.empty() ||
                (all[open.back()].kind == Kind::OpenBoth) != (t.kind == Kind::CloseBoth))
                return false;
            t.partner = open.back();
            all[open.back()].partner = i;
            open.pop_back();
        }
        t.parent = open.empty() ? Token::npos : open.back();
        if (opens(t))
            open.push_back(i);
    }
    return open.empty();
}

// Is the opening token `open`, or one around it, that of lyrics (`\lyricmode {`, `\lyricsto
// "vocal" {`)? A `|` there may be part of a word.
bool isLyrics(const std::vector<Token>& all, std::size_t open) {
    for (; open != Token::npos; open = all[open].parent) {
        for (std::size_t back = 1; back <= 2 && back <= open; ++back) {
            const std::string_view word = all[open - back].text;
            if (word == "\\lyricmode" || word == "\\lyrics" || word == "\\addlyrics" ||
                word == "\\lyricsto")
                return true;
        }
    }
    return false;
}

void spaceBarChecks(std::vector<Token>& all) {
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (all[i].kind != Kind::Bar || isLyrics(all, all[i].parent))
            continue;
        if (i > 0)
            all[i].spaced = true;
        if (i + 1 < all.size())
            all[i + 1].spaced = true;
    }
}

// Every bar of drum music on a line of its own. Bars inside `<< >>` (the voices of a bar) and a
// short block with one bar (`\repeat percent 3 { ... | }`) stay as they are.
void breakDrumBars(std::string_view text, std::vector<Token>& all) {
    const auto newLine = [&all](std::size_t i) {
        if (i < all.size() && all[i].kind != Kind::Comment && all[i].lines == 0)
            all[i].lines = 1;
    };
    for (const auto& [begin, end] : drums::drumBlocks(text)) {
        // From the brace of the \drummode itself; the inner blocks first.
        for (std::size_t open = all.size(); open-- > 0;) {
            const Token& t = all[open];
            if (t.kind != Kind::Open || t.begin + 1 < begin || t.begin >= end)
                continue;
            bool inVoices = false;
            for (std::size_t p = t.parent; p != Token::npos && all[p].begin + 1 >= begin;
                 p = all[p].parent)
                inVoices = inVoices || all[p].kind == Kind::OpenBoth;
            if (inVoices)
                continue;
            bool broken = false; // it has several lines, or a bar after another one
            for (std::size_t i = open + 1; i <= t.partner; ++i) {
                broken = broken ||
                         (all[i].kind == Kind::Bar && all[i].parent == open && i + 1 != t.partner);
                broken = broken || all[i].lines > 0;
            }
            if (!broken || t.partner == open + 1)
                continue;
            newLine(open + 1);
            newLine(t.partner);
            for (std::size_t i = open + 1; i < t.partner; ++i)
                if (all[i].kind == Kind::Bar && all[i].parent == open)
                    newLine(i + 1);
        }
    }
}

std::string write(const std::vector<Token>& all) {
    struct Level {
        std::size_t indent; // of the line that opened it
        std::size_t inside; // of the lines in it
    };
    std::vector<Level> levels;
    std::string out;
    std::size_t indent = 0; // of the current line
    for (std::size_t i = 0; i < all.size(); ++i) {
        const Token& t = all[i];
        const bool lineStart = i == 0 || t.lines > 0;
        if (lineStart) {
            out.append(static_cast<std::size_t>(std::min(t.lines, i == 0 ? 0 : 2)), '\n');
            indent = levels.empty() ? 0 : levels.back().inside;
            // The braces a line begins with close at the level of the line that opened them.
            std::size_t closing = 0;
            while (i + closing < all.size() && closes(all[i + closing]) &&
                   (closing == 0 || all[i + closing].lines == 0))
                ++closing;
            if (closing > 0)
                indent = levels[levels.size() - closing].indent;
            out.append(indent, ' ');
        } else if (t.kind == Kind::Comment) {
            out += t.space; // comments may stand in a column
        } else if (t.spaced) {
            out += ' ';
        }
        out += t.text;
        if (closes(t))
            levels.pop_back();
        if (opens(t)) {
            const bool alone = lineStart && t.kind == Kind::OpenBoth &&
                               (i + 1 >= all.size() || all[i + 1].lines > 0);
            levels.push_back({indent, indent + (alone ? 0U : 2U)});
        }
    }
    return out;
}

} // namespace

std::optional<std::string> format(std::string_view text) {
    std::vector<Token> all = tokens(text);
    if (!match(all))
        return std::nullopt;
    if (all.empty())
        return std::string(text);
    spaceBarChecks(all);
    breakDrumBars(text, all);
    std::string out = write(all);
    const std::size_t last = text.find_last_not_of(" \t\r\n");
    if (text.find('\n', last) != std::string_view::npos)
        out += '\n';
    // Only white space may differ, whatever the score holds.
    if (!std::ranges::equal(all, tokens(out), {}, &Token::text, &Token::text))
        return std::nullopt;
    return out;
}

std::size_t formattedPosition(std::string_view text, std::string_view formatted,
                              std::size_t position, bool after) {
    position = std::min(position, text.size());
    after = after || position == text.size() || sd::isSpace(text[position]);
    auto count = position - static_cast<std::size_t>(
                                std::ranges::count_if(text.substr(0, position), sd::isSpace));
    std::size_t i = 0;
    for (; i < formatted.size() && count > 0; ++i)
        if (!sd::isSpace(formatted[i]))
            --count;
    while (!after && i < formatted.size() && sd::isSpace(formatted[i]))
        ++i;
    return i;
}

} // namespace zub::score
