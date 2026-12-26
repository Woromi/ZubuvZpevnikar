#include "zub/core/drums.hpp"

#include "scorescan.hpp"
#include "zub/core/score.hpp"

#include <algorithm>
#include <array>

namespace zub::drums {

namespace {

namespace sd = zub::fretboard::scan_detail;

// The names of LilyPond's drumpitch-init.ly (its Dutch and "five up" extras left out), sorted.
constexpr auto drumNames = std::to_array<std::string_view>({
    "acousticbassdrum",
    "acousticsnare",
    "agh",
    "agl",
    "bassdrum",
    "bd",
    "bda",
    "boh",
    "bohm",
    "boho",
    "bol",
    "bolm",
    "bolo",
    "cab",
    "cabasa",
    "cb",
    "cgh",
    "cghm",
    "cgho",
    "cgl",
    "cglm",
    "cglo",
    "chinesecymbal",
    "cl",
    "claves",
    "closedhihat",
    "cowbell",
    "crashcymbal",
    "crashcymbala",
    "crashcymbalb",
    "cuim",
    "cuio",
    "cymc",
    "cymca",
    "cymcb",
    "cymch",
    "cymr",
    "cymra",
    "cymrb",
    "cyms",
    "electricsnare",
    "gui",
    "guil",
    "guiro",
    "guis",
    "halfopenhihat",
    "handclap",
    "hc",
    "hh",
    "hhc",
    "hhho",
    "hho",
    "hhp",
    "hiagogo",
    "hibongo",
    "hiconga",
    "highfloortom",
    "hightom",
    "hihat",
    "himidtom",
    "hisidestick",
    "hitimbale",
    "hiwoodblock",
    "loagogo",
    "lobongo",
    "loconga",
    "longguiro",
    "longwhistle",
    "losidestick",
    "lotimbale",
    "lowfloortom",
    "lowmidtom",
    "lowoodblock",
    "lowtom",
    "mar",
    "maracas",
    "mutecuica",
    "mutehibongo",
    "mutehiconga",
    "mutelobongo",
    "muteloconga",
    "mutetriangle",
    "opencuica",
    "openhibongo",
    "openhiconga",
    "openhihat",
    "openlobongo",
    "openloconga",
    "opentriangle",
    "pedalhihat",
    "rb",
    "ridebell",
    "ridecymbal",
    "ridecymbala",
    "ridecymbalb",
    "shortguiro",
    "shortwhistle",
    "sidestick",
    "sn",
    "sna",
    "snare",
    "sne",
    "splashcymbal",
    "ss",
    "ssh",
    "ssl",
    "tamb",
    "tambourine",
    "timh",
    "timl",
    "tomfh",
    "tomfl",
    "tomh",
    "toml",
    "tommh",
    "tomml",
    "tri",
    "triangle",
    "trim",
    "trio",
    "tt",
    "vibraslap",
    "vibs",
    "wbh",
    "wbl",
    "whl",
    "whs",
});
static_assert(std::ranges::is_sorted(drumNames));

// The long names of the kit's pieces.
struct LongName {
    std::string_view name;
    std::string_view piece;
};
constexpr auto longNames = std::to_array<LongName>({
    {"bassdrum", "bd"},
    {"pedalhihat", "hhp"},
    {"lowfloortom", "tomfl"},
    {"snare", "sn"},
    {"sidestick", "ss"},
    {"himidtom", "tommh"},
    {"hightom", "tomh"},
    {"hihat", "hh"},
    {"openhihat", "hho"},
    {"ridecymbal", "cymr"},
    {"ridebell", "rb"},
    {"crashcymbal", "cymc"},
});

std::size_t orderOf(std::string_view name) {
    const auto& pieces = kit();
    return static_cast<std::size_t>(std::ranges::find(pieces, name, &Piece::name) - pieces.begin());
}

} // namespace

const std::vector<Piece>& kit() {
    constexpr int hiHat = 1, snare = 2, ride = 3;
    static const std::vector<Piece> pieces = {
        {"bd", 36, 0},      {"hhp", 44, 0},     {"tomfl", 41, 0}, {"sn", 38, snare},
        {"ss", 37, snare},  {"tommh", 48, 0},   {"tomh", 50, 0},  {"hh", 42, hiHat},
        {"hho", 46, hiHat}, {"cymr", 51, ride}, {"rb", 53, ride}, {"cymc", 49, 0},
    };
    return pieces;
}

const Piece* findPiece(std::string_view name) {
    if (const auto alias = std::ranges::find(longNames, name, &LongName::name);
        alias != longNames.end())
        name = alias->piece;
    const auto& pieces = kit();
    const auto it = std::ranges::find(pieces, name, &Piece::name);
    return it == pieces.end() ? nullptr : &*it;
}

bool isDrumName(std::string_view word) {
    return std::ranges::binary_search(drumNames, word);
}

std::string token(const std::vector<std::string_view>& names) {
    auto sorted = names;
    std::ranges::sort(sorted, {}, orderOf);
    if (sorted.empty())
        return {};
    if (sorted.size() == 1)
        return std::string(sorted.front());
    std::string out = "<";
    for (const std::string_view name : sorted) {
        if (out.size() > 1)
            out += ' ';
        out += name;
    }
    return out + ">";
}

std::vector<std::pair<std::size_t, std::size_t>> drumBlocks(std::string_view text) {
    const sd::Scanner scanner{text, sd::Names::Any, {}};
    std::vector<std::pair<std::size_t, std::size_t>> blocks;
    std::size_t i = 0;
    while (i < text.size()) {
        const char c = text[i];
        if (c == '%') {
            i = scanner.skipComment(i);
        } else if (c == '"') {
            i = scanner.skipString(i);
        } else if (c == '#' || c == '$') {
            i = scanner.skipScheme(i);
        } else if (c == '\\') {
            std::size_t end = i + 1;
            while (end < text.size() && sd::isLetter(text[end]))
                ++end;
            const std::string_view word = text.substr(i + 1, end - i - 1);
            i = std::max(end, std::min(i + 2, text.size()));
            if (word != "drummode" && word != "drums")
                continue;
            const std::size_t open = scanner.skipSpaces(end);
            if (open >= text.size() || text[open] != '{')
                continue;
            i = scanner.skipBraced(open);
            const bool closed = sd::bracesBalanced(text.substr(open, i - open));
            blocks.emplace_back(open + 1, closed ? i - 1 : i);
        } else {
            ++i;
        }
    }
    return blocks;
}

bool drumsAt(std::string_view text, std::size_t cursor) {
    for (const auto& [begin, end] : drumBlocks(text)) {
        if (begin <= cursor && cursor <= end)
            return true;
    }
    const auto staves = score::staves(text);
    for (const score::Staff& staff : staves) {
        if (staff.begin <= cursor && cursor <= staff.end)
            return staff.drums();
    }
    return !staves.empty() && std::ranges::all_of(staves, &score::Staff::drums);
}

std::vector<std::string_view> namesOfEvent(std::string_view text, std::size_t begin,
                                           std::size_t end) {
    std::vector<std::string_view> names;
    for (const sd::Event& e : sd::scan(text, sd::Names::Any)) {
        if (e.prefixBegin != begin || e.postEnd != end || e.definition)
            continue;
        for (const std::size_t at : e.pitches) {
            std::size_t wordEnd = at;
            while (wordEnd < text.size() && sd::isLetter(text[wordEnd]))
                ++wordEnd;
            const Piece* piece = findPiece(text.substr(at, wordEnd - at));
            if (!piece)
                return {};
            names.push_back(piece->name);
        }
        std::ranges::sort(names, {}, orderOf);
        return names;
    }
    return names;
}

} // namespace zub::drums
