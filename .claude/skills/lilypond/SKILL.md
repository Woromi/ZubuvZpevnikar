---
name: lilypond
description: LilyPond scores in the ZubuvZpevnik songbook and the app's code for them. Use before writing, fixing or reviewing a .ly file (guitar or banjo tab, drums, staff, tin whistle, lyrics under a melody), when a score fails to engrave or shows wrong frets, and before changing C++ code for scores (zub::score, zub::scoreregion, zub::scoretiming, zub::fretboard, zub::drums, zub::midi, zub::safety::lilypondRisks, ScoreTabs, ScorePreviewPane, FretboardWidget, DrumKitWidget, PlaybackRunner, ScorePlayer).
---
# LilyPond scores

- **Changing app code for scores?** Read the matching section of [app-internals.md](app-internals.md) (preview build, fretboard, regions and caret, playback), then "Tests" below.
- **Writing or fixing a `.ly`?** This file. Scores live in `../ZubuvZpevnik/songs/<collection>/<Artist>/`; don't change them unless the task is about that.

## Where to look things up

- Installed: LilyPond 2.24. Use the 2.24 docs only (2.25 syntax differs): <https://lilypond.org/doc/v2.24/Documentation/notation/index>, tabs at `.../notation/common-notation-for-fretted-strings`, contexts and properties at `https://lilypond.org/doc/v2.24/Documentation/internals/index`. The manual is not installed locally.
- LilyPond's own definitions: `/usr/share/lilypond/*/ly/*.ly` (tunings: `string-tunings-init.ly`).
- The songbook's includes: `external/zubuvzpevnik-package/lilypond/zubuvzpevnik.ily` (tab stems, chord names, guitar tuning) and `tinwhistle.ily` (`\twTabs`). Why they are written that way: `../zubuvzpevnik-package/docs/internals.md`, "LilyPond include path" to "Tab stems".
- Real examples beat invented ones: `rg -l '\\preBend' ../ZubuvZpevnik/songs -g '*.ly'`.

## Shape of a score

The app's New Score template for guitar (`zub::score::newScore`; for drums see "Drums"):

```lilypond
\include "zubuvzpevnik.ily"

\score {
  <<
  \new ChordNames {
    \chordmode {
      e1:m |
    }
  }
  \new TabStaff {
    {
      \tabFullNotation
      <e,\6 e\4>1 |
    }
  }
  >>
}
```

- `\tabFullNotation` goes first in a tab's music: it draws the rhythm, and the songbook's stem style rides on it.
- White space as Tidy writes it (`zub::score::format`, Ctrl+Shift+T on a score tab): two spaces per level, the music after a lone `<<` at its level, ` |` after a bar, each bar of drums on its own line.
- Pitches are absolute, no `\relative`. Every tab note gets its string (`c'8\2`), also inside chords (`<c\5 e'\1>`): without one LilyPond picks the string itself, and the fretboard cannot load the note.
- Open strings, 6 to 1: `e, a, d g b e'` (English names).
- Tabs are written in the capo's fret shapes, not at sounding pitch; playback adds the song's `cap`.
- Banjo: `\new TabStaff \with { stringTunings = #banjo-open-g-tuning }`.
- Bass: `\new TabStaff \with { stringTunings = #bass-tuning }`; open strings, 4 to 1: `e,, a,, d, g,`. It has no capo: written (and played) at its real pitch, also in a song with `cap`.
- Playback instrument of a staff: `\set Staff.midiInstrument = "harmonica"` as the first thing in its music (General MIDI names).

### Note names follow the song's language

The `.ly` never contains `\language`: the package and the app set it from the song's `lang` (first one of a list).

|Song `lang`|Names|B, B flat, F sharp|
|---|---|---|
|czech, slovak|`deutsch`|`h`, `b`, `fis`|
|anything else|`english`|`b`, `bf`, `fs`|

`b` is valid in both and means a different note, so a score moved between languages may engrave without an error and be wrong. Respell it.

### Common pieces

|What|How|
|---|---|
|Repeat with endings|`\repeat volta 2 { ... \alternative { { ... } { ... } } }`; repeat the same structure in `ChordNames`|
|Repeats of several parts|`volta` must be around the same bars in every part (LilyPond does not warn, on paper the parts slip; the app says so under the score). In a full score prefer `\repeat unfold` or named sections (`verseDrums = \drummode { ... }`, letters only): they print every bar and may differ per part, also with `\alternative`. `\repeat percent` for the same drum bar|
|Pickup|`\partial 4`, in every staff and in `ChordNames`|
|Strums|`<...>8^\strokeDown <...>^\strokeUp` (from `zubuvzpevnik.ily`)|
|Dead note|`\deadNote e4\4`, in a chord before each dead note|
|Hammer-on, pull-off|slur: `c'16\2( d'\2)`|
|Slide|`g8\3 \glissando a\3`; into a note: `\grace g8\3 \glissando a4\3`|
|Bend|`a4\3\^ \grace b8\3 a4\3` (the grace note is the pitch bent to)|
|Pre-bend|`a4\3 \preBend \^ \grace b8\3 a4\3`|
|Lyrics without a printed melody|`\new Devnull = "vocal" { \voiceMelody }` and `\new Lyrics \lyricsto "vocal" { \text }`|
|Tin whistle|`\include "tinwhistle.ily"`, a `Staff` with the melody and a `Dynamics` with `\twTabs \transpose a d' { \melody }` (`songs/tinwhistle/Eluveitie/Hope.ly`)|

### The full score

`<Song>FullScore.ly` has all instruments of the whole song and follows a template, which New Score writes and Tidy keeps (`zub::fullscore`):

```lilypond
chordsVerseOne = \chordmode { \repeat unfold 4 { e1:m | a:m | } }

drumsVerseOne = \drummode {
  R1*8 |
}

wordsVerseOne = \lyricmode {
  \set stanza = "1."
  "Water dripping down my shoulder..."1*8
}

\score {
  <<
  \new ChordNames {
    \chordsVerseOne \break
    \chordsChorus
  }
  \new DrumStaff {
    \drumsVerseOne
    \drumsChorus
  }
  \new Lyrics \with { \override LyricText.self-alignment-X = #LEFT } {
    \wordsVerseOne
    \wordsChorus
  }
  >>
}
```

- Names: the instrument (`chords`, `drums`, `bass`, `guitar`, `banjo`, `melody`, `words`), then the section as the song has it: `Intro`, `VerseOne`, `PreChorus`, `Chorus`, `ChorusTwo` (`\beginchorus[2]`), `Bridge`, `Instrumental`, `Outro`; others (`Solo`) are fine too. Letters only.
- The `\score` only lists the variables; `\break`s are in the chords. A repeated chorus is listed again, not written again.
- One instrument plays a section differently (the song's ending): write a version of it, the section's name and more (`drumsChorusLast`), and list it in that place. The other instruments keep `chordsChorus`, `bassChorus`. Tidy lists a new version in the section's last place (`drumsChorusTwo`: in the second); move it by editing the list. Versions are as long as the section: when the chords' version has another length, it is a section of its own and every instrument gets it.
- Write the chords first: empty parts (`R1*8 |`) get the chords' length when tidied. Notes shorter than the chords are filled up with rests (`R1*4 |` at the end), which shrink as you write on.
- Another instrument: add its staff to the `\score` (or the Instrument box, Add a Staff Below) and tidy.
- One instrument's songbook: the Songbooks page, Preview, first box (Drum part, Bass part, ...). It breaks the lines itself, about four bars each.

### Drums

```lilypond
\new DrumStaff {
  \drummode {
    <bd hh>8 hh <sn hh> hh <bd hh> <bd hh> <sn hh> hho |
    \repeat percent 3 { <bd hh>8 hh <sn hh> hh <bd hh> hh <sn hh> hh | }
  }
}
```

- Names: `bd` kick, `sn` snare, `ss` side stick, `hh`/`hho`/`hhp` hi-hat closed/open/pedal, `tomh`/`tommh` rack toms, `tomfl` floor tom, `cymc` crash, `cymr` ride, `rb` ride bell; the rest in `drumpitch-init.ly`. The same in Czech and English songs.
- Drums hit together are one chord, written from the feet up: `<bd hh>`. A flam is `\slashedGrace sn8 sn4` (the main note always writes its length: the grace note has its own), a ghost note `\parenthesize sn8`, in a chord `<hh \parenthesize sn>8`. `\repeat percent` prints the "same bar" sign.
- Two voices, each with a rhythm and stems of its own, bar by bar: `<< { hh8 hh <sn hh> hh hh hh <sn hh> hh } \\ { bd2 bd } >> |` (up `\\` down). One bar per `<< >>`: in one long passage a bar forgotten in one voice shifts all that follow, without a warning. The kick is always below and the cymbals above; the snare goes with either (hands/feet is the default, or cymbals/drums): keep to one in a score. Write the beat in one voice and let the app split it (Split Voices).
- Slurs (legato), glissandos, strums and dead notes mean nothing on drums; the slur of a flam is the exception.

## Traps

- **"Requested string for pitch requires negative fret"**: the note is below its open string, usually a missing `'` (`e\1` for `e'\1`). LilyPond moves it to another string and still exits 0. The warning has no line number and names the pitch in Dutch (`bes` = B flat).
- **"No notes found to start from" / "Unbound BendSpanner"**: a bend on an open string. It is dropped, again with exit 0.
- **`q` forgets string numbers** in a tab: `<a\4 e'\2>4 q` prints 7/5, then 2/0. Repeat the chord, or put `\tabChordRepeats` before the music.
- **"barcheck failed at: 3/4"**: the bar before that `|` has the wrong length. Fix the duration; don't remove the `|`.
- **Durations carry over** to the following notes. After changing one, check the next note without a number.
- **`\twTabs`** has fingerings from `d'` to `cs'''` in the whistle's own key only (C natural is the one extra note). Other notes silently get no diagram; choose the `\transpose` so that the tune fits.
- "no \version statement" is normal here; the songbook's scores have none.

## Keep it buildable without a question

A score is code: the app asks the user before it engraves one with constructs that `zub::safety::lilypondRisks` does not know (the rules are in CLAUDE.md, "Scores are code too"). In a score:

- Fine: `##t`, `#3`, `#UP`, `#'(-5 . -5)`, `#banjo-open-g-tuning`, `#(ly:make-moment 1/8)`.
- Asks: any other `#(...)`, `$name`, `$(...)`, and every `\include` but the two shared files.

When a score seems to need Scheme, look for a plain LilyPond way first. If there is none, the definition belongs in the package's `.ily` (propose it, it is another repo). Never widen the allowlist for one score.

## Check a score

From this repo's root. It writes only to a temp dir. Always keep the `timeout`, and keep the `-I` path absolute: lilypond changes into the output folder before it reads the score.

```bash
LY=../ZubuvZpevnik/songs/chords/XindlX/Drevo.ly   # the score
NAMES=deutsch                                     # deutsch for czech/slovak songs, else english
W=$(mktemp -d)
printf '\\language "%s"\n\\include "%s"\n' "$NAMES" "$(realpath "$LY")" > "$W/score.ly"
LC_ALL=C timeout 60 lilypond --png -dcrop -dresolution=120 \
  -I "$PWD/external/zubuvzpevnik-package/lilypond" -o "$W/score" "$W/score.ly" > "$W/log" 2>&1 < /dev/null
echo "exit $?"; grep -E 'error|warning' "$W/log"; echo "$W/score.cropped.png"
```

Exit 0 is not enough: read the warnings (see Traps), then look at the PNG and compare the frets with the source of the tab. For the score inside its song's page use the `preview-song` skill.

## Tests

`build/debug/tests/zub_core_tests "<tags>"`; the `[integration]` ones read the real `../ZubuvZpevnik`.

|Changed|Run|
|---|---|
|`lilypondRisks`, or a new construct in a real score|`"[integration][lilypond]"`|
|`zub::score`, the MIDI score, staves, the note logger|`"[integration][score]"` (engraves every real score: slow)|
|`zub::scoretiming`|`"[integration][scoretiming]"`|
|`zub::scoreregion`, `core/src/scorescan.hpp`|`"[integration][scoreregion]"` and `"[integration][fretboard]"`|
|`zub::fretboard`|`"[integration][fretboard]"`|
|`zub::score::format`|`"[scoreformat]"` and `"[integration][scoreformat]"`|
|`zub::fullscore`, `zub::instrumentbook`, `core/src/scorevariables.hpp`|`"[fullscore],[instrumentbook]"` and `"[integration][fullscore]"`|
|`zub::drums`, two voices, a `DrumStaff` in the playback|`"[drums]"` and `"[integration][drums]"`; the widget: `zub_app_tests "[drums]"`|
|Score tabs, preview pane, player|`build/debug/tests/app/zub_app_tests "[score]"`; with lilypond: `"[.tools][score]"`|
