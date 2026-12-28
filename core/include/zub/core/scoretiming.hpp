#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <zub/core/scoreregion.hpp>

// The score cursor as the play position: when each note of a score sounds in the playback audio,
// and where it is written. LilyPond's playback score lists every note event it plays with its
// moment, length and origin in the score copy (zub::score::playbackNotesName), for the staves'
// notes and also the chord names, the silent melody and the lyrics; the unfolded repeats give each
// written note one entry per pass. The moments become seconds with the tempo map of the
// MIDI file (zub::midi::tempoMap: FluidSynth's audio starts with the MIDI file, and only its tail
// is trimmed), the origins become the music events of the editor's text.
namespace zub::scoretiming {

// What a line of the list was logged in: a staff's voice (`n`: Voice, TabVoice), the chord names
// (`c`), a melody that makes no sound (`m`: Devnull, which times the lyrics) or a lyric (`l`).
// The first lists (before the sounding highlight) had no kind and no length: notes of length 0.
// Rests (`r`) are only listed for partMismatch and Timeline::rests.
enum class Kind { Note, ChordName, Melody, Lyric, Rest };

// One line of the note list.
struct Note {
    double whole = 0;  // moment in whole notes from the start (a grace note's offset included)
    double length = 0; // the event's duration in whole notes (0: not listed)
    std::optional<double> bar; // where its bar begins, whole notes (none in a \partial bar)
    int number = 0;            // the printed note it plays (see PrintedNote); 0: not listed
    bool sign = false;         // in a `percent` or tremolo repeat (later passes print as signs)
    int part = 0;              // the staff or chord names it is in, from 1; 0: not listed
    char partType = 0;         // 'C' chord names, 'S' staff, 'T' tab, 'D' drums
    Kind kind = Kind::Note;
    int line = 0;     // 1-based, as in LilyPond's point-and-click links
    int column = 0;   // 0-based, code points
    std::string file; // the file the note is written in, as LilyPond opened it
};

// The lines of the note list in file order, without the rests unless asked for; lines that do not
// parse are skipped.
std::vector<Note> parseNotes(std::string_view text, bool rests = false);

// A note as it is printed, from the same list: a note's text is printed several times when its
// variable is used again or a `\repeat unfold` holds it, and one printed note may be played
// several times (`\repeat volta`, `percent`).
struct PrintedNote {
    int number = 0;
    double whole = 0; // its moment in the printed music, in whole notes
};
std::vector<PrintedNote> parsePrinted(std::string_view text);

// A music event of the editor's text that sounds at `seconds`.
struct Cue {
    double seconds = 0;
    scoreregion::Range event;
    int copy = 0; // which of its printed copies, in reading order (see Timeline::copies)
};

// Something that sounds (or is sung) from `start` to `end` seconds: a music event of a staff, a
// chord name or a lyric syllable of the editor's text, with its bytes.
struct Sound {
    double start = 0;
    double end = 0;
    Kind kind = Kind::Note; // Melody: a note of the hidden melody (no cue, no link in the preview)
    scoreregion::Range range;
    int copy = 0; // as in Cue
};

// A text that is printed more than once.
struct Copies {
    scoreregion::Range range; // of a Cue or a Sound
    int count = 2;
};

struct Timeline {
    std::vector<Cue> cues;      // by time, then by position; one per event and pass
    std::vector<Sound> rests;   // the rests and skips of the staves (Kind::Rest), by start: their
                                // silence is played, so playback starts at them like at a note
    std::vector<double> bars;   // the seconds each bar of the played (unfolded) music begins,
                                // from 0; empty for a list without bars
    std::vector<Sound> sounds;  // by start, then by position; every part, one per item and pass
    std::vector<Copies> copies; // by position; empty for a list without printed notes and for a
                                // text with several \score blocks (only the first one is listed)
    std::size_t firstBegin = 0; // where the first music event of the first \score begins
    std::size_t unmapped = 0;   // notes of the list (of the score's file) in no music event (staff
                                // notes only: chord names and lyrics without a place are skipped)
    bool empty() const { return cues.empty(); }
};

struct Source {
    std::string_view notes;         // the note list file
    std::string_view midi;          // the playback MIDI file (its tempo map)
    std::string_view copy;          // the score copy LilyPond read, as written
    std::string_view original;      // the editor's text (LF) the copy's start was made from
    std::filesystem::path copyFile; // zub::score::Command::scoreCopy: notes of other files
                                    // are skipped
    int generatedFromLine = 0;      // zub::score::Command::generatedFromLine
};

// The timeline of the score: each note of the list that sits in a music event of `original` (a
// note written in the playback score's own copy of the first \score block is mapped back to the
// event it was copied from) gets a cue; a variable's notes (`mel = { c'4 d' }`) get one for each
// time the variable is used, but a definition of one note or chord (`emChord = <e\6 g\3>4`) is no
// music event (zub::scoreregion::musicEvents) and has none. Error when the files do not belong
// together (the MIDI file is unreadable, the copy does not start with the original, or the playback
// score's events cannot be paired with the original's).
std::expected<Timeline, std::string> buildTimeline(const Source& source);

// Two parts (staves, the chord names) that do not fit together, which LilyPond does not notice.
struct PartMismatch {
    enum class What {
        Played,  // the sections `nameA` and `nameB`, at the same place of both parts, are not
                 // equally long when they are played: everything after them is apart
        Printed, // ... when they are printed: on paper the parts are apart from there on
        Repeats, // from `bar` (played, from 1) on the parts repeat different bars (`volta`)
    };
    What what = What::Repeats;
    char typeA = 0, typeB = 0;  // of the parts, as in Note
    int staffA = 0, staffB = 0; // which staff of the score it is, from 1; 0 for chord names
    std::string nameA, nameB;   // variables of the text
    double barsA = 0, barsB = 0;
    int bar = 0;
    scoreregion::Range where; // the section's definition, or the note, of part B in the text;
                              // empty for a note written in the \score itself (see `bar`)
};
// The first one, nullopt when the parts fit or the list does not say. Sections (Played, Printed)
// are only compared when both parts consist of as many named ones (`verseDrums = ...`); a part that
// ends earlier than another is no mismatch.
std::optional<PartMismatch> partMismatch(const Source& source);

// Where playback starts for a caret (or the start of a selection) at byte offset `caret` of the
// text: the first pass of the first note or rest (its silence is played) that ends at or after it
// (so a caret right behind a note, where the playback leaves it, starts at that note; a caret in
// the gap before a note, at that note); 0 when the caret is before the music of the first \score
// (`firstBegin`), nothing when no event at or after it sounds. `copy`: the printed copy of the
// event the caret stands at.
std::optional<double> startSeconds(const Timeline& timeline, std::size_t caret, int copy = 0);

// Everything that sounds at `seconds`, in all parts: the items with start <= seconds < end (every
// event of every staff, the chord name, the lyric syllable). A note logged with no length (an old
// list) and an event of length 0 sound for `minimumSounding` seconds.
inline constexpr double minimumSounding = 0.12;
std::vector<Sound> soundingAt(const Timeline& timeline, double seconds);

// When the music ends: the latest end of anything that sounds (the last cue's start when the list
// had no lengths); nothing for an empty timeline. The audio goes on after it (the soundfont's
// release), which the player need not wait for.
std::optional<double> musicEnd(const Timeline& timeline);

// Bars, for Previous Bar / Next Bar and "Bar 2 of 16": the index of the bar playing at `seconds`
// (0 before the first; bars must not be empty).
std::size_t barAt(const Timeline& timeline, double seconds);
// Where Previous Bar goes from `seconds`: the start of its bar when more than `again` seconds
// into it (hear the bar again), else the start of the bar before (the first bar: its start).
inline constexpr double barAgain = 0.5;
std::optional<double> previousBar(const Timeline& timeline, double seconds);
// Where Next Bar goes: the start of the next bar; nothing in the last bar.
std::optional<double> nextBar(const Timeline& timeline, double seconds);

// The cue playing at `seconds`: the latest one that has begun (the latest of equal times in text
// order); nullptr before the first.
const Cue* cueAt(const Timeline& timeline, double seconds);

} // namespace zub::scoretiming
