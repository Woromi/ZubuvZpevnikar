#include "zub/core/scorestaff.hpp"

#include "scorescan.hpp"
#include "scorevariables.hpp"
#include "zub/core/score.hpp"
#include "zub/core/scoreregion.hpp"

#include <algorithm>

namespace zub::score {

namespace {

namespace sd = zub::fretboard::scan_detail;

// The blanks the line of `position` begins with.
std::string indentAt(std::string_view text, std::size_t position) {
    std::size_t begin = position;
    while (begin > 0 && text[begin - 1] != '\n')
        --begin;
    std::size_t end = begin;
    while (end < position && (text[end] == ' ' || text[end] == '\t'))
        ++end;
    return std::string(text.substr(begin, end - begin));
}

StaffEdit emptyStaff(StaffKind kind, const std::string& indent) {
    std::string head;
    if (kind == StaffKind::Drums)
        head = "\\new DrumStaff {\n" + indent + "  \\drummode {\n" + indent + "    ";
    else
        head = std::string("\\new TabStaff ") +
               (kind == StaffKind::Banjo  ? "\\with { stringTunings = #banjo-open-g-tuning } "
                : kind == StaffKind::Bass ? "\\with { stringTunings = #bass-tuning } "
                                          : "") +
               "{\n" + indent + "  {\n" + indent + "    \\tabFullNotation\n" + indent + "    ";
    return {head + "r1 |\n" + indent + "  }\n" + indent + "}", head.size()};
}

// Is the staff written in a `<< ... >>` of its score, where another one can stand beside it?
bool inSimultaneous(std::string_view text, std::size_t position) {
    const sd::Scanner scanner{text, sd::Names::Any, {}};
    std::string open;
    std::size_t i = 0;
    while (i < position) {
        if (text[i] == '%') {
            i = scanner.skipComment(i);
        } else if (text[i] == '"') {
            i = scanner.skipString(i);
        } else if (text[i] == '#' || text[i] == '$') {
            i = std::max(i + 1, scanner.skipScheme(i));
        } else if (text[i] == '\\') {
            i += 2;
        } else if (text.substr(i).starts_with("<<")) {
            open += '<';
            i += 2;
        } else if (text.substr(i).starts_with(">>") && open.ends_with('<')) {
            open.pop_back();
            i += 2;
        } else {
            if (text[i] == '{')
                open += '{';
            else if (text[i] == '}' && open.ends_with('{'))
                open.pop_back();
            ++i;
        }
    }
    return open.ends_with('<');
}

} // namespace

std::optional<std::size_t> staffAt(std::string_view text, std::size_t cursor) {
    const auto all = staves(text);
    for (std::size_t i = 0; i < all.size(); ++i)
        if (all[i].begin <= cursor && cursor <= all[i].end)
            return i;
    // In a variable: the staff that plays it.
    for (const auto& d : detail::definitions(text)) {
        if (cursor < d.begin || cursor > d.end)
            continue;
        for (std::size_t i = 0; i < all.size(); ++i)
            for (const auto& reference : detail::references(text, all[i].headEnd, all[i].end))
                if (reference.name == d.name)
                    return i;
    }
    return all.size() == 1 ? std::optional<std::size_t>(0) : std::nullopt;
}

bool staffHasMusic(std::string_view text, std::size_t staff) {
    const auto all = staves(text);
    if (staff >= all.size())
        return false;
    const std::string_view own = text.substr(all[staff].begin, all[staff].end - all[staff].begin);
    std::vector<std::string_view> notes;
    for (const sd::Event& e : sd::scan(own, sd::Names::Any))
        if (!e.rest)
            notes.push_back(own.substr(e.prefixBegin, e.postEnd - e.prefixBegin));
    if (notes.size() > 1 || (notes.size() == 1 && notes.front() != "<e,\\6 e\\4>1"))
        return true;
    // `\melody`, defined in the text.
    const sd::Scanner scanner{own, sd::Names::Any, {}};
    std::size_t i = 0;
    while (i < own.size()) {
        if (own[i] == '%') {
            i = scanner.skipComment(i);
        } else if (own[i] == '"') {
            i = scanner.skipString(i);
        } else if (own[i] == '\\') {
            std::size_t end = i + 1;
            while (end < own.size() && sd::isLetter(own[end]))
                ++end;
            const std::string name(own.substr(i + 1, end - i - 1));
            i = std::max(end, i + 2);
            if (name.empty())
                continue;
            for (std::size_t at = text.find(name); at != std::string_view::npos;
                 at = text.find(name, at + 1)) {
                const sd::Scanner whole{text, sd::Names::Any, {}};
                const std::size_t after = whole.skipSpaces(at + name.size());
                if ((at == 0 || sd::isSpace(text[at - 1])) && after < text.size() &&
                    text[after] == '=')
                    return true;
            }
        } else {
            ++i;
        }
    }
    return false;
}

std::optional<StaffEdit> changeStaff(std::string_view text, std::size_t staff, StaffKind kind) {
    const auto all = staves(text);
    if (staff >= all.size())
        return std::nullopt;
    const auto& old = all[staff];
    StaffEdit fresh = emptyStaff(kind, indentAt(text, old.begin));
    fresh.cursor += old.begin;
    fresh.text =
        std::string(text.substr(0, old.begin)) + fresh.text + std::string(text.substr(old.end));
    return fresh;
}

std::optional<StaffEdit> addStaffBelow(std::string_view text, std::size_t staff, StaffKind kind) {
    const auto all = staves(text);
    if (staff >= all.size())
        return std::nullopt;
    const auto& above = all[staff];
    const std::string indent = indentAt(text, above.begin);
    const bool beside = inSimultaneous(text, above.begin);
    StaffEdit fresh = emptyStaff(kind, indent);
    std::string out(text.substr(0, above.begin));
    if (!beside)
        out += "<<\n" + indent;
    out += text.substr(above.begin, above.end - above.begin);
    out += "\n" + indent;
    fresh.cursor += out.size();
    out += fresh.text;
    if (!beside)
        out += "\n" + indent + ">>";
    out += text.substr(above.end);
    fresh.text = std::move(out);
    return fresh;
}

} // namespace zub::score
