#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <zub/core/scoreregion.hpp>

// The two voices of a drum staff (`<< { hh8 hh hh hh } \\ { bd4 sn } >>`: stems up and down), as
// edits of the score's text. A bar is read as moments with the drums that are hit then: a drum
// does not ring, so a note's written length only says when the next one comes. Only plain bars can
// be read: drums, chords of drums and rests that fill the bar (the last `\time` before it, else
// 4/4), without ties, slurs, tuplets or commands between them. A ghost note (`\parenthesize sn`)
// and a flam (one grace note right before its note, `\slashedGrace sn8 sn4`) stay with their drum.
// Positions are UTF-8 byte offsets, the text is the whole score.
namespace zub::drums {

// Which drums have their stems up. There is no universal rule; the kick and the hi-hat's pedal are
// always down.
enum class VoiceRule {
    HandsFeet,    // everything the hands play is up
    CymbalsDrums, // the cymbals are up, the snare and the toms down with the kick
};
bool upperVoice(std::string_view name, VoiceRule rule);

struct VoiceEdit {
    std::string text;             // the whole score
    scoreregion::Range selection; // what was changed, or the note at the moment (setMoment)
    int bars = 0;                 // splitVoices, joinVoices: the bars that were changed ...
    int skipped = 0;              // ... and passages that could not be read
};

// Writes the bars that `selection` touches in two voices, one bar per line; bars that have two
// voices already are sorted by `rule` again. A note lasts until the next one of its voice or a
// rest written there. A bar whose drums all belong to one voice stays (or becomes) one voice.
// The text is unchanged when no bar could be split.
VoiceEdit splitVoices(std::string_view text, scoreregion::Range selection, VoiceRule rule);

// The way back: the bars in two voices that `selection` touches become one voice, every moment one
// note or chord. Only the lengths may differ from what was split (a note lasts until the next one,
// or until both voices rest).
VoiceEdit joinVoices(std::string_view text, scoreregion::Range selection);
// Does `selection` touch drum music in two voices (also some that cannot be read)?
bool touchesTwoVoices(std::string_view text, scoreregion::Range selection);

// The drums hit at the moment of the event that spans exactly [begin, end), when it is in a bar of
// two voices: of both, in the kit's order (none for a rest in both). Nullopt when the event is not
// in such a bar, the bar cannot be read, or a drum of the moment is not on the kit.
std::optional<std::vector<std::string_view>> namesOfMoment(std::string_view text, std::size_t begin,
                                                           std::size_t end);

// Makes `names` (the kit's; at least one) the drums of that moment. A new one goes into the voice
// that has this drum elsewhere in the score, else the one `rule` gives it; a longer note sounding
// there is shortened (`bd2 bd` and a snare on the second beat: `bd4 sn bd2`). Only the voices that
// change are written anew, in this bar only. Nullopt as for namesOfMoment. An event outside such a
// bar gets the drums itself, with its length and articulations; nullopt there for a rest or a note
// that cannot be read.
std::optional<VoiceEdit> setMoment(std::string_view text, std::size_t begin, std::size_t end,
                                   const std::vector<std::string_view>& names, VoiceRule rule);

// Ghost notes (quiet, in brackets) and flams (a small note right before the main one), on or off:
// off when all the notes it is for have it. In a selection with snares or toms it is for those (in
// a chord the first one), else for every single note; a flam's grace note is part of its note.
// Every note keeps its length. `selection` of the result: the same notes, without the first one's
// grace note. Nullopt when the selection has no such note.
std::optional<VoiceEdit> toggleGhosts(std::string_view text, scoreregion::Range selection);
std::optional<VoiceEdit> toggleFlams(std::string_view text, scoreregion::Range selection);

} // namespace zub::drums
