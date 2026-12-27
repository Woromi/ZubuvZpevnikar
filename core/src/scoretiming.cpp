#include "zub/core/scoretiming.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <map>
#include <system_error>
#include <zub/core/midi.hpp>
#include <zub/core/score.hpp>

#include "scorescan.hpp"

namespace fs = std::filesystem;

namespace zub::scoretiming {

namespace {

// Reads a decimal integer at `i` (after blanks); false when there is none.
bool readInt(std::string_view line, std::size_t& i, long long& value) {
    while (i < line.size() && line[i] == ' ')
        ++i;
    const auto [end, ec] = std::from_chars(line.data() + i, line.data() + line.size(), value);
    if (ec != std::errc{} || end == line.data() + i)
        return false;
    i = static_cast<std::size_t>(end - line.data());
    return true;
}

// `text` with CR LF as LF, like the editor's text.
std::string withoutCr(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i)
        if (text[i] != '\r' || i + 1 >= text.size() || text[i + 1] != '\n')
            out += text[i];
    return out;
}

// Byte offsets of the line starts, to find offsets without scanning from the top each time.
struct Lines {
    std::string_view text;
    std::vector<std::size_t> starts{0};
    explicit Lines(std::string_view t) : text(t) {
        for (std::size_t i = 0; i < t.size(); ++i)
            if (t[i] == '\n')
                starts.push_back(i + 1);
    }
    std::optional<std::size_t> offsetOf(int line, int column) const {
        if (line < 1 || static_cast<std::size_t>(line) > starts.size())
            return std::nullopt;
        const std::size_t from = starts[static_cast<std::size_t>(line) - 1];
        const auto inLine = scoreregion::offsetOf(text.substr(from), 1, column);
        return inLine ? std::optional<std::size_t>(from + *inLine) : std::nullopt;
    }
};

using Events = std::vector<scoreregion::Range>;

// The events of `all` that lie within [begin, end).
Events within(const Events& all, std::size_t begin, std::size_t end) {
    Events out;
    for (const auto& e : all)
        if (e.begin >= begin && e.end <= end)
            out.push_back(e);
    return out;
}

bool isSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

bool isWordChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || (c & 0x80) != 0;
}

// The text of a chord name or a lyric syllable that begins at `at`: up to the next blank, but a
// quoted string whole and not past a closing brace.
std::size_t tokenEnd(std::string_view text, std::size_t at) {
    std::size_t i = at;
    if (i < text.size() && text[i] == '"') {
        for (++i; i < text.size() && text[i] != '"'; ++i)
            if (text[i] == '\\')
                ++i;
        return std::min(i + 1, text.size());
    }
    while (i < text.size() && !isSpace(text[i]) && text[i] != '}')
        ++i;
    return std::max(i, std::min(at + 1, text.size()));
}

// The text from `at` to the next blank, the word-like places where it occurs in `text`.
std::vector<std::size_t> occurrences(std::string_view text, std::string_view word) {
    std::vector<std::size_t> found;
    for (std::size_t at = text.find(word); at != std::string_view::npos;
         at = text.find(word, at + 1)) {
        const bool startsWord = at == 0 || !isWordChar(text[at - 1]);
        const bool endsWord = at + word.size() >= text.size() || isSpace(text[at + word.size()]) ||
                              text[at + word.size()] == '}'; // `la lo}`, as tokenEnd ends it
        if (startsWord && endsWord)
            found.push_back(at);
    }
    return found;
}

// The \score blocks of a text (not in comments or strings).
int scoreCount(std::string_view text) {
    const fretboard::scan_detail::Scanner scanner{text, fretboard::scan_detail::Names::Any, {}};
    int count = 0;
    std::size_t i = 0;
    while (i < text.size()) {
        if (text[i] == '%') {
            i = scanner.skipComment(i);
        } else if (text[i] == '"') {
            i = scanner.skipString(i);
        } else {
            constexpr std::string_view score = "\\score";
            if (text.substr(i).starts_with(score) &&
                (i + score.size() >= text.size() || !isWordChar(text[i + score.size()])))
                ++count;
            ++i;
        }
    }
    return count;
}

} // namespace

std::vector<Note> parseNotes(std::string_view text) {
    std::vector<Note> notes;
    std::size_t start = 0;
    while (start < text.size()) {
        auto end = text.find('\n', start);
        if (end == std::string_view::npos)
            end = text.size();
        std::string_view line = text.substr(start, end - start);
        start = end + 1;
        if (line.ends_with('\r'))
            line.remove_suffix(1);
        // "<kind> <moment: 4 numbers> <line> <column> <length: 2 numbers> <file>", or, in the
        // first lists, "<moment: 4 numbers> <line> <column> <file>".
        Kind kind = Kind::Note;
        std::size_t i = 0;
        bool withLength = false;
        std::optional<double> bar;
        long long number = 0;
        if (!line.empty() && line[0] >= 'a' && line[0] <= 'z') {
            switch (line[0]) {
            case 'n':
                kind = Kind::Note;
                break;
            case 'c':
                kind = Kind::ChordName;
                break;
            case 'm':
                kind = Kind::Melody;
                break;
            case 'l':
                kind = Kind::Lyric;
                break;
            default:
                continue;
            }
            withLength = true;
            i = 1;
            if (i < line.size() && line[i] == '#') { // "#<number>": the printed note
                ++i;
                if (!readInt(line, i, number) || number < 1 || number > 1'000'000'000)
                    continue;
            }
            // ":<num>/<den>": where its bar begins (lists since the bar buttons).
            if (i < line.size() && line[i] == ':') {
                ++i;
                long long num = 0, den = 0;
                std::size_t at = i;
                if (!readInt(line, at, num) || at >= line.size() || line[at] != '/')
                    continue;
                ++at;
                if (!readInt(line, at, den) || den <= 0)
                    continue;
                bar = static_cast<double>(num) / static_cast<double>(den);
                i = at;
            }
        }
        long long v[8];
        const std::size_t count = withLength ? 8 : 6;
        bool ok = true;
        for (std::size_t k = 0; k < count; ++k)
            ok = ok && readInt(line, i, v[k]);
        if (!ok || v[1] <= 0 || v[3] <= 0 || (withLength && v[7] <= 0) || i >= line.size() ||
            line[i] != ' ')
            continue;
        Note note;
        note.kind = kind;
        note.whole = static_cast<double>(v[0]) / static_cast<double>(v[1]) +
                     static_cast<double>(v[2]) / static_cast<double>(v[3]);
        note.line = static_cast<int>(v[4]);
        note.column = static_cast<int>(v[5]);
        if (withLength)
            note.length = static_cast<double>(v[6]) / static_cast<double>(v[7]);
        note.bar = bar;
        note.number = static_cast<int>(number);
        note.file = std::string(line.substr(i + 1));
        notes.push_back(std::move(note));
    }
    return notes;
}

std::vector<PrintedNote> parsePrinted(std::string_view text) {
    std::vector<PrintedNote> printed;
    for (std::size_t start = text.find("p#"); start != std::string_view::npos;
         start = text.find("\np#", start)) {
        if (text[start] == '\n')
            ++start;
        else if (start != 0) { // not at the start of a line (a file name)
            if (text[start - 1] != '\n') {
                ++start;
                continue;
            }
        }
        const std::string_view line = text.substr(start, text.find('\n', start) - start);
        std::size_t i = 2;
        long long v[5];
        bool ok = true;
        for (long long& value : v)
            ok = ok && readInt(line, i, value);
        if (ok && v[0] >= 1 && v[0] <= 1'000'000'000 && v[2] > 0 && v[4] > 0)
            printed.push_back({static_cast<int>(v[0]),
                               static_cast<double>(v[1]) / static_cast<double>(v[2]) +
                                   static_cast<double>(v[3]) / static_cast<double>(v[4])});
    }
    return printed;
}

std::expected<Timeline, std::string> buildTimeline(const Source& source) {
    const auto tempo = midi::tempoMap(source.midi);
    if (!tempo)
        return std::unexpected(tempo.error());
    const std::string copy = withoutCr(source.copy);
    if (!copy.starts_with(source.original))
        return std::unexpected("the score changed since it was built");
    const auto body = score::firstScoreBody(source.original);
    if (!body)
        return std::unexpected("no \\score block");
    const Events originalEvents = scoreregion::musicEvents(source.original);
    const Events blockEvents = within(originalEvents, body->first, body->second);

    const Lines copyLines(copy);
    // The playback score's own copy of the first block's music: its events are the block's events
    // again, in the same order (the generated text adds none).
    Events generated;
    std::string_view generatedText; // the playback score's copy of the block's music
    const std::size_t originalEnd = source.original.size();
    const auto generatedAt = source.generatedFromLine > 0
                                 ? copyLines.offsetOf(source.generatedFromLine, 0)
                                 : std::nullopt;
    if (generatedAt) {
        constexpr std::string_view music = "\\unfoldRepeats \\zubNumbered {\n";
        constexpr std::string_view ampBook = "\\bookOutputName \"zub-playback-amp\"";
        const auto from = copy.find(music, *generatedAt);
        if (from == std::string::npos)
            return std::unexpected("the playback score is missing");
        // The generated music only: up to the closing brace of \unfoldRepeats { ... } (not the
        // \layout and \midi after it, whose words would count as lyrics or chord names).
        // The scanner of the scores skips strings, comments (also %{ ... %} blocks) and Scheme.
        const std::size_t open = from + music.size() - 2; // the `{`
        const std::size_t close =
            fretboard::scan_detail::Scanner{copy, fretboard::scan_detail::Names::Any, {}}
                .skipBraced(open);
        const std::size_t to = std::min({close - 1, copy.find(ampBook, from), copy.size()});
        generated = within(scoreregion::musicEvents(copy), from + music.size(), to);
        if (generated.size() != blockEvents.size())
            return std::unexpected("the playback score's notes do not match the score's");
        generatedText =
            std::string_view(copy).substr(from + music.size(), to - from - music.size());
    }

    const fs::path copyFile = source.copyFile.lexically_normal();
    Timeline timeline;
    timeline.firstBegin = !blockEvents.empty()      ? blockEvents.front().begin
                          : !originalEvents.empty() ? originalEvents.front().begin
                                                    : 0;
    const std::string_view blockText =
        source.original.substr(body->first, body->second - body->first);
    const std::size_t generatedBegin =
        generatedText.empty() ? copy.size()
                              : static_cast<std::size_t>(generatedText.data() - copy.data());
    // A chord name or a lyric syllable of the playback score's copy, as the same word of the
    // block: the n-th occurrence of its text there is the n-th here (the generated text changes
    // notes and tempi, not these); none when the two texts do not have as many of them.
    const auto blockWord = [&](std::size_t at) -> std::optional<std::size_t> {
        const std::size_t end = tokenEnd(copy, at);
        std::string_view word = std::string_view(copy).substr(at, end - at);
        // Up to the next blank (a quoted string may hold some): the occurrences are of that.
        for (std::size_t i = 0; i < word.size(); ++i)
            if (isSpace(word[i])) {
                word = word.substr(0, i);
                break;
            }
        const auto inGenerated = occurrences(generatedText, word);
        const auto inBlock = occurrences(blockText, word);
        const auto index = std::ranges::find(inGenerated, at - generatedBegin);
        if (index == inGenerated.end() || inGenerated.size() != inBlock.size())
            return std::nullopt;
        return body->first + inBlock[static_cast<std::size_t>(index - inGenerated.begin())];
    };

    struct Raw {
        double start;
        double length;
        Kind kind;
        scoreregion::Range range;
        int copy;
    };
    const auto listed = parseNotes(source.notes);
    // The moments each text of the copy is printed at, in reading order: more than one, and a
    // played note says by its number which one it is.
    std::map<int, double> printedAt;
    if (scoreCount(source.original) == 1)
        for (const PrintedNote& note : parsePrinted(source.notes))
            printedAt.emplace(note.number, note.whole);
    std::map<std::pair<int, int>, std::vector<double>> moments; // by {line, column}
    for (const Note& note : listed)
        if (const auto at = printedAt.find(note.number); at != printedAt.end())
            moments[{note.line, note.column}].push_back(at->second);
    for (auto& [position, at] : moments) {
        std::ranges::sort(at);
        at.erase(std::ranges::unique(at, [](double a, double b) { return b - a < 1e-9; }).begin(),
                 at.end());
    }
    std::vector<Raw> raw;
    std::vector<std::pair<double, double>> melody; // {moment, length} of the silent melody
    std::vector<double> barStarts;                 // whole notes, one per note
    for (const Note& note : listed) {
        if (fs::path(note.file).lexically_normal() != copyFile)
            continue;
        if (note.bar)
            barStarts.push_back(*note.bar);
        if (note.kind == Kind::Melody)
            melody.emplace_back(note.whole, note.length);
        const auto at = copyLines.offsetOf(note.line, note.column);
        int copyIndex = 0, copyCount = 1;
        if (const auto number = printedAt.find(note.number); number != printedAt.end()) {
            const auto& all = moments[{note.line, note.column}];
            copyCount = static_cast<int>(all.size());
            copyIndex = static_cast<int>(std::ranges::lower_bound(all, number->second - 1e-9) -
                                         all.begin());
        }
        std::optional<scoreregion::Range> event;
        if (note.kind == Kind::Note || note.kind == Kind::Melody) {
            if (at && *at >= originalEnd) {
                if (const auto g = scoreregion::eventAt(generated, *at))
                    event = blockEvents[*g];
            } else if (at) {
                if (const auto e = scoreregion::eventAt(originalEvents, *at))
                    event = originalEvents[*e];
            }
            // The melody (Devnull) times the lyrics and sounds when it is given an instrument; it
            // is no cue (the editor's caret follows the staves), but it is something that sounds.
            if (note.kind == Kind::Note) {
                if (event)
                    timeline.cues.push_back({tempo->seconds(note.whole), *event, copyIndex});
                else
                    ++timeline.unmapped;
            }
        } else if (at) {
            std::optional<std::size_t> begin;
            if (*at < originalEnd)
                begin = *at;
            else if (*at >= generatedBegin && *at < generatedBegin + generatedText.size())
                begin = blockWord(*at);
            if (begin)
                event = scoreregion::Range{*begin, tokenEnd(source.original, *begin)};
        }
        if (event)
            raw.push_back({note.whole, note.length, note.kind, *event, copyIndex});
        if (event && copyCount > 1)
            timeline.copies.push_back({*event, copyCount});
    }
    std::ranges::sort(timeline.copies, {}, [](const Copies& c) { return c.range.begin; });
    timeline.copies.erase(
        std::ranges::unique(timeline.copies, {}, [](const Copies& c) { return c.range.begin; })
            .begin(),
        timeline.copies.end());
    // A syllable is sung as long as the melody note that begins with it; else (no silent melody:
    // the melody sounds in a staff) until the next syllable, the last one as logged.
    std::vector<double> lyricMoments;
    for (const Raw& r : raw)
        if (r.kind == Kind::Lyric)
            lyricMoments.push_back(r.start);
    std::ranges::sort(lyricMoments);
    for (Raw& r : raw) {
        if (r.kind != Kind::Lyric)
            continue;
        const auto note = std::ranges::find_if(
            melody, [&](const auto& m) { return std::abs(m.first - r.start) < 1e-9; });
        if (note != melody.end() && note->second > 0) {
            r.length = note->second;
            continue;
        }
        const auto next = std::ranges::upper_bound(lyricMoments, r.start + 1e-9);
        if (next != lyricMoments.end())
            r.length = *next - r.start;
    }
    for (const Raw& r : raw) {
        const double start = tempo->seconds(r.start);
        double end = r.length > 0 ? tempo->seconds(r.start + r.length) : start;
        end = std::max(end, start + (r.length > 0 ? 0.0 : minimumSounding));
        timeline.sounds.push_back({start, end, r.kind, r.range, r.copy});
    }
    // The first bar begins with the music, also when it is a \partial one (no bar logged) or
    // holds only rests (no note logged).
    if (!barStarts.empty())
        timeline.bars.push_back(0.0);
    for (const double whole : barStarts)
        timeline.bars.push_back(tempo->seconds(std::max(0.0, whole)));
    std::ranges::sort(timeline.bars);
    timeline.bars.erase(std::ranges::unique(timeline.bars,
                                            [](double a, double b) { return b - a < 1e-6; })
                            .begin(),
                        timeline.bars.end());
    std::ranges::sort(timeline.cues, [](const Cue& a, const Cue& b) {
        return a.seconds != b.seconds ? a.seconds < b.seconds : a.event.begin < b.event.begin;
    });
    std::ranges::sort(timeline.sounds, [](const Sound& a, const Sound& b) {
        return a.start != b.start ? a.start < b.start : a.range.begin < b.range.begin;
    });
    // A chord, or the same music on two staves, lists one event several times.
    timeline.cues.erase(std::ranges::unique(timeline.cues,
                                            [](const Cue& a, const Cue& b) {
                                                return a.event == b.event &&
                                                       std::abs(a.seconds - b.seconds) < 1e-6;
                                            })
                            .begin(),
                        timeline.cues.end());
    timeline.sounds.erase(std::ranges::unique(timeline.sounds,
                                              [](const Sound& a, const Sound& b) {
                                                  return a.range == b.range &&
                                                         std::abs(a.start - b.start) < 1e-6;
                                              })
                              .begin(),
                          timeline.sounds.end());
    return timeline;
}

std::optional<double> startSeconds(const Timeline& timeline, std::size_t caret, int copy) {
    if (timeline.cues.empty())
        return std::nullopt;
    // The event the caret is in, right behind (the follow's caret: the note that just sounded) or
    // before, else the next one that sounds; then its first pass.
    const Cue* first = nullptr;
    for (const Cue& cue : timeline.cues) {
        if (cue.event.end < caret)
            continue;
        if (!first || cue.event.begin < first->event.begin ||
            (cue.event.begin == first->event.begin && cue.seconds < first->seconds))
            first = &cue;
    }
    if (!first)
        return std::nullopt;
    // Before the music of the first \score (a variable's definition aside): from the start, not
    // from its first note (which may follow rests).
    if (copy == 0 && caret <= timeline.firstBegin && first->event.begin >= timeline.firstBegin)
        return 0.0;
    // The first pass of that copy (cues are by time); the event may have fewer copies.
    const auto chosen = std::ranges::find_if(timeline.cues, [&](const Cue& cue) {
        return cue.event == first->event && cue.copy == copy;
    });
    if (chosen != timeline.cues.end())
        return chosen->seconds;
    return first->seconds;
}

std::vector<Sound> soundingAt(const Timeline& timeline, double seconds) {
    std::vector<Sound> now;
    for (const Sound& sound : timeline.sounds)
        if (sound.start <= seconds + 1e-6 && seconds + 1e-6 < sound.end)
            now.push_back(sound);
    return now;
}

std::optional<double> musicEnd(const Timeline& timeline) {
    std::optional<double> end;
    for (const Sound& sound : timeline.sounds)
        end = std::max(end.value_or(sound.end), sound.end);
    for (const Cue& cue : timeline.cues)
        end = std::max(end.value_or(cue.seconds), cue.seconds);
    return end;
}

std::size_t barAt(const Timeline& timeline, double seconds) {
    const auto after = std::ranges::upper_bound(timeline.bars, seconds + 1e-6);
    return after == timeline.bars.begin()
               ? 0
               : static_cast<std::size_t>(after - timeline.bars.begin()) - 1;
}

std::optional<double> previousBar(const Timeline& timeline, double seconds) {
    if (timeline.bars.empty())
        return std::nullopt;
    const std::size_t bar = barAt(timeline, seconds);
    if (seconds - timeline.bars[bar] > barAgain || bar == 0)
        return timeline.bars[bar];
    return timeline.bars[bar - 1];
}

std::optional<double> nextBar(const Timeline& timeline, double seconds) {
    const auto after = std::ranges::upper_bound(timeline.bars, seconds + 1e-6);
    if (after == timeline.bars.end())
        return std::nullopt;
    return *after;
}

const Cue* cueAt(const Timeline& timeline, double seconds) {
    const auto after = std::ranges::upper_bound(timeline.cues, seconds + 1e-6, {}, &Cue::seconds);
    return after == timeline.cues.begin() ? nullptr : &*(after - 1);
}

} // namespace zub::scoretiming
