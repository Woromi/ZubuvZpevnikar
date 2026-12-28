#include "zub/core/fullscore.hpp"

#include "scorescan.hpp"
#include "scorevariables.hpp"
#include "zub/core/drums.hpp"
#include "zub/core/fretboard.hpp"
#include "zub/core/score.hpp"
#include "zub/core/songoutline.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <utility>

namespace zub::fullscore {

namespace {

namespace sd = zub::fretboard::scan_detail;
using score::detail::Definition;
using score::detail::definitions;
using score::detail::references;

constexpr std::size_t npos = std::string_view::npos;

// Names have letters only: 2 -> "Two"; 1 is not written.
std::string numberWord(int number) {
    static constexpr auto words = std::to_array<std::string_view>(
        {"",         "One",     "Two",     "Three",     "Four",     "Five",    "Six",
         "Seven",    "Eight",   "Nine",    "Ten",       "Eleven",   "Twelve",  "Thirteen",
         "Fourteen", "Fifteen", "Sixteen", "Seventeen", "Eighteen", "Nineteen"});
    if (number < static_cast<int>(words.size()))
        return std::string(words[static_cast<std::size_t>(std::max(0, number))]);
    return numberWord(number / 10) + numberWord(number % 10) + "x";
}

std::string trimmed(std::string_view text) {
    while (!text.empty() && sd::isSpace(text.front()))
        text.remove_prefix(1);
    while (!text.empty() && sd::isSpace(text.back()))
        text.remove_suffix(1);
    return std::string(text);
}

// ---- How long is the music? ----

const std::vector<Definition> kNone; // for reading without variables

// Reads the length of music in whole notes. Nullopt for what it does not know: a wrong length
// would be worse than none.
struct Measure {
    std::string_view text;
    const std::vector<Definition>& defined;
    sd::Scanner scanner;
    double duration = 0.25; // the one in force
    int depth = 0;

    Measure(std::string_view t, const std::vector<Definition>& d)
        : text(t), defined(d), scanner{t, sd::Names::Any, {}} {}

    std::size_t blanks(std::size_t i) const {
        while (i < text.size()) {
            if (sd::isSpace(text[i]))
                ++i;
            else if (text[i] == '%')
                i = scanner.skipComment(i);
            else
                break;
        }
        return i;
    }
    static std::size_t digits(std::string_view s, std::size_t i, double& value) {
        value = 0;
        while (i < s.size() && sd::isDigit(s[i]) && value < 1e6)
            value = value * 10 + (s[i++] - '0');
        return i;
    }
    // `4.`, `1*3/4*8` at `i`, when there is one: it is in force from now on.
    std::size_t readDuration(std::size_t i) {
        double base = 0;
        const std::size_t after = digits(text, i, base);
        if (after == i || base <= 0)
            return i;
        i = after;
        double value = 1 / base;
        for (double part = value; i < text.size() && text[i] == '.'; ++i)
            value += part /= 2;
        while (i + 1 < text.size() && text[i] == '*' && sd::isDigit(text[i + 1])) {
            double number = 0;
            i = digits(text, i + 1, number);
            value *= number;
            if (i + 1 < text.size() && text[i] == '/' && sd::isDigit(text[i + 1])) {
                i = digits(text, i + 1, number);
                if (number > 0)
                    value /= number;
            }
        }
        duration = value;
        return i;
    }

    // One piece of music at `i`: a note, a chord, a block, a command with its music. `i` goes
    // behind it.
    std::optional<double> piece(std::size_t& i) {
        const char c = text[i];
        if (c == '{')
            return block(i);
        if (text.substr(i).starts_with("<<"))
            return together(i);
        if (c == '<') {
            const std::size_t close = text.find('>', i);
            if (close == npos)
                return std::nullopt;
            i = behindNote(close + 1);
            return duration;
        }
        if (c == '\\')
            return command(i);
        if (c == '"') {
            i = scanner.skipString(i);
            return 0;
        }
        if (c == '#' || c == '$') {
            i = std::max(i + 1, scanner.skipScheme(i));
            return 0;
        }
        if (sd::isLetter(c)) {
            const std::size_t begin = i;
            while (i < text.size() && sd::isLetter(text[i]))
                ++i;
            const std::string_view word = text.substr(begin, i - begin);
            if (word != "r" && word != "R" && word != "s" && word != "q" &&
                !sd::parsePitchWord(word, sd::Names::Any) && !drums::isDrumName(word))
                return std::nullopt;
            i = behindNote(i);
            return duration;
        }
        ++i; // `|`, `~`, `(`, ...
        return 0;
    }

    // Behind the octave marks, duration, string, chord name's modifiers and articulations.
    std::size_t behindNote(std::size_t i) {
        while (i < text.size() &&
               (text[i] == '\'' || text[i] == ',' || text[i] == '!' || text[i] == '?'))
            ++i;
        i = readDuration(i);
        if (i < text.size() && (text[i] == ':' || text[i] == '/'))
            while (i < text.size() && !sd::isSpace(text[i]) && text[i] != '}' && text[i] != '|')
                ++i;
        while (i + 1 < text.size() && text[i] == '\\' && sd::isDigit(text[i + 1])) {
            i += 2;
            while (i < text.size() && sd::isDigit(text[i]))
                ++i;
        }
        return scanner.trail(i);
    }

    std::optional<double> block(std::size_t& i) {
        const std::size_t end = scanner.skipBraced(i);
        if (end <= i + 1 || text[end - 1] != '}')
            return std::nullopt;
        ++i;
        double sum = 0;
        for (i = blanks(i); i < end - 1; i = blanks(i)) {
            const auto length = piece(i);
            if (!length)
                return std::nullopt;
            sum += *length;
        }
        i = end;
        return sum;
    }

    std::optional<double> together(std::size_t& i) {
        double longest = 0;
        for (i = blanks(i + 2); i < text.size(); i = blanks(i)) {
            if (text.substr(i).starts_with(">>")) {
                i += 2;
                return longest;
            }
            if (text.substr(i).starts_with("\\\\")) {
                i += 2;
                continue;
            }
            const auto length = piece(i);
            if (!length)
                return std::nullopt;
            longest = std::max(longest, *length);
        }
        return std::nullopt;
    }

    std::optional<double> command(std::size_t& i) {
        const std::size_t begin = ++i;
        while (i < text.size() && sd::isLetter(text[i]))
            ++i;
        if (i == begin) { // `\\`, `\3`, `\(`
            ++i;
            return 0;
        }
        const std::string name(text.substr(begin, i - begin));
        const auto word = [&] {
            i = blanks(i);
            const std::size_t from = i;
            while (i < text.size() && !sd::isSpace(text[i]) && text[i] != '{' && text[i] != '}')
                ++i;
            return text.substr(from, i - from);
        };
        const auto music = [&]() -> std::optional<double> {
            i = blanks(i);
            return i < text.size() ? piece(i) : std::nullopt;
        };
        if (name == "repeat") {
            const std::string_view kind = word();
            double times = 0;
            i = blanks(i);
            i = digits(text, i, times);
            const auto body = music();
            if (!body || times < 1)
                return std::nullopt;
            std::vector<double> endings;
            const std::size_t next = blanks(i);
            if (text.substr(next).starts_with("\\alternative")) {
                i = blanks(next + 12);
                if (i >= text.size() || text[i] != '{')
                    return std::nullopt;
                const std::size_t end = scanner.skipBraced(i);
                for (i = blanks(i + 1); i + 1 < end; i = blanks(i)) {
                    const auto ending = piece(i);
                    if (!ending)
                        return std::nullopt;
                    endings.push_back(*ending);
                }
                i = end;
            }
            double sum = 0;
            for (const double ending : endings)
                sum += ending;
            if (kind == "volta") // as long as it is printed
                return *body + sum;
            // Too few endings: the first one comes again.
            if (!endings.empty())
                sum += std::max(0.0, times - static_cast<double>(endings.size())) * endings.front();
            return times * *body + sum;
        }
        if (name == "tuplet" || name == "times") {
            double a = 0, b = 0;
            i = digits(text, blanks(i), a);
            if (i >= text.size() || text[i] != '/')
                return std::nullopt;
            i = digits(text, i + 1, b);
            i = blanks(i);
            if (name == "tuplet") { // `\tuplet 3/2 4 { ... }`: how they are grouped
                const double kept = duration;
                i = readDuration(i);
                duration = kept;
            }
            const auto inner = music();
            if (!inner || a <= 0 || b <= 0)
                return std::nullopt;
            return name == "tuplet" ? *inner * b / a : *inner * a / b;
        }
        if (name == "grace" || name == "slashedGrace" || name == "acciaccatura" ||
            name == "appoggiatura")
            return music() ? std::optional(0.0) : std::nullopt;
        if (name == "skip") {
            i = readDuration(blanks(i));
            return duration;
        }
        if (name == "partial" || name == "time" || name == "clef" || name == "bar" ||
            name == "language") {
            i = blanks(i);
            if (i < text.size() && text[i] == '"')
                i = scanner.skipString(i);
            else
                word();
            return 0;
        }
        if (name == "key") {
            word();
            return 0;
        }
        if (name == "tempo" || name == "mark" || name == "sectionLabel" || name == "textMark") {
            const std::size_t line = text.find('\n', i);
            i = line == npos ? text.size() : line;
            return 0;
        }
        if (name == "set" || name == "override" || name == "unset" || name == "revert" ||
            name == "tweak") {
            i = scanner.skipPropertyWord(i);
            const std::size_t equals = blanks(i);
            if (equals < text.size() && text[equals] == '=')
                i = scanner.skipValue(equals + 1);
            else if (name == "tweak")
                i = scanner.skipValue(i);
            return 0;
        }
        if (name == "transpose") {
            word();
            word();
            return music();
        }
        if (name == "relative") {
            i = blanks(i);
            if (i < text.size() && text[i] != '{')
                word();
            return music();
        }
        if (name == "markup" || name == "lyricsto")
            return std::nullopt;
        const auto variable = std::ranges::find(defined, name, &Definition::name);
        if (variable != defined.end()) {
            if (++depth > 8)
                return std::nullopt;
            const double kept = std::exchange(duration, 0.25);
            std::size_t at = variable->open;
            const auto length = piece(at);
            duration = kept;
            --depth;
            return length;
        }
        return 0; // `\break`, `\drummode`, `\deadNote`, ...: the music behind it counts
    }
};

std::optional<double> lengthOf(std::string_view text, const std::vector<Definition>& defined,
                               const Definition& definition) {
    Measure measure(text, defined);
    std::size_t at = definition.open;
    return measure.piece(at);
}

// ---- The \score ----

// `\new DrumStaff = "drums" \with { ... } <music>` of the \score.
struct Context {
    std::string type;
    std::size_t begin = 0;
    std::size_t musicBegin = 0; // the music, up to `end`
    std::size_t end = 0;
};

struct Main {
    std::size_t begin = 0, end = 0; // where the contexts are listed (inside the `<< >>`)
    bool wrapped = true;            // there is a `<< >>`
    std::vector<Context> contexts;
};

// The end of one music expression at `i`: a block, or words up to one (`\drummode { ... }`,
// `\lyricsto "x" \words`).
std::optional<std::size_t> endOfMusic(std::string_view text, std::size_t i, std::size_t limit) {
    const sd::Scanner scanner{text, sd::Names::Any, {}};
    const Measure reader(text, kNone);
    i = reader.blanks(i);
    while (i < limit) {
        if (text[i] == '{')
            return scanner.skipBraced(i);
        if (text.substr(i).starts_with("<<")) {
            int depth = 0;
            while (i < limit) {
                if (text[i] == '%')
                    i = scanner.skipComment(i);
                else if (text[i] == '"')
                    i = scanner.skipString(i);
                else if (text.substr(i).starts_with("<<"))
                    ++depth, i += 2;
                else if (text.substr(i).starts_with(">>")) {
                    i += 2;
                    if (--depth == 0)
                        return i;
                } else
                    ++i;
            }
            return std::nullopt;
        }
        if (text[i] == '"') {
            i = reader.blanks(scanner.skipString(i));
            continue;
        }
        if (text[i] != '\\')
            return std::nullopt;
        std::size_t end = i + 1;
        while (end < limit && sd::isLetter(text[end]))
            ++end;
        const std::string_view name = text.substr(i + 1, end - i - 1);
        if (name.empty() || name == "new")
            return std::nullopt;
        const bool takesMusic = name == "chordmode" || name == "drummode" || name == "lyricmode" ||
                                name == "lyricsto" || name == "relative" || name == "transpose";
        if (!takesMusic)
            return end; // a variable
        i = reader.blanks(end);
        while (i < limit && sd::isLetter(text[i])) { // the pitches of \relative, \transpose
            while (i < limit && !sd::isSpace(text[i]) && text[i] != '{')
                ++i;
            i = reader.blanks(i);
        }
    }
    return std::nullopt;
}

std::expected<Main, std::string> readMain(std::string_view text) {
    const auto body = score::firstScoreBody(text);
    if (!body)
        return std::unexpected("there is no \\score");
    const sd::Scanner scanner{text, sd::Names::Any, {}};
    const Measure reader(text, kNone);
    Main main;
    std::size_t i = reader.blanks(body->first);
    const std::size_t limit = body->second;
    main.wrapped = text.substr(i).starts_with("<<");
    if (main.wrapped)
        i += 2;
    main.begin = main.end = i;
    while (true) {
        i = reader.blanks(i);
        if (i >= limit || (main.wrapped && text.substr(i).starts_with(">>")))
            break;
        if (!main.wrapped && !main.contexts.empty())
            break; // `\layout`, `\midi`
        if (!text.substr(i).starts_with("\\new"))
            return std::unexpected("the \\score has something else than \\new contexts");
        Context context;
        context.begin = i;
        i = reader.blanks(i + 4);
        const std::size_t type = i;
        while (i < limit && sd::isLetter(text[i]))
            ++i;
        context.type = std::string(text.substr(type, i - type));
        std::size_t next = reader.blanks(i);
        if (next < limit && text[next] == '=') {
            next = reader.blanks(next + 1);
            i = next < limit && text[next] == '"' ? scanner.skipString(next) : next;
            next = reader.blanks(i);
        }
        if (text.substr(next).starts_with("\\with")) {
            next = reader.blanks(next + 5);
            if (next >= limit || text[next] != '{')
                return std::unexpected("a \\with of the \\score cannot be read");
            i = scanner.skipBraced(next);
        }
        context.musicBegin = i;
        const auto end = endOfMusic(text, i, limit);
        if (!end || *end > limit)
            return std::unexpected("the music of a \\new " + context.type + " cannot be read");
        i = context.end = *end;
        main.contexts.push_back(std::move(context));
        main.end = i;
    }
    if (main.wrapped) {
        if (i >= limit)
            return std::unexpected("the << of the \\score is not closed");
        main.end = i;
    }
    return main;
}

bool startsWithCapital(std::string_view name) {
    return !name.empty() && name.front() >= 'A' && name.front() <= 'Z';
}

// What stands in the music of a context.
struct Content {
    std::vector<std::string> variables; // `\drumsIntro`, in order
    std::string lead;                   // the commands before the music: `\tabFullNotation`
    std::string music;                  // notes (or anything else that is no variable of ours)
};

Content readContent(std::string_view text, const Context& context,
                    const std::vector<Definition>& defined) {
    // Without the wrappers `{ }`, `\drummode { }`, `\chordmode { }`, `\lyricmode { }` around all.
    const Measure reader(text, defined);
    const sd::Scanner scanner{text, sd::Names::Any, {}};
    std::size_t begin = reader.blanks(context.musicBegin), end = context.end;
    while (true) {
        std::size_t open = begin;
        for (const std::string_view mode : {"\\drummode", "\\chordmode", "\\lyricmode"})
            if (text.substr(begin, end - begin).starts_with(mode))
                open = reader.blanks(begin + mode.size());
        if (open >= end || text[open] != '{' || scanner.skipBraced(open) != end)
            break;
        begin = open + 1;
        end = end - 1;
        std::size_t first = begin;
        while (first < end && sd::isSpace(text[first]))
            ++first;
        while (end > first && sd::isSpace(text[end - 1]))
            --end;
        begin = first;
    }
    Content content;
    std::size_t i = begin;
    bool leading = true;
    const auto keep = [&](std::size_t from, std::size_t to) {
        std::string& target = leading ? content.lead : content.music;
        if (!target.empty())
            target += text[from] == '%' || target.ends_with('\n') ? "\n" : " ";
        target += trimmed(text.substr(from, to - from));
        if (text[from] == '%')
            target += '\n';
    };
    while (i < end) {
        if (sd::isSpace(text[i])) {
            ++i;
            continue;
        }
        const std::size_t from = i;
        if (text[i] == '%') {
            i = scanner.skipComment(i);
            keep(from, i);
            continue;
        }
        if (text[i] == '\\' && i + 1 < end && sd::isLetter(text[i + 1])) {
            std::size_t word = i + 1;
            while (word < end && sd::isLetter(text[word]))
                ++word;
            const std::string name(text.substr(i + 1, word - i - 1));
            if (name == "break") {
                i = word;
                continue;
            }
            if (std::ranges::find(defined, name, &Definition::name) != defined.end()) {
                // Music before a variable: nothing the template knows, all of it stays.
                if (!content.music.empty())
                    keep(from, word);
                else
                    content.variables.push_back(name);
                leading = false;
                i = word;
                continue;
            }
            if (leading) {
                std::size_t to = word;
                if (name == "tabFullNotation" || name == "tabChordRepeats") {
                } else if (name == "set" || name == "override") {
                    to = scanner.skipPropertyWord(to);
                    const std::size_t equals = scanner.skipSpaces(to);
                    if (equals < end && text[equals] == '=')
                        to = scanner.skipValue(equals + 1);
                } else if (name == "clef" || name == "time") {
                    to = scanner.skipValue(to);
                } else if (name == "key") {
                    to = scanner.skipValue(scanner.skipValue(to));
                } else {
                    leading = false;
                }
                if (leading) {
                    keep(from, to);
                    i = to;
                    continue;
                }
            }
        }
        // Anything else is music, up to the end.
        leading = false;
        if (!content.variables.empty()) {
            // Behind variables: all of the content stays as it is.
            content.music = trimmed(text.substr(begin, end - begin));
            content.variables.clear();
            return content;
        }
        content.music = trimmed(text.substr(from, end - from));
        return content;
    }
    return content;
}

// Only rests of a length (what this file writes): `R1*8 |`, `s1 |`, also `r1 |` of a new staff.
bool onlyRests(std::string_view music) {
    const std::string text = trimmed(music);
    if (text.empty())
        return true;
    std::size_t i = 0;
    while (i < text.size()) {
        if (text[i] != 'R' && text[i] != 's' && text[i] != 'r')
            return false;
        ++i;
        while (i < text.size() &&
               (sd::isDigit(text[i]) || text[i] == '*' || text[i] == '/' || text[i] == '.'))
            ++i;
        while (i < text.size() && (sd::isSpace(text[i]) || text[i] == '|'))
            ++i;
    }
    return true;
}

// The first note of every variable and of every staff gets its length written, so that it stays
// the same whatever is moved, added or removed before it.
std::string withFirstDurations(std::string_view text, std::size_t* cursor = nullptr) {
    std::vector<std::pair<std::size_t, std::size_t>> pieces;
    for (const Definition& d : definitions(text))
        pieces.emplace_back(d.open, d.end);
    if (const auto main = readMain(text))
        for (const Context& context : main->contexts)
            pieces.emplace_back(context.musicBegin, context.end);
    std::vector<sd::Named> events = sd::scanNamed(text);
    for (const sd::Event& event : sd::scan(text, sd::Names::Any))
        events.push_back({event.begin, event.durBegin, event.durEnd});
    std::ranges::sort(events, {}, &sd::Named::begin);
    std::string out(text);
    for (const auto& [begin, end] : pieces | std::views::reverse) {
        const auto first = std::ranges::lower_bound(events, begin, {}, &sd::Named::begin);
        if (first == events.end() || first->begin >= end || first->durEnd > first->durBegin)
            continue;
        const std::string duration = fretboard::effectiveDuration(text, first->begin);
        out.insert(first->durBegin, duration);
        if (cursor && *cursor >= first->durBegin)
            *cursor += duration.size();
    }
    return out;
}

// Where the rests at the end of the music begin, when its last piece is `R1*8 |` (what this file
// fills a short part up with), and their length in whole notes; {size, 0} without any.
std::pair<std::size_t, double> restsAtEnd(std::string_view music) {
    std::size_t end = music.size();
    while (end > 0 && (sd::isSpace(music[end - 1]) || music[end - 1] == '|'))
        --end;
    std::size_t begin = end;
    while (begin > 0 &&
           (sd::isDigit(music[begin - 1]) || music[begin - 1] == '*' || music[begin - 1] == '/'))
        --begin;
    if (begin == end || begin == 0 || music[begin - 1] != 'R' ||
        (begin > 1 && !sd::isSpace(music[begin - 2]) && music[begin - 2] != '|'))
        return {music.size(), 0};
    const std::string rest = "{" + std::string(music.substr(begin - 1, end - begin + 1)) + "}";
    std::size_t at = 0;
    return {begin - 1, Measure(rest, kNone).piece(at).value_or(0)};
}

// One line of the score: the chords, a staff, the words.
struct Part {
    std::size_t context = npos; // in Main::contexts; npos for one that is added
    std::string prefix;         // "chords", "drums", ...; empty: left as it is
    std::string lead;
    std::string mode;                  // "\\chordmode ", "\\drummode ", "\\lyricmode " or ""
    std::string firstMusic;            // notes that become the first section's
    std::vector<std::string> sections; // as listed in the \score
    std::vector<std::string> versions; // its variables that are versions of a section
    std::vector<std::string> places;   // what it plays, one for each section of the order
};

// What a part listed in each place of `order`: its sections there (the longest common sequence of
// the two), the plain section where it had none.
template <typename BaseOf>
std::vector<std::string> placesOf(const std::vector<std::string>& listed,
                                  const std::vector<std::string>& order, const BaseOf& baseOf) {
    std::vector<std::string> bases;
    std::ranges::transform(listed, std::back_inserter(bases), baseOf);
    std::vector<std::vector<std::size_t>> common(listed.size() + 1,
                                                 std::vector<std::size_t>(order.size() + 1));
    for (std::size_t i = listed.size(); i-- > 0;)
        for (std::size_t k = order.size(); k-- > 0;)
            common[i][k] = bases[i] == order[k] ? common[i + 1][k + 1] + 1
                                                : std::max(common[i + 1][k], common[i][k + 1]);
    std::vector<std::string> places = order;
    for (std::size_t i = 0, k = 0; i < listed.size() && k < order.size();) {
        if (bases[i] == order[k])
            places[k++] = listed[i++];
        else if (common[i + 1][k] >= common[i][k + 1])
            ++i;
        else
            ++k;
    }
    return places;
}

// The instrument of a staff; none for the chords, the words, a melody.
std::optional<score::StaffKind> instrumentOf(std::string_view text, const Context& context) {
    if (context.type == "DrumStaff")
        return score::StaffKind::Drums;
    if (context.type != "TabStaff")
        return std::nullopt;
    const auto tuning = fretboard::tuningAt(text, context.begin).tuning;
    return tuning.isBass()           ? score::StaffKind::Bass
           : tuning.shortString != 0 ? score::StaffKind::Banjo
                                     : score::StaffKind::Guitar;
}

// Is anything but rests written for it?
bool hasNotes(std::string_view text, const Context& context,
              const std::vector<Definition>& defined) {
    const Content content = readContent(text, context, defined);
    return !(content.music.empty() || onlyRests(content.music)) ||
           std::ranges::any_of(content.variables, [&](const std::string& name) {
               const auto d = std::ranges::find(defined, name, &Definition::name);
               return !onlyRests(text.substr(d->open + 1, d->end - d->open - 2));
           });
}

// Of the first \time, in whole notes.
double barLength(std::string_view text) {
    double beats = 0, unit = 0;
    if (const auto at = text.find("\\time "); at != npos) {
        const std::size_t slash = Measure::digits(text, at + 6, beats);
        if (slash < text.size() && text[slash] == '/')
            Measure::digits(text, slash + 1, unit);
    }
    return beats > 0 && unit > 0 ? beats / unit : 1;
}

// `count` bars as a duration: `1*8`, `1*3/4*8`.
std::string barsText(double bar, int count) {
    std::string out = "1";
    if (std::abs(bar - 1) > 1e-9) {
        int unit = 1;
        while (unit < 64 && std::abs(bar * unit - std::round(bar * unit)) > 1e-9)
            unit *= 2;
        out += "*" + std::to_string(std::lround(bar * unit)) + "/" + std::to_string(unit);
    }
    if (count > 1)
        out += "*" + std::to_string(count);
    return out;
}

std::string stringLiteral(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\')
            out += '\\';
        out += c;
    }
    return out + '"';
}

} // namespace

std::vector<Section> sections(std::string_view songText) {
    // One of two: `\iflargepaper\insertchorus\else\insertchorus*\fi` is one chorus.
    std::string once(songText);
    for (std::size_t at = 0; (at = once.find("\\else", at)) != std::string::npos;) {
        const std::size_t end = once.find("\\fi", at);
        if (end == std::string::npos)
            break;
        once.erase(at, end - at);
    }
    const auto parts = songoutline::outline(once, npos).parts;
    std::vector<Section> found;
    std::map<std::string, int> counts;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const auto& part = parts[i];
        std::string base;
        bool capital = true;
        for (const char c : part.kind)
            if (sd::isLetter(c)) {
                base += capital && c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c;
                capital = false;
            }
        if (base.empty())
            continue;
        Section section;
        section.label = part.label;
        // The number in the label: "3.", "R2:"; the same label is the same music again.
        int number = 0;
        for (const char c : part.label)
            if (sd::isDigit(c))
                number = std::min(number * 10 + (c - '0'), 999);
        if (base == "Verse" && number > 0) {
            section.name = base + numberWord(number);
        } else if (base == "Chorus" || base == "Prechorus") {
            section.name = (base == "Prechorus" ? "PreChorus" : base) + numberWord(number);
        } else {
            if (base == "Instrumental")
                base = i == 0 ? "Intro" : i + 1 == parts.size() ? "Outro" : base;
            else if (base == "Verse")
                base = "ExtraVerse"; // \beginverse*: without a number
            const int count = ++counts[base];
            section.name = base + (count > 1 ? numberWord(count) : "");
        }
        if (!part.shown.empty())
            section.firstLine = part.shown.front().text;
        std::erase(section.firstLine, '^');
        for (const std::string_view mark : {"|: ", " :|"})
            if (const auto at = section.firstLine.find(mark); at != std::string::npos)
                section.firstLine.erase(at, mark.size());
        while (!section.firstLine.empty() &&
               std::string_view(" ,.;:!?").find(section.firstLine.back()) != npos)
            section.firstLine.pop_back();
        if (section.firstLine.ends_with("…"))
            section.firstLine.resize(section.firstLine.size() - std::string_view("…").size());
        // Bar lines alone (an instrumental's chords) are no words.
        if (std::ranges::none_of(section.firstLine, [](char c) {
                return sd::isLetter(c) || static_cast<unsigned char>(c) >= 0x80;
            }))
            section.firstLine.clear();
        const auto same = std::ranges::find(found, section.name, &Section::name);
        if (same != found.end())
            section.firstLine = same->firstLine;
        found.push_back(std::move(section));
    }
    return found;
}

std::expected<Arranged, std::string> arrange(std::string_view score,
                                             const std::vector<Section>& song, std::size_t cursor) {
    if (!sd::bracesBalanced(score))
        return std::unexpected("its { } do not match");
    const std::string explicitText = withFirstDurations(score, &cursor);
    const std::string_view text = explicitText;
    const auto defined = definitions(text);
    std::set<std::string> names;
    for (const Definition& d : defined)
        if (!names.insert(d.name).second)
            return std::unexpected("the variable " + d.name + " is defined twice");
    auto main = readMain(text);
    if (!main)
        return std::unexpected(main.error());
    const std::size_t scoreBegin = [&] {
        const std::size_t body = score::firstScoreBody(text)->first;
        return text.substr(0, body).rfind("\\score");
    }();
    if (std::ranges::any_of(defined, [&](const Definition& d) { return d.begin > scoreBegin; }))
        return std::unexpected("there are variables behind the \\score");

    // Variables used in other variables are helpers, no sections.
    std::set<std::string> helpers;
    for (const Definition& d : defined)
        for (const auto& reference : references(text, d.open, d.end))
            if (names.contains(reference.name))
                helpers.insert(reference.name);

    // The section names there are: the song's, and those of the chords.
    std::set<std::string> known;
    for (const Section& section : song)
        known.insert(section.name);
    const auto split = [&](const std::string& name) -> std::pair<std::string, std::string> {
        std::string best;
        for (const std::string& section : known)
            if (name.size() > section.size() && name.ends_with(section) &&
                section.size() > best.size())
                best = section;
        if (best.empty()) {
            // A version: `drumsChorusLast`.
            std::size_t at = npos;
            for (const std::string& section : known)
                for (std::size_t k = name.find(section, 1); k != npos && k <= at;
                     k = name.find(section, k + 1))
                    if (startsWithCapital(std::string_view(name).substr(k + section.size())))
                        at = k;
            if (at != npos)
                best = name.substr(at);
        }
        if (best.empty()) {
            const auto capital =
                std::ranges::find_if(name, [](char c) { return c >= 'A' && c <= 'Z'; });
            best = std::string(capital, name.end());
        }
        return {name.substr(0, name.size() - best.size()), best};
    };
    for (const Definition& d : defined)
        if (d.name.starts_with("chords") && startsWithCapital(std::string_view(d.name).substr(6)))
            known.insert(d.name.substr(6));

    const auto definitionOf = [&](const std::string& name) -> const Definition* {
        const auto it = std::ranges::find(defined, name, &Definition::name);
        return it == defined.end() ? nullptr : &*it;
    };
    const auto bodyOf = [&](const Definition& d) {
        return text.substr(d.open + 1, d.end - d.open - 2);
    };

    // A version of a section: `drumsChorusLast` is played in the place of `drumsChorus`, by the
    // drums alone. Chords of another length make it a section of its own: every part needs it.
    const auto chordsLength = [&](const std::string& section) -> std::optional<double> {
        const Definition* d = definitionOf("chords" + section);
        return d && !onlyRests(bodyOf(*d)) ? lengthOf(text, defined, *d) : std::nullopt;
    };
    const auto rootOf = [&](const std::string& name) {
        std::string best;
        for (const std::string& section : known)
            if (name.starts_with(section) && section.size() > best.size() &&
                startsWithCapital(std::string_view(name).substr(section.size())))
                best = section;
        return best;
    };
    const auto baseOf = [&](std::string name) {
        while (std::ranges::find(song, name, &Section::name) == song.end()) {
            const std::string root = rootOf(name);
            if (root.empty())
                break;
            auto usual = chordsLength(root);
            for (const Definition& d : defined)
                if (!usual && d.name.starts_with("chords") && rootOf(d.name.substr(6)) == root)
                    usual = chordsLength(d.name.substr(6));
            const auto length = chordsLength(name);
            if (usual && length && std::abs(*usual - *length) > 1e-6)
                break;
            name = root;
        }
        return name;
    };

    // The parts: the contexts of the \score, their variables' common prefix.
    Arranged result;
    std::vector<Part> parts;
    std::set<std::string> prefixes;
    // One no other part has. An empty staff takes variables that are written but not listed yet.
    const auto inScore = references(text, main->begin, main->end);
    const auto freshPrefix = [&](const std::string& base, bool empty) {
        for (int n = 1;; ++n) {
            const std::string prefix = base + (n > 1 ? numberWord(n) : "");
            const bool taken =
                prefixes.contains(prefix) || std::ranges::any_of(defined, [&](const Definition& d) {
                    return split(d.name).first == prefix &&
                           (!empty ||
                            std::ranges::find(inScore, d.name, &score::detail::Reference::name) !=
                                inScore.end());
                });
            if (!taken)
                return prefix;
        }
    };
    std::vector<std::string> own; // the order the main section has now
    for (std::size_t c = 0; c < main->contexts.size(); ++c) {
        const Context& context = main->contexts[c];
        Part part;
        part.context = c;
        const bool tab = context.type == "TabStaff";
        const bool staff = tab || context.type == "Staff" || context.type == "DrumStaff";
        const Content content = readContent(text, context, defined);
        std::set<std::string> found;
        for (const std::string& name : content.variables) {
            const auto [prefix, section] = split(name);
            found.insert(section.empty() ? std::string() : prefix);
            part.sections.push_back(section);
        }
        std::string base = context.type == "ChordNames"  ? "chords"
                           : context.type == "DrumStaff" ? "drums"
                           : context.type == "Lyrics"    ? "words"
                           : context.type == "Staff"     ? "melody"
                                                         : "guitar";
        if (staff) {
            const auto tuning = fretboard::tuningAt(text, context.begin).tuning;
            if (tab && tuning.isBass())
                base = "bass";
            else if (tab && tuning.shortString != 0)
                base = "banjo";
        }
        const bool ours = staff || context.type == "ChordNames" || context.type == "Lyrics";
        // Notes written between the sections: the template has no place for them.
        const auto used = references(text, context.musicBegin, context.end);
        const bool mixed =
            !content.music.empty() && std::ranges::any_of(used, [&](const auto& reference) {
                return names.contains(reference.name) &&
                       known.contains(baseOf(split(reference.name).second));
            });
        if (!ours || mixed || found.size() > 1 || found.contains("") ||
            (found.size() == 1 && prefixes.contains(*found.begin()))) {
            // Not the template's: it stays as it is.
            Part other;
            other.context = c;
            parts.push_back(std::move(other));
            continue;
        }
        part.lead = content.lead;
        part.mode = context.type == "ChordNames"  ? "\\chordmode "
                    : context.type == "DrumStaff" ? "\\drummode "
                    : context.type == "Lyrics"    ? "\\lyricmode "
                                                  : "";
        if (!found.empty()) {
            part.prefix = *found.begin();
            if (own.empty() || context.type == "ChordNames")
                own = part.sections;
        } else {
            const bool fresh = onlyRests(content.music) || content.music == "<e,\\6 e\\4>1" ||
                               (context.type == "ChordNames" && content.music == "c1 |");
            part.prefix = freshPrefix(base, fresh);
            if (!fresh) {
                part.firstMusic = content.music;
                result.named.push_back(part.prefix); // completed below
            }
        }
        prefixes.insert(part.prefix);
        parts.push_back(std::move(part));
    }
    const bool hasWords = std::ranges::any_of(
        main->contexts, [](const Context& context) { return context.type == "Lyrics"; });
    if (!hasWords &&
        std::ranges::any_of(song, [](const Section& s) { return !s.firstLine.empty(); }) &&
        !prefixes.contains("words")) {
        Part words;
        words.prefix = freshPrefix("words", true);
        words.mode = "\\lyricmode ";
        parts.push_back(std::move(words));
    }

    // Are they the words this file writes (wordsText), for whatever song it was?
    const auto generatedWords = [&](std::string_view body) {
        const sd::Scanner scanner{body, sd::Names::Any, {}};
        std::size_t i = scanner.skipSpaces(0);
        if (i == body.size())
            return true;
        const auto isLength = [&](std::size_t from) {
            const std::string rest = trimmed(body.substr(from));
            return !rest.empty() && std::ranges::all_of(rest, [](char c) {
                return sd::isDigit(c) || c == '*' || c == '/';
            });
        };
        if (body.substr(i).starts_with("\\skip "))
            return isLength(i + 6);
        if (body.substr(i).starts_with("\\set stanza =")) {
            i = scanner.skipSpaces(i + 13);
            if (i >= body.size() || body[i] != '"')
                return false;
            i = scanner.skipSpaces(scanner.skipString(i));
        }
        if (i >= body.size() || body[i] != '"')
            return false;
        const std::size_t end = scanner.skipString(i);
        const std::string_view line = body.substr(i, end - i);
        return (line == "\"\"" || line.ends_with("...\"")) && isLength(end);
    };
    // Nothing but what this file writes by itself.
    const auto isEmpty = [&](const Part& part, const Definition& d) {
        return part.mode == "\\lyricmode " ? generatedWords(bodyOf(d)) : onlyRests(bodyOf(d));
    };

    // The order of the sections.
    std::vector<std::string> order;
    std::ranges::transform(own, std::back_inserter(order), baseOf);
    if (order.empty()) {
        for (const Section& section : song)
            order.push_back(section.name);
    } else {
        // A section the song has and the score does not: behind the song's one before it.
        for (std::size_t i = 0; i < song.size(); ++i) {
            if (std::ranges::find(order, song[i].name) != order.end())
                continue;
            std::size_t at = 0;
            for (std::size_t before = i; before-- > 0;) {
                // The same occurrence of it (the second chorus of the song: the second here).
                const auto nth = std::ranges::count(
                    song.begin(), song.begin() + static_cast<std::ptrdiff_t>(before) + 1,
                    song[before].name, &Section::name);
                std::ptrdiff_t seen = 0;
                std::optional<std::size_t> place;
                for (std::size_t k = 0; k < order.size() && seen < nth; ++k)
                    if (order[k] == song[before].name) {
                        ++seen;
                        place = k;
                    }
                if (place) {
                    at = *place + 1;
                    break;
                }
            }
            order.insert(order.begin() + static_cast<std::ptrdiff_t>(at), song[i].name);
        }
    }
    for (const Part& part : parts) {
        if (part.prefix.empty())
            continue;
        std::string before;
        for (const Definition& d : defined) {
            const auto [prefix, written] = split(d.name);
            if (prefix != part.prefix || written.empty() || helpers.contains(d.name))
                continue;
            const std::string section = baseOf(written);
            if (std::ranges::find(order, section) == order.end()) {
                // The last place of the one before it.
                const auto last = std::find(order.rbegin(), order.rend(), before);
                order.insert(last == order.rend() ? order.begin() : last.base(), section);
            }
            before = section;
        }
    }
    if (order.empty())
        order.push_back("Song");
    std::vector<std::string> unique;
    for (const std::string& section : order)
        if (std::ranges::find(unique, section) == unique.end())
            unique.push_back(section);

    // What each part plays in each place: the section, or a version of it.
    for (Part& part : parts) {
        if (part.prefix.empty())
            continue;
        for (const Definition& d : defined) {
            const auto [prefix, section] = split(d.name);
            if (prefix == part.prefix && !helpers.contains(d.name) && baseOf(section) != section)
                part.versions.push_back(section);
        }
        const auto emptyOrNone = [&](const std::string& section) {
            const Definition* d = definitionOf(part.prefix + section);
            return !d || isEmpty(part, *d);
        };
        // An empty version of an empty section is none.
        for (std::string& section : part.sections)
            if (std::ranges::find(part.versions, section) != part.versions.end() &&
                emptyOrNone(section) && emptyOrNone(baseOf(section)))
                section = baseOf(section);
        part.places = placesOf(part.sections, order, baseOf);
        // A version that is not listed yet: "Two" in the second place of its section, others in the
        // last one. One place is left to the section itself when it has music.
        for (const std::string& version : part.versions | std::views::reverse) {
            if (std::ranges::find(part.places, version) != part.places.end() ||
                emptyOrNone(version))
                continue;
            const std::string base = baseOf(version);
            std::vector<std::size_t> free;
            std::optional<std::size_t> numbered;
            int nth = 0;
            for (std::size_t k = 0; k < order.size(); ++k) {
                if (order[k] != base)
                    continue;
                ++nth;
                if (part.places[k] != base)
                    continue;
                free.push_back(k);
                if (version == base + numberWord(nth))
                    numbered = k;
            }
            if (free.size() > 1 || (free.size() == 1 && emptyOrNone(base)))
                part.places[numbered.value_or(free.back())] = version;
        }
    }

    // How long a section is: its chords, else the first part that can be measured.
    const double bar = barLength(text);
    std::map<std::string, int> bars;
    for (const std::string& section : unique) {
        bars[section] = 1;
        std::optional<double> length;
        for (const Part& part : parts) {
            if (length || part.prefix.empty() || part.mode == "\\lyricmode ")
                continue;
            std::vector<std::string> written{section};
            std::ranges::copy_if(part.versions, std::back_inserter(written),
                                 [&](const std::string& v) { return baseOf(v) == section; });
            for (const std::string& name : written) {
                const Definition* d = definitionOf(part.prefix + name);
                if (!length && d && !onlyRests(bodyOf(*d)))
                    length = lengthOf(text, defined, *d);
            }
        }
        if (length && *length > 0)
            bars[section] = std::max(1, static_cast<int>(std::ceil(*length / bar - 1e-6)));
    }
    const auto lengthText = [bar](int count) { return barsText(bar, count); };

    // The variables of the parts, in order: kept as written, new, or rests brought to length.
    struct Chunk {
        std::string name;
        std::string text;
        std::size_t begin = npos, end = npos; // in the old text; npos for a new one
    };
    // Each definition with the comments above it and behind it on its line.
    std::string header;
    std::vector<Chunk> chunks;
    std::size_t copied = 0;
    for (const Definition& d : defined) {
        std::size_t end = d.end;
        const std::size_t line = std::min(text.find('\n', end), text.size());
        if (const std::string rest = trimmed(text.substr(end, line - end));
            rest.starts_with('%') && !rest.starts_with("%{"))
            end = line;
        std::size_t begin = copied;
        if (chunks.empty()) {
            // The head of the file is no comment of the first variable.
            const auto blank = text.substr(0, d.begin).rfind("\n\n");
            std::size_t head = blank == npos ? d.begin : blank + 2;
            if (blank == npos)
                while (head > 0 && text[head - 1] != '\n')
                    --head;
            header = trimmed(text.substr(0, head));
            begin = head;
        }
        while (begin < d.begin && sd::isSpace(text[begin]))
            ++begin;
        chunks.push_back({d.name, std::string(text.substr(begin, end - begin)), begin, end});
        copied = end;
    }
    if (chunks.empty())
        header = trimmed(text.substr(0, scoreBegin));
    const std::string between =
        chunks.empty() ? std::string() : trimmed(text.substr(copied, scoreBegin - copied));

    std::vector<Chunk> arranged;
    std::set<std::string> placed;
    std::set<std::string> dropped;
    const auto wordsText = [&](const std::string& section) {
        const auto it = std::ranges::find(song, section, &Section::name);
        const std::string length = lengthText(bars[section]);
        if (it == song.end() || (it->firstLine.empty() && it->label.empty()))
            return "\\skip " + length;
        std::string out;
        if (!it->label.empty())
            out = "\\set stanza = " + stringLiteral(it->label) + "\n  ";
        return out + stringLiteral(it->firstLine.empty() ? "" : it->firstLine + "...") + length;
    };
    for (const Part& part : parts) {
        if (part.prefix.empty())
            continue;
        const bool words = part.mode == "\\lyricmode ";
        const auto place = [&](const std::string& section, const std::string& written) {
            const std::string name = part.prefix + written;
            const bool listed = std::ranges::find(part.places, written) != part.places.end();
            const Definition* d = definitionOf(name);
            if (!d && !listed)
                return; // every place has a version
            const std::string rests = words ? wordsText(section)
                                            : (part.mode == "\\chordmode " ? "s" : "R") +
                                                  lengthText(bars[section]) + " |";
            placed.insert(name);
            if (d) {
                Chunk chunk = *std::ranges::find(chunks, name, &Chunk::name);
                const bool empty = isEmpty(part, *d);
                if (empty && !listed && !helpers.contains(name) && !chunk.text.contains('%')) {
                    dropped.insert(name); // rests that nothing plays
                    return;
                }
                if (empty && part.mode != "\\chordmode " && trimmed(bodyOf(*d)) != rests)
                    chunk.text = chunk.text.substr(0, d->open - chunk.begin) + "{\n  " + rests +
                                 "\n}" + chunk.text.substr(d->end - chunk.begin);
                // Too short: rests up to the end of the section; they give way to what is written.
                if (const auto length = lengthOf(text, defined, *d);
                    !empty && !words && part.mode != "\\chordmode " && length) {
                    const std::string_view body = bodyOf(*d);
                    const auto [notes, rested] = restsAtEnd(body);
                    const auto last = body.substr(0, notes).find_last_not_of(" \t\n");
                    const std::size_t kept = last == npos ? 0 : last + 1;
                    const double missing = bars[section] - (*length - rested) / bar;
                    const auto count = static_cast<int>(std::lround(missing));
                    if (std::abs(missing - count) < 1e-6 && count >= 0 &&
                        std::abs(count * bar - rested) > 1e-6) {
                        const std::string filled =
                            "{" + std::string(body.substr(0, kept)) +
                            (count > 0 ? "\n  R" + lengthText(count) + " |" : "") + "\n}";
                        chunk.text = chunk.text.substr(0, d->open - chunk.begin) + filled +
                                     chunk.text.substr(d->end - chunk.begin);
                        if (count > 0)
                            result.filled.push_back(name);
                    }
                }
                arranged.push_back(std::move(chunk));
                return;
            }
            const bool first = section == order.front() && !part.firstMusic.empty();
            arranged.push_back(
                {name,
                 name + " = " + part.mode + "{\n  " + (first ? part.firstMusic : rests) + "\n}",
                 npos, npos});
            result.added.push_back(name);
            if (first)
                std::ranges::replace(result.named, part.prefix, name);
        };
        for (const std::string& section : unique) {
            place(section, section);
            for (const std::string& version : part.versions)
                if (baseOf(version) == section)
                    place(section, version);
        }
    }
    // Helpers stay in front, in their order. One that uses a section must stay behind it: then
    // nothing is moved.
    std::vector<Chunk> front;
    bool movable = true;
    for (const Chunk& chunk : chunks) {
        if (placed.contains(chunk.name))
            continue;
        const Definition* d = definitionOf(chunk.name);
        for (const auto& reference : references(text, d->open, d->end))
            movable = movable && !placed.contains(reference.name);
        front.push_back(chunk);
    }
    // ... and a section that uses another one keeps its place too.
    for (const Chunk& chunk : chunks)
        if (placed.contains(chunk.name)) {
            const Definition* d = definitionOf(chunk.name);
            for (const auto& reference : references(text, d->open, d->end))
                movable = movable && !placed.contains(reference.name);
        }
    std::vector<Chunk> all;
    if (movable) {
        all = std::move(front);
        all.insert(all.end(), arranged.begin(), arranged.end());
    } else {
        for (const Chunk& chunk : chunks) {
            if (dropped.contains(chunk.name))
                continue;
            const auto it = std::ranges::find(arranged, chunk.name, &Chunk::name);
            all.push_back(it != arranged.end() ? *it : chunk);
        }
        for (const Chunk& chunk : arranged)
            if (chunk.begin == npos)
                all.push_back(chunk);
    }

    // The new text.
    std::string& out = result.text;
    const auto paragraph = [&out](std::string_view piece) {
        if (piece.empty())
            return;
        if (!out.empty())
            out += "\n\n";
        out += piece;
    };
    bool found =
        cursor <= header.size() && cursor < (chunks.empty() ? scoreBegin : chunks[0].begin);
    if (found)
        result.cursor = cursor;
    paragraph(header);
    for (const Chunk& chunk : all) {
        paragraph(chunk.text);
        if (!found && chunk.begin != npos && cursor >= chunk.begin && cursor <= chunk.end) {
            result.cursor =
                out.size() - chunk.text.size() + std::min(cursor - chunk.begin, chunk.text.size());
            found = true;
        }
    }
    paragraph(between);
    if (!out.empty())
        out += "\n\n";
    const std::size_t newScore = out.size();
    out += text.substr(scoreBegin, main->begin - scoreBegin);
    if (!main->wrapped)
        out += "\n  <<\n  ";
    std::size_t at = main->begin;
    const auto listing = [&](const Part& part) {
        std::string music = " {\n";
        if (!part.lead.empty())
            music += "    " + part.lead + "\n";
        for (std::size_t k = 0; k < part.places.size(); ++k) {
            music += "    \\" + part.prefix + part.places[k];
            if (part.mode == "\\chordmode " && k + 1 < part.places.size())
                music += " \\break";
            music += "\n";
        }
        return music + "  }";
    };
    for (const Part& part : parts) {
        if (part.context == npos) {
            // The words: under the staves, their lines begin at the bar.
            while (!out.empty() && sd::isSpace(out.back()))
                out.pop_back();
            out += "\n  \\new Lyrics \\with { \\override LyricText.self-alignment-X = #LEFT }" +
                   listing(part);
            continue;
        }
        const Context& context = main->contexts[part.context];
        if (part.prefix.empty()) {
            out += text.substr(at, context.end - at);
        } else {
            out += text.substr(at, context.musicBegin - at);
            while (sd::isSpace(out.back()))
                out.pop_back();
            out += listing(part);
        }
        at = context.end;
    }
    if (at < main->end || main->wrapped)
        out += text.substr(at, main->end - at);
    if (!main->wrapped)
        out += "\n  >>";
    out += text.substr(main->end);
    if (!found)
        result.cursor = std::min(newScore, out.size());

    // Whatever the text held: every variable and every comment is still there.
    for (const Chunk& chunk : all)
        if (out.find(chunk.text) == npos)
            return std::unexpected("the variable " + chunk.name + " would be lost");
    if (all.size() + dropped.size() != chunks.size() + result.added.size())
        return std::unexpected("variables would be lost");
    return result;
}

score::StaffEdit newText(const std::vector<Section>& song, score::StaffKind instrument) {
    const std::string staff =
        instrument == score::StaffKind::Drums  ? "\\new DrumStaff { }"
        : instrument == score::StaffKind::Bass ? "\\new TabStaff \\with { stringTunings = "
                                                 "#bass-tuning } { \\tabFullNotation }"
        : instrument == score::StaffKind::Banjo
            ? "\\new TabStaff \\with { stringTunings = #banjo-open-g-tuning } { \\tabFullNotation }"
            : "\\new TabStaff { \\tabFullNotation }";
    const std::string empty = "\\include \"zubuvzpevnik.ily\"\n\n\\score {\n  <<\n  \\new "
                              "ChordNames { }\n  " +
                              staff + "\n  >>\n}\n";
    const auto arranged = arrange(empty, song);
    if (!arranged)
        return {empty, 0};
    // Before the rests of the first chords.
    const auto chords = arranged->text.find("  s1");
    return {arranged->text, chords == std::string::npos ? 0 : chords + 2};
}

std::expected<std::set<score::StaffKind>, std::string> instruments(std::string_view text) {
    if (!sd::bracesBalanced(text))
        return std::unexpected("its { } do not match");
    const auto main = readMain(text);
    if (!main)
        return std::unexpected(main.error());
    const auto defined = definitions(text);
    std::set<score::StaffKind> found;
    for (const Context& context : main->contexts)
        if (const auto kind = instrumentOf(text, context); kind && hasNotes(text, context, defined))
            found.insert(*kind);
    return found;
}

std::expected<std::optional<std::string>, std::string> instrumentPart(std::string_view score,
                                                                      score::StaffKind instrument,
                                                                      int capo, bool german,
                                                                      bool flats) {
    if (!sd::bracesBalanced(score))
        return std::unexpected("its { } do not match");
    const std::string explicitText = withFirstDurations(score);
    const std::string_view text = explicitText;
    const auto main = readMain(text);
    if (!main)
        return std::unexpected(main.error());
    const auto defined = definitions(text);
    const auto kindOf = [&](const Context& context) { return instrumentOf(text, context); };
    if (std::ranges::none_of(main->contexts, [&](const Context& context) {
            return kindOf(context) == instrument && hasNotes(text, context, defined);
        }))
        return std::nullopt;

    // Line breaks: every section begins a line, of about four bars. Without them when a length is
    // not known, or in a score with a pickup (the bars would not begin where they are counted).
    const double bar = barLength(text);
    std::string lines;
    const auto listed = std::ranges::find_if(main->contexts, [&](const Context& context) {
        return (context.type == "ChordNames" || kindOf(context) == instrument) &&
               !readContent(text, context, defined).variables.empty();
    });
    if (listed != main->contexts.end() && text.find("\\partial") == npos)
        for (const std::string& name : readContent(text, *listed, defined).variables) {
            const auto length =
                lengthOf(text, defined, *std::ranges::find(defined, name, &Definition::name));
            const double exact = length.value_or(0) / bar;
            int rest = static_cast<int>(std::lround(exact));
            if (rest < 1 || std::abs(exact - rest) > 1e-6) {
                lines.clear();
                break;
            }
            // 5 bars are one line, 6 are 3 + 3, 9 are 4 + 5.
            for (int count = std::max(1, (rest + 2) / 4); count > 0; --count) {
                const int now = count == 1 ? rest : std::min(4, rest - 3 * (count - 1));
                lines += " s" + barsText(bar, now) + " \\break";
                rest -= now;
            }
        }

    std::string out(text.substr(0, main->begin));
    if (!main->wrapped)
        return std::string(text); // the only staff
    if (!lines.empty())
        out += "\n  \\new Devnull {" + lines + " }";
    std::size_t at = main->begin;
    for (const Context& context : main->contexts) {
        const auto kind = kindOf(context);
        out += text.substr(at, context.begin - at);
        at = context.end;
        if (context.type == "Staff" || (kind && kind != instrument))
            continue;
        out += text.substr(context.begin, context.musicBegin - context.begin);
        if (context.type == "ChordNames" && capo > 0 && capo < 12)
            out += " \\transpose " + fretboard::pitchName(60, german, flats) + " " +
                   fretboard::pitchName(60 + capo, german, flats);
        out += text.substr(context.musicBegin, context.end - context.musicBegin);
    }
    out += text.substr(at);
    return out;
}

} // namespace zub::fullscore
