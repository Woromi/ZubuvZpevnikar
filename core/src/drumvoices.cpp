#include "zub/core/drumvoices.hpp"

#include "scorescan.hpp"
#include "zub/core/drums.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <utility>

namespace zub::drums {

namespace {

namespace sd = zub::fretboard::scan_detail;
using scoreregion::Range;

constexpr int whole = 1024; // ticks of a whole note
constexpr int smallest = whole / 128;

struct Note {
    std::string name;
    std::string post = {}; // the articulations written after it (`->`)
    bool ghost = false;    // `\parenthesize`
    std::string flam = {}; // the grace note before it, as written: `\slashedGrace sn8`
    std::size_t at = 0;    // where the name is in the text
    std::size_t ghostAt = 0, ghostEnd = 0; // ... and the `\parenthesize ` before it or its chord
};

struct Duration {
    std::size_t at = 0; // where it is, or would be, written
    bool written = false;
    std::string text = {}; // the one in force: its own or the one before
};

// A note, chord or rest of the text; a flam's grace note is part of the note after it.
struct Event {
    std::size_t begin = 0; // with the grace note
    std::size_t core = 0;  // without it
    std::size_t end = 0;
    Duration own;
    Duration first; // the grace note's when there is one, else its own
    int ticks = 0;
    bool plain = false;      // something this file can write again
    std::string grace;       // a grace note (not yet part of its note): its command
    std::vector<Note> notes; // none for a rest
};

int ticksOf(std::string_view duration) {
    int number = 0;
    std::size_t i = 0;
    for (; i < duration.size() && sd::isDigit(duration[i]); ++i)
        number = number * 10 + (duration[i] - '0');
    if (number < 1 || number > 128 || whole % number != 0)
        return 0;
    int ticks = whole / number;
    for (int part = ticks; i < duration.size(); ++i) {
        part /= 2;
        ticks += part;
    }
    return ticks % smallest == 0 ? ticks : 0;
}

// The longest note of at most `ticks` that is written with one dot or none.
std::pair<int, std::string> longestNote(int ticks) {
    for (int number = 1; number <= 128; number *= 2) {
        const int plain = whole / number;
        const int dotted = plain + plain / 2;
        if (dotted <= ticks && dotted % smallest == 0)
            return {dotted, std::to_string(number) + "."};
        if (plain <= ticks)
            return {plain, std::to_string(number)};
    }
    return {smallest, "128"};
}

bool isBlank(std::string_view text) {
    return std::ranges::all_of(text, sd::isSpace);
}

std::string_view trim(std::string_view text) {
    while (!text.empty() && sd::isSpace(text.front()))
        text.remove_prefix(1);
    while (!text.empty() && sd::isSpace(text.back()))
        text.remove_suffix(1);
    return text;
}

std::string_view canonical(std::string_view name) {
    const Piece* piece = findPiece(name);
    return piece ? piece->name : name;
}

constexpr std::string_view ghostCommand = "\\parenthesize";

// The snare or a tom: what an accent, a ghost note or a flam in a chord with a cymbal means.
bool isHead(const Note& note) {
    return upperVoice(note.name, VoiceRule::HandsFeet) &&
           !upperVoice(note.name, VoiceRule::CymbalsDrums);
}

// The note of a chord that has its accent: its first head, else the last one.
Note& mainNote(std::vector<Note>& notes) {
    const auto head = std::ranges::find_if(notes, isHead);
    return head == notes.end() ? notes.back() : *head;
}

Event readEvent(std::string_view text, const sd::Event& e, std::string& inForce) {
    Event out;
    out.begin = out.core = e.prefixBegin;
    out.end = e.postEnd;
    if (e.durEnd > e.durBegin)
        inForce = std::string(text.substr(e.durBegin, e.durEnd - e.durBegin));
    out.own = out.first = {e.durBegin, e.durEnd > e.durBegin, inForce};
    out.ticks = ticksOf(inForce);
    const std::string_view prefix = trim(text.substr(e.prefixBegin, e.begin - e.prefixBegin));
    const bool ghosts = prefix == ghostCommand;
    if (prefix == "\\grace" || prefix == "\\slashedGrace" || prefix == "\\acciaccatura" ||
        prefix == "\\appoggiatura")
        out.grace = std::string(prefix);
    if (e.definition || !(prefix.empty() || ghosts || !out.grace.empty()) || out.ticks == 0)
        return out;
    if (e.rest) {
        out.plain = prefix.empty();
        return out;
    }
    if (e.pitches.empty() || (e.chord && e.closeAt >= text.size()))
        return out;
    std::size_t gap = e.begin + (e.chord ? 1 : 0); // what stands before each name
    for (const std::size_t at : e.pitches) {
        std::size_t end = at;
        while (end < text.size() && sd::isLetter(text[end]))
            ++end;
        const std::string_view name = text.substr(at, end - at);
        const std::string_view before = trim(text.substr(gap, at - gap));
        if (!isDrumName(name) || !(before.empty() || before == ghostCommand))
            return out;
        Note note{std::string(name)};
        note.at = at;
        note.ghost = ghosts || !before.empty();
        note.ghostAt = ghosts ? e.prefixBegin : at;
        note.ghostEnd = ghosts ? e.begin : at;
        if (!before.empty())
            note.ghostAt = static_cast<std::size_t>(before.data() - text.data());
        out.notes.push_back(std::move(note));
        gap = end;
    }
    const std::size_t notesEnd = e.chord ? e.closeAt : e.pitchEnd;
    const std::size_t coreEnd = std::max(e.durEnd, e.chord ? e.closeAt + 1 : e.pitchEnd);
    const std::string_view post = text.substr(coreEnd, e.postEnd - coreEnd);
    if (!isBlank(text.substr(gap, notesEnd - gap)) ||
        post.find_first_of("()~[]") != std::string_view::npos)
        return out;
    mainNote(out.notes).post = std::string(post);
    out.plain = out.grace.empty() || (out.notes.size() == 1 && !out.notes.front().ghost);
    return out;
}

// `<< { ... } \\ { ... } >>`: the insides of the braces are [open, close).
struct Voiced {
    std::size_t begin = 0, end = 0;
    std::array<std::size_t, 2> open{}, close{};
};

std::vector<Voiced> voicedPassages(std::string_view text) {
    const sd::Scanner scanner{text, sd::Names::Any, {}};
    const auto braced = [&](std::size_t at, std::size_t& open, std::size_t& close) {
        at = scanner.skipSpaces(at);
        if (at >= text.size() || text[at] != '{')
            return sd::Scanner::npos;
        const std::size_t end = scanner.skipBraced(at);
        open = at + 1;
        close = end - 1;
        return scanner.skipSpaces(end);
    };
    std::vector<Voiced> found;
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
            i += 2;
        } else if (text.substr(i).starts_with("<<")) {
            Voiced v;
            v.begin = i;
            i += 2;
            const std::size_t between = braced(i, v.open[0], v.close[0]);
            if (between == sd::Scanner::npos || !text.substr(between).starts_with("\\\\"))
                continue;
            const std::size_t after = braced(between + 2, v.open[1], v.close[1]);
            if (after == sd::Scanner::npos || !text.substr(after).starts_with(">>"))
                continue;
            i = v.end = after + 2;
            found.push_back(v);
        } else {
            ++i;
        }
    }
    return found;
}

// A bar's length: the last `\time N/D` before `position`, else 4/4.
int barTicks(std::string_view text, std::size_t position) {
    const sd::Scanner scanner{text, sd::Names::Any, {}};
    int ticks = whole;
    std::size_t i = 0;
    while (i < position) {
        if (text[i] == '%') {
            i = scanner.skipComment(i);
        } else if (text[i] == '"') {
            i = scanner.skipString(i);
        } else if (text.substr(i).starts_with("\\time") && i + 5 < text.size() &&
                   !sd::isLetter(text[i + 5])) {
            i = scanner.skipSpaces(i + 5);
            const auto number = [&] {
                int n = 0;
                for (; i < text.size() && sd::isDigit(text[i]) && n < 1000; ++i)
                    n = n * 10 + (text[i] - '0');
                return n;
            };
            const int beats = number();
            if (i < text.size() && text[i] == '/') {
                ++i;
                if (const int unit = number(); beats > 0 && unit > 0 && whole % unit == 0)
                    ticks = beats * (whole / unit);
            }
        } else {
            ++i;
        }
    }
    return ticks;
}

// One voice of one bar: what is hit at which tick, and where a rest is written.
struct Line {
    std::map<int, std::vector<Note>> hits;
    std::set<int> rests;
};

// A passage of whole bars: a run of notes, or two voices.
struct Passage {
    bool readable = false;
    bool voiced = false;
    std::size_t begin = 0, end = 0;
    int barLength = whole;
    int bars = 0;
    struct Placed {
        std::size_t event;
        int bar;
        int tick; // in the bar
    };
    std::array<std::vector<Placed>, 2> voices; // the first one only for a run
};

struct Score {
    std::string_view text;
    std::vector<Event> events;
    std::vector<Voiced> voiced;

    explicit Score(std::string_view t) : text(t), voiced(voicedPassages(t)) {
        std::string inForce = "4";
        for (const sd::Event& e : sd::scan(t, sd::Names::Any))
            add(readEvent(t, e, inForce));
        if (!events.empty() && !events.back().grace.empty())
            events.back().plain = false;
    }

    // A grace note becomes the flam of the note right after it; one without such a note cannot be
    // written again.
    void add(Event event) {
        if (!events.empty() && !events.back().grace.empty()) {
            Event& grace = events.back();
            if (grace.plain && event.plain && event.grace.empty() && !event.notes.empty() &&
                isBlank(text.substr(grace.end, event.begin - grace.end))) {
                const Note& small = grace.notes.front();
                const auto same = std::ranges::find(event.notes, small.name, &Note::name);
                Note& note = same == event.notes.end() ? mainNote(event.notes) : *same;
                note.flam = grace.grace + " " + small.name + grace.own.text + small.post;
                event.begin = grace.begin;
                event.first = grace.own;
                grace = std::move(event);
                return;
            }
            grace.plain = false;
        }
        events.push_back(std::move(event));
    }

    std::optional<std::size_t> eventSpanning(std::size_t begin, std::size_t end) const {
        for (std::size_t i = 0; i < events.size(); ++i)
            if (events[i].core == begin && events[i].end == end)
                return i;
        return std::nullopt;
    }

    // Places the events first .. last on bars; false when they do not fill whole ones.
    bool place(Passage& passage, std::size_t voice, std::size_t first, std::size_t last) const {
        int at = 0;
        for (std::size_t i = first; i <= last; ++i) {
            const Event& e = events[i];
            const int bar = at / passage.barLength;
            if (!e.plain || (at + e.ticks - 1) / passage.barLength != bar)
                return false;
            passage.voices[voice].push_back({i, bar, at % passage.barLength});
            at += e.ticks;
        }
        passage.bars = at / passage.barLength;
        return at % passage.barLength == 0;
    }

    Passage passageAt(std::size_t index) const {
        const Event& event = events[index];
        Passage p;
        p.barLength = barTicks(text, event.begin);
        for (const Voiced& v : voiced) {
            if (event.begin < v.begin || event.end > v.end)
                continue;
            p.voiced = true;
            p.begin = v.begin;
            p.end = v.end;
            std::array<int, 2> bars{};
            for (std::size_t voice = 0; voice < 2; ++voice) {
                std::optional<std::size_t> first, last;
                std::size_t gap = v.open[voice];
                const auto onlyBarChecks = [&](std::size_t to) {
                    return std::ranges::all_of(text.substr(gap, to - gap),
                                               [](char c) { return sd::isSpace(c) || c == '|'; });
                };
                for (std::size_t i = 0; i < events.size(); ++i) {
                    if (events[i].begin < v.open[voice] || events[i].end > v.close[voice])
                        continue;
                    if (!onlyBarChecks(events[i].begin))
                        return p;
                    gap = events[i].end;
                    if (!first)
                        first = i;
                    last = i;
                }
                if (!first || !onlyBarChecks(v.close[voice]) || !place(p, voice, *first, *last))
                    return p;
                bars[voice] = p.bars;
            }
            p.readable = bars[0] == bars[1];
            return p;
        }

        // A run: the events with nothing but spaces between them.
        std::size_t first = index, last = index;
        while (first > 0 && events[first - 1].end <= events[first].begin &&
               isBlank(
                   text.substr(events[first - 1].end, events[first].begin - events[first - 1].end)))
            --first;
        while (last + 1 < events.size() && events[last].end <= events[last + 1].begin &&
               isBlank(text.substr(events[last].end, events[last + 1].begin - events[last].end)))
            ++last;
        p.begin = events[first].begin;
        p.end = events[last].end;
        p.readable = !inVoiceOrTuplet(p.begin) && place(p, 0, first, last);
        return p;
    }

    // Is `position` in a `{ }` that is one voice of a `<< \\ >>` (which voicedPassages could not
    // read), or a tuplet's?
    bool inVoiceOrTuplet(std::size_t position) const {
        const std::size_t open = sd::enclosingBlockStart(text, position);
        if (open == 0)
            return false;
        std::string_view before = text.substr(0, open - 1);
        while (!before.empty() && sd::isSpace(before.back()))
            before.remove_suffix(1);
        if (before.ends_with("<<") || before.ends_with("\\\\"))
            return true;
        const sd::Scanner scanner{text, sd::Names::Any, {}};
        if (text.substr(scanner.skipSpaces(scanner.skipBraced(open - 1))).starts_with("\\\\"))
            return true;
        const std::size_t command = before.find_last_of("\\{}|");
        return command != std::string_view::npos &&
               (before.substr(command).starts_with("\\tuplet") ||
                before.substr(command).starts_with("\\times"));
    }

    Line lineOf(const Passage& passage, std::size_t voice, int bar) const {
        Line line;
        for (const auto& placed : passage.voices[voice]) {
            if (placed.bar != bar)
                continue;
            const Event& e = events[placed.event];
            if (e.notes.empty())
                line.rests.insert(placed.tick);
            else
                line.hits[placed.tick] = e.notes;
        }
        return line;
    }
};

// A note or chord as text: its grace notes (each with a space behind it) and its drums, from the
// feet up like zub::drums::token.
struct NotesText {
    std::string flams;
    std::string drums;
};

NotesText textOf(std::vector<Note> notes) {
    std::ranges::stable_sort(notes, {}, [](const Note& note) {
        return std::ranges::find(kit(), canonical(note.name), &Piece::name) - kit().begin();
    });
    NotesText out;
    for (const Note& note : notes) {
        if (!note.flam.empty())
            out.flams += note.flam + " ";
        if (!out.drums.empty())
            out.drums += ' ';
        if (note.ghost)
            out.drums += std::string(ghostCommand) + " ";
        out.drums += note.name;
    }
    if (notes.size() > 1)
        out.drums = "<" + out.drums + ">";
    return out;
}

// A voice of one bar as text, with where each hit's note is in it (without its grace note).
struct Written {
    std::string text;
    std::map<int, Range> at;
    std::string lastDuration;
};

Written writeLine(const Line& line, int length) {
    Written out;
    const auto add = [&](const std::string& notes, const std::string& duration,
                         const std::string& post, const std::string& flams = {}) {
        if (!out.text.empty())
            out.text += ' ';
        out.text += flams;
        if (!flams.empty())
            out.lastDuration.clear(); // the grace note's is in force
        const std::size_t begin = out.text.size();
        out.text += notes;
        if (duration != out.lastDuration)
            out.text += duration;
        out.lastDuration = duration;
        out.text += post;
        return Range{begin, out.text.size()};
    };
    // Rests that lie on their own multiples, like the notes a reader counts by.
    const auto rest = [&](int from, int to) {
        if (from == 0 && to == length)
            if (const auto [ticks, duration] = longestNote(length); ticks == length) {
                add("r", duration, {});
                return;
            }
        while (from < to) {
            int ticks = whole;
            int number = 1;
            while (ticks > smallest && (ticks > to - from || from % ticks != 0)) {
                ticks /= 2;
                number *= 2;
            }
            add("r", std::to_string(number), {});
            from += ticks;
        }
    };
    int position = 0;
    for (auto hit = line.hits.begin(); hit != line.hits.end(); ++hit) {
        const auto& [tick, notes] = *hit;
        rest(position, tick);
        const auto next = std::next(hit);
        int end = next == line.hits.end() ? length : next->first;
        if (const auto silence = line.rests.upper_bound(tick); silence != line.rests.end())
            end = std::min(end, *silence);
        std::string post;
        for (const Note& note : notes)
            post += note.post;
        const auto [ticks, duration] = longestNote(end - tick);
        const NotesText written = textOf(notes);
        out.at[tick] = add(written.drums, duration, post, written.flams);
        position = tick + ticks;
    }
    rest(position, length);
    return out;
}

struct Edit {
    std::size_t begin;
    std::size_t end;
    std::string text;
};

// Collects edits of the score. A note after a changed passage that writes no duration of its own
// carried the old one: it gets it written.
struct Edits {
    const Score& score;
    std::vector<Edit> all;

    void replace(std::size_t begin, std::size_t end, std::string text,
                 const std::string& lastDuration) {
        all.push_back({begin, end, std::move(text)});
        const auto next =
            std::ranges::find_if(score.events, [end](const Event& e) { return e.begin >= end; });
        if (next != score.events.end() && !next->first.written && next->first.text != lastDuration)
            all.push_back({next->first.at, next->first.at, next->first.text});
    }
    // Drops the durations that would go into a passage that is replaced itself.
    void finish() {
        std::erase_if(all, [replaced = all](const Edit& e) {
            return e.begin == e.end && std::ranges::any_of(replaced, [&](const Edit& other) {
                       return other.begin < other.end && other.begin <= e.begin &&
                              e.begin <= other.end;
                   });
        });
        std::ranges::sort(all, {}, &Edit::begin);
    }
    std::string apply() const {
        std::string out;
        std::size_t copied = 0;
        for (const Edit& e : all) {
            out += score.text.substr(copied, e.begin - copied);
            out += e.text;
            copied = e.end;
        }
        out += score.text.substr(copied);
        return out;
    }
    // Where a position of the old text that no edit covers is in the new one.
    std::size_t moved(std::size_t position) const {
        std::size_t out = position;
        for (const Edit& e : all)
            if (e.end <= position)
                out = out + e.text.size() - (e.end - e.begin);
        return out;
    }
};

std::string indentAt(std::string_view text, std::size_t position) {
    std::size_t begin = position;
    while (begin > 0 && text[begin - 1] != '\n')
        --begin;
    std::size_t end = begin;
    while (end < position && (text[end] == ' ' || text[end] == '\t'))
        ++end;
    return std::string(text.substr(begin, end - begin));
}

// The passage, voice, bar and tick of an event in a readable bar of two voices.
struct Moment {
    Passage passage;
    std::size_t voice = 0;
    int bar = 0;
    int tick = 0;
};

std::optional<Moment> momentOf(const Score& score, std::size_t begin, std::size_t end) {
    const auto index = score.eventSpanning(begin, end);
    if (!index)
        return std::nullopt;
    Moment moment{score.passageAt(*index)};
    if (!moment.passage.voiced || !moment.passage.readable)
        return std::nullopt;
    for (std::size_t voice = 0; voice < 2; ++voice)
        for (const auto& placed : moment.passage.voices[voice])
            if (placed.event == *index) {
                moment.voice = voice;
                moment.bar = placed.bar;
                moment.tick = placed.tick;
                return moment;
            }
    return std::nullopt;
}

// The voice that has this drum somewhere: in `passage` first, else in another one of the score.
std::optional<std::size_t> voiceWith(const Score& score, const Passage& passage,
                                     std::string_view name) {
    const auto plays = [name](const Event& e) {
        return std::ranges::any_of(e.notes,
                                   [name](const Note& n) { return canonical(n.name) == name; });
    };
    for (std::size_t voice = 0; voice < 2; ++voice)
        for (const auto& placed : passage.voices[voice])
            if (plays(score.events[placed.event]))
                return voice;
    for (const Voiced& v : score.voiced)
        for (std::size_t voice = 0; voice < 2; ++voice)
            for (const Event& e : score.events)
                if (e.begin >= v.open[voice] && e.end <= v.close[voice] && plays(e))
                    return voice;
    return std::nullopt;
}

// setMoment for a note or chord outside a readable bar of two voices: only its own text changes.
std::optional<VoiceEdit> setEvent(const Score& score, std::size_t begin, std::size_t end,
                                  const std::vector<std::string_view>& names) {
    const auto index = score.eventSpanning(begin, end);
    if (!index)
        return std::nullopt;
    const Event& event = score.events[*index];
    if (!event.plain || event.notes.empty() ||
        std::ranges::any_of(event.notes, [](const Note& n) { return !findPiece(n.name); }))
        return std::nullopt;
    std::vector<Note> notes = event.notes;
    std::string post;
    for (const Note& note : notes)
        post += note.post;
    std::erase_if(notes, [&](const Note& note) {
        return std::ranges::find(names, canonical(note.name)) == names.end();
    });
    for (const std::string_view name : names)
        if (std::ranges::none_of(notes,
                                 [name](const Note& n) { return canonical(n.name) == name; }))
            notes.push_back({std::string(name)});
    const NotesText written = textOf(notes);
    // Beside a grace note the length is always written: the grace note has its own.
    const bool length = event.own.written || event.begin != event.core;
    const std::string out =
        written.flams + written.drums + (length ? event.own.text : std::string()) + post;
    VoiceEdit result{std::string(score.text), {}};
    result.text.replace(event.begin, event.end - event.begin, out);
    result.selection = {event.begin + written.flams.size(), event.begin + out.size()};
    return result;
}

// The notes of `selection` that a ghost note or a flam is meant for: the snares and toms, or
// without any, every single note.
struct Chosen {
    struct Item {
        const Event* event;
        const Note* note;
    };
    std::vector<Item> items;
    std::optional<Range> span; // all selected events, the first without its grace note
};

Chosen choose(const Score& score, scoreregion::Range selection) {
    const auto blocks = drumBlocks(score.text);
    Chosen chosen;
    std::vector<Chosen::Item> singles;
    for (const Event& event : score.events) {
        if (event.begin >= selection.end || event.end <= selection.begin ||
            std::ranges::none_of(blocks, [&](const auto& block) {
                return block.first <= event.begin && event.end <= block.second;
            }))
            continue;
        chosen.span = Range{chosen.span ? chosen.span->begin : event.core, event.end};
        if (!event.plain || event.notes.empty())
            continue;
        if (const auto head = std::ranges::find_if(event.notes, isHead); head != event.notes.end())
            chosen.items.push_back({&event, &*head});
        else if (event.notes.size() == 1)
            singles.push_back({&event, &event.notes.front()});
    }
    if (chosen.items.empty())
        chosen.items = std::move(singles);
    return chosen;
}

} // namespace

bool upperVoice(std::string_view name, VoiceRule rule) {
    const auto has = [name](std::string_view part) {
        return name.find(part) != std::string_view::npos;
    };
    if (name == "bd" || name == "bda" || has("bassdrum") || name == "hhp" || name == "pedalhihat")
        return false;
    if (rule == VoiceRule::HandsFeet)
        return true;
    return !(name.starts_with("sn") || name.starts_with("ss") || has("snare") || has("stick") ||
             has("tom"));
}

VoiceEdit splitVoices(std::string_view text, scoreregion::Range selection, VoiceRule rule) {
    const Score score(text);
    const auto blocks = drumBlocks(text);
    Edits edits{score, {}};
    VoiceEdit result{std::string(text), selection};
    std::set<std::size_t> seen;
    std::optional<Range> changed; // in the old text
    for (std::size_t i = 0; i < score.events.size(); ++i) {
        const Event& event = score.events[i];
        if (event.begin >= selection.end || event.end <= selection.begin ||
            std::ranges::none_of(blocks, [&](const auto& block) {
                return block.first <= event.begin && event.end <= block.second;
            }))
            continue;
        const Passage passage = score.passageAt(i);
        if (!seen.insert(passage.begin).second)
            continue;
        if (!passage.readable) {
            ++result.skipped;
            continue;
        }
        std::string out;
        std::string lastDuration;
        int split = 0;
        for (int bar = 0; bar < passage.bars; ++bar) {
            Line all, up, down;
            for (std::size_t voice = 0; voice < 2; ++voice) {
                const Line line = score.lineOf(passage, voice, bar);
                // Rests of a bar in one voice are silence of both; those of two voices belong to
                // the old sorting.
                if (!passage.voiced)
                    all.rests = up.rests = down.rests = line.rests.empty() ? all.rests : line.rests;
                for (const auto& [tick, notes] : line.hits)
                    for (const Note& note : notes) {
                        all.hits[tick].push_back(note);
                        (upperVoice(note.name, rule) ? up : down).hits[tick].push_back(note);
                    }
            }
            if (bar > 0)
                out += " |\n" + indentAt(text, passage.begin);
            if (up.hits.empty() || down.hits.empty()) {
                const Written one = writeLine(all, passage.barLength);
                out += one.text;
                lastDuration = one.lastDuration;
                continue;
            }
            const Written upper = writeLine(up, passage.barLength);
            const Written lower = writeLine(down, passage.barLength);
            out += "<< { " + upper.text + " } \\\\ { " + lower.text + " } >>";
            lastDuration = lower.lastDuration;
            ++split;
        }
        result.bars += split;
        if (split == 0 && !passage.voiced)
            continue; // one voice, as it was
        // Every bar begins with a duration written: the bars before do not matter.
        edits.replace(passage.begin, passage.end, std::move(out), lastDuration);
        changed = Range{changed ? changed->begin : passage.begin, passage.end};
    }
    if (!changed)
        return result;
    edits.finish();
    result.text = edits.apply();
    result.selection = {edits.moved(changed->begin), edits.moved(changed->end)};
    return result;
}

bool touchesTwoVoices(std::string_view text, scoreregion::Range selection) {
    const auto blocks = drumBlocks(text);
    return std::ranges::any_of(voicedPassages(text), [&](const Voiced& v) {
        return v.begin < selection.end && selection.begin < v.end &&
               std::ranges::any_of(blocks, [&](const auto& block) {
                   return block.first <= v.begin && v.end <= block.second;
               });
    });
}

VoiceEdit joinVoices(std::string_view text, scoreregion::Range selection) {
    const Score score(text);
    const auto blocks = drumBlocks(text);
    Edits edits{score, {}};
    VoiceEdit result{std::string(text), selection};
    std::optional<Range> changed; // in the old text
    for (const Voiced& v : score.voiced) {
        if (v.begin >= selection.end || v.end <= selection.begin ||
            std::ranges::none_of(blocks, [&](const auto& block) {
                return block.first <= v.begin && v.end <= block.second;
            }))
            continue;
        const auto first = std::ranges::find_if(
            score.events, [&](const Event& e) { return e.begin >= v.begin && e.end <= v.end; });
        const Passage passage =
            first == score.events.end()
                ? Passage{}
                : score.passageAt(static_cast<std::size_t>(first - score.events.begin()));
        if (!passage.readable) {
            ++result.skipped;
            continue;
        }
        std::string out;
        std::string lastDuration;
        for (int bar = 0; bar < passage.bars; ++bar) {
            const std::array<Line, 2> lines{score.lineOf(passage, 0, bar),
                                            score.lineOf(passage, 1, bar)};
            Line all;
            for (const Line& line : lines)
                for (const auto& [tick, notes] : line.hits)
                    all.hits[tick].insert(all.hits[tick].end(), notes.begin(), notes.end());
            // Silence is where both voices rest.
            const auto resting = [](const Line& line, int tick) {
                const auto hit = line.hits.upper_bound(tick);
                const auto rest = line.rests.upper_bound(tick);
                return rest != line.rests.begin() &&
                       (hit == line.hits.begin() || std::prev(hit)->first < *std::prev(rest));
            };
            for (const Line& line : lines)
                for (const int tick : line.rests)
                    if (resting(lines[0], tick) && resting(lines[1], tick))
                        all.rests.insert(tick);
            if (bar > 0)
                out += " |\n" + indentAt(text, passage.begin);
            const Written one = writeLine(all, passage.barLength);
            out += one.text;
            lastDuration = one.lastDuration;
        }
        result.bars += passage.bars;
        edits.replace(passage.begin, passage.end, std::move(out), lastDuration);
        changed = Range{changed ? changed->begin : passage.begin, passage.end};
    }
    if (!changed)
        return result;
    edits.finish();
    result.text = edits.apply();
    result.selection = {edits.moved(changed->begin), edits.moved(changed->end)};
    return result;
}

std::optional<std::vector<std::string_view>> namesOfMoment(std::string_view text, std::size_t begin,
                                                           std::size_t end) {
    const Score score(text);
    const auto moment = momentOf(score, begin, end);
    if (!moment)
        return std::nullopt;
    std::set<std::string_view> found;
    for (std::size_t voice = 0; voice < 2; ++voice) {
        const Line line = score.lineOf(moment->passage, voice, moment->bar);
        if (const auto hit = line.hits.find(moment->tick); hit != line.hits.end())
            for (const Note& note : hit->second) {
                const Piece* piece = findPiece(note.name);
                if (!piece)
                    return std::nullopt;
                found.insert(piece->name);
            }
    }
    std::vector<std::string_view> names;
    for (const Piece& piece : kit())
        if (found.contains(piece.name))
            names.push_back(piece.name);
    return names;
}

std::optional<VoiceEdit> setMoment(std::string_view text, std::size_t begin, std::size_t end,
                                   const std::vector<std::string_view>& names, VoiceRule rule) {
    if (names.empty())
        return std::nullopt;
    const Score score(text);
    const auto moment = momentOf(score, begin, end);
    if (!moment)
        return setEvent(score, begin, end, names);
    if (!namesOfMoment(text, begin, end))
        return std::nullopt;
    const Passage& passage = moment->passage;
    std::array<Line, 2> lines;
    std::array<bool, 2> changed{};
    std::set<std::string_view> present;
    for (std::size_t voice = 0; voice < 2; ++voice) {
        lines[voice] = score.lineOf(passage, voice, moment->bar);
        const auto hit = lines[voice].hits.find(moment->tick);
        if (hit == lines[voice].hits.end())
            continue;
        changed[voice] = std::erase_if(hit->second, [&](const Note& note) {
                             return std::ranges::find(names, canonical(note.name)) == names.end();
                         }) > 0;
        for (const Note& note : hit->second)
            present.insert(canonical(note.name));
        if (hit->second.empty())
            lines[voice].hits.erase(hit);
    }
    for (const std::string_view name : names) {
        if (present.contains(name))
            continue;
        const std::size_t voice =
            voiceWith(score, passage, name).value_or(upperVoice(name, rule) ? 0U : 1U);
        lines[voice].hits[moment->tick].push_back({std::string(name)});
        lines[voice].rests.erase(moment->tick);
        changed[voice] = true;
    }

    // The note that is selected afterwards: in the same voice when there still is one.
    const std::size_t selected =
        lines[moment->voice].hits.contains(moment->tick) ? moment->voice : 1 - moment->voice;
    Edits edits{score, {}};
    std::array<std::size_t, 2> firstOf{};
    std::optional<Range> written; // of the selected note, in its voice's new text
    std::optional<Range> kept;    // ... or in the old text, when its voice stays
    for (std::size_t voice = 0; voice < 2; ++voice) {
        std::optional<std::size_t> first, last;
        for (const auto& placed : passage.voices[voice]) {
            if (placed.bar != moment->bar)
                continue;
            if (!first)
                first = placed.event;
            last = placed.event;
            if (voice == selected && placed.tick == moment->tick)
                kept = Range{score.events[placed.event].core, score.events[placed.event].end};
        }
        firstOf[voice] = score.events[*first].begin;
        if (!changed[voice])
            continue;
        const Written line = writeLine(lines[voice], passage.barLength);
        if (voice == selected)
            written = line.at.at(moment->tick);
        edits.replace(firstOf[voice], score.events[*last].end, line.text, line.lastDuration);
    }
    edits.finish();
    VoiceEdit result{edits.apply(), {}};
    if (written) {
        const std::size_t from = edits.moved(firstOf[selected]);
        result.selection = {from + written->begin, from + written->end};
    } else {
        result.selection = {edits.moved(kept->begin), edits.moved(kept->end)};
    }
    return result;
}

std::optional<VoiceEdit> toggleGhosts(std::string_view text, scoreregion::Range selection) {
    const Score score(text);
    const Chosen chosen = choose(score, selection);
    if (chosen.items.empty())
        return std::nullopt;
    const bool remove =
        std::ranges::all_of(chosen.items, [](const auto& item) { return item.note->ghost; });
    Edits edits{score, {}};
    for (const auto& [event, note] : chosen.items) {
        if (remove)
            edits.all.push_back({note->ghostAt, note->ghostEnd, {}});
        else if (!note->ghost)
            edits.all.push_back({note->at, note->at, std::string(ghostCommand) + " "});
    }
    edits.finish();
    // The mark belongs to its note: the selection begins before it.
    std::size_t begin = chosen.span->begin;
    for (const Edit& e : edits.all)
        if (e.begin < chosen.span->begin)
            begin = begin + e.text.size() - (e.end - e.begin);
    return VoiceEdit{edits.apply(), {begin, edits.moved(chosen.span->end)}};
}

std::optional<VoiceEdit> toggleFlams(std::string_view text, scoreregion::Range selection) {
    const Score score(text);
    const Chosen chosen = choose(score, selection);
    if (chosen.items.empty())
        return std::nullopt;
    const auto has = [](const auto& item) { return item.event->begin != item.event->core; };
    const bool remove = std::ranges::all_of(chosen.items, has);
    Edits edits{score, {}};
    for (const auto& item : chosen.items) {
        const Event& event = *item.event;
        if (remove)
            edits.all.push_back({event.begin, event.core, {}});
        else if (!has(item))
            edits.all.push_back(
                {event.core, event.core, "\\slashedGrace " + item.note->name + "8 "});
        else
            continue;
        // The grace note's length must not become the note's, nor stay it.
        if (!event.own.written)
            edits.all.push_back({event.own.at, event.own.at, event.own.text});
    }
    std::ranges::stable_sort(edits.all, {}, &Edit::begin);
    return VoiceEdit{edits.apply(),
                     {edits.moved(chosen.span->begin), edits.moved(chosen.span->end)}};
}

} // namespace zub::drums
