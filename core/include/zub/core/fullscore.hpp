#pragma once

#include <cstddef>
#include <expected>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>
#include <zub/core/scorestaff.hpp>

// The full score of a song (<Song>FullScore.ly): all instruments of the whole song. It is written
// by a template: every instrument has a variable for every section of the song (`chordsIntro`,
// `drumsVerseOne`, `wordsChorus`), and the \score only lists them, in the song's order:
//
//   \new ChordNames { \chordsIntro \break \chordsVerseOne \break ... }
//   \new DrumStaff { \drumsIntro \drumsVerseOne ... }
//   \new Lyrics { \wordsIntro \wordsVerseOne ... }
//
// The line breaks are in the chords, the line every instrument's page has. Positions are UTF-8
// byte offsets, texts have LF line ends.
namespace zub::fullscore {

struct Section {
    std::string name;      // "Intro", "VerseOne", "Chorus", "ChorusTwo", "Bridge", ...
    std::string label;     // as the chord sheet prints it: "1.", "R:", "*", or ""
    std::string firstLine; // its first line of lyrics without chords and markup, or ""
};

// The sections of a song (.tex) in the order they are played: a repeated chorus comes again with
// the same name. An instrumental at the start is the Intro, one at the end the Outro.
std::vector<Section> sections(std::string_view songText);

struct Arranged {
    std::string text;
    std::size_t cursor = 0;         // where `cursor` of the old text is now
    std::vector<std::string> added; // the variables that were added
    // Variables of staves whose notes were written in the \score itself: they are this one now.
    std::vector<std::string> named;
    std::vector<std::string> filled; // variables too short for their section: rests were added
};

// Brings the full score into the template's shape:
//  - The main section (the \score) lists the sections of every instrument. Its order stays when it
//    has one; sections that are missing go where the song has them. An empty one gets the song's
//    order. A section only the score defines goes behind the one defined before it.
//  - An instrument without a variable for a section gets one of rests, as long as the section's
//    chords; variables of nothing but such rests follow the chords' length.
//  - An instrument may have versions of a section: `drumsChorusLast` (the section's name and more)
//    is played in the place of one `drumsChorus`; the others keep their own chorus. The \score says
//    in which place; one not listed yet goes to the last (`drumsChorusTwo`: to the second). Chords
//    of another length make it a section of its own, for everybody. Empty variables that nothing
//    plays go.
//  - The first note of a variable gets its length written when it has none: LilyPond takes the last
//    one of whatever stands before it in the file, which moves here.
//  - Notes shorter than their section are filled up with full-bar rests (`R1*4 |` at the end),
//    which give way when more is written. An unfinished bar is left alone.
//  - Notes written in the \score itself become the variable of the first section.
//  - The words of a section are its label and its first line from the song, unless other words
//    were written there. Without a line for words one is added.
//  - The variables are ordered by instrument and section; helpers (variables used in others) stay
//    in front.
// Errors (English) when the \score cannot be read; no note, comment or helper is ever dropped.
std::expected<Arranged, std::string>
arrange(std::string_view text, const std::vector<Section>& song, std::size_t cursor = 0);

// A new full score with the chords, one instrument and the words; `cursor` in its first chords.
score::StaffEdit newText(const std::vector<Section>& song, score::StaffKind instrument);

// The instruments with notes in the full score (staves of nothing but rests do not count), those
// instrumentPart has a part for. Errors when the \score cannot be read.
std::expected<std::set<score::StaffKind>, std::string> instruments(std::string_view text);

// The full score with the staves of one instrument only, for that instrument's songbook: the
// chords above, the words below, about four bars to a line (in each section). A variable stays
// even when nothing uses it any more. `capo`: semitones the chord names go up, for an instrument
// without one (they are written in the capo's shapes); `german` and `flats` are for the names of
// that transposition (fretboard::pitchName). nullopt when the instrument has no staff or no notes
// yet; errors when the \score cannot be read.
std::expected<std::optional<std::string>, std::string>
instrumentPart(std::string_view text, score::StaffKind instrument, int capo = 0,
               bool german = false, bool flats = false);

} // namespace zub::fullscore
