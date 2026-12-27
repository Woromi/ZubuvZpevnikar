#pragma once

#include "ScorePreviewPane.hpp"

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include <zub/core/scoreregion.hpp>
#include <zub/core/scoretiming.hpp>

class QAction;
class QStackedWidget;
class QTabWidget;
class QTimer;
class QCheckBox;
class QToolButton;
class QWidget;
class DrumKitWidget;
class FretboardWidget;
class NoteSounds;
class PlaybackRunner;
struct PlaybackResult;
class ScoreInputBar;
class ScorePlayer;
class ScoreRunner;
struct ScoreResult;
class SongEditor;

namespace KSyntaxHighlighting {
class Repository;
} // namespace KSyntaxHighlighting

// The score tabs of the open song (LilyPond): one tab per \lilypondfile, next to the song's own
// tab of the tab widget, with the score preview, the fretboard input, playback and the actions on
// selected notes. Owns the tabs after the first, their editors and everything the score feature
// needs; the window tells it the open song and the songbook, and reacts to its signals.
class ScoreTabs : public QObject {
    Q_OBJECT
    friend struct AppTestAccess;

public:
    // The work directories (per running instance, chosen by the window).
    struct Dirs {
        std::filesystem::path workDir;     // the score preview's build
        std::filesystem::path playbackDir; // the rendered WAV files
        std::filesystem::path soundsDir;   // the one-note sounds of fret clicks
    };
    // What only the window can do.
    struct Hooks {
        // Asks Save/Discard/Cancel for a modified editor; false if the user cancelled.
        std::function<bool(SongEditor*)> confirmClose;
        // The approval rule of builds for the risks of one score file (`key`), asking the user
        // when `askUser`; `unapproved` gets the constructs that still need approval.
        std::function<bool(const std::filesystem::path& key, std::vector<std::string> risks,
                           bool askUser, QString* unapproved)>
            approveScoreRisks;
        std::function<std::string(const SongEditor*)> inputNameOf; // "Artist/Title"
    };

    // `tabs`: the song's tab is index 0, the score tabs follow. `previewStack` holds the song's
    // PDF preview (`songPreview`, already added); the score preview is added after it.
    ScoreTabs(QTabWidget* tabs, QStackedWidget* previewStack, QWidget* songPreview,
              KSyntaxHighlighting::Repository& repository, const Dirs& dirs, Hooks hooks,
              QObject* parent);

    void setSong(SongEditor* song); // the open song, or nullptr
    void setSongbook(const std::filesystem::path& root, const std::filesystem::path& packageDir);
    // Stops the builds and deletes the score editors (before the syntax repository goes).
    void shutdown();

    // The editor of the current tab: the song's, a score's, or nullptr (no song, or a score tab
    // whose file is missing).
    SongEditor* currentEditor() const;
    bool onSongTab() const;
    bool anyScoreModified() const;
    std::vector<SongEditor*> scoreEditors() const; // the score tabs' editors (files that exist)
    // The score "Artist/X.ly" of the song: its file (existing, or empty) and its editor (nullptr
    // without a tab or while the file is missing).
    std::filesystem::path scorePath(const std::string& name) const;
    SongEditor* scoreEditor(const std::string& name) const;
    // The new or modified scores as (name, text): the song's PDF is built with them.
    std::vector<std::pair<std::string, std::string>> unsavedScores() const;
    void markPdfBuilt() { pdfStale_ = false; } // the song's PDF includes the scores as they are

    // Adds tabs for the song's scores (songScores); drops idle ones that are no longer its.
    void syncScoreTabs();
    void songTextChanged(); // the song's text changed: look for references (after a moment) ...
    // The Width radio buttons from the song's text, and which scores are not in the song.
    void updateScoreWidthBars();
    // Actions on the selected notes of a score (tie, slur ...): enabled with a selection in the
    // score editor; the preview marks the notes of the selection a moment after it changes.
    void updateRegionActions();
    void removeScoreTabs(); // all, without asking
    // Asks about every modified or new score (Save/Discard/Cancel); false if the user cancelled.
    bool confirmCloseScores();
    void newScore();                // Edit → New Score…
    void updateSoundAvailability(); // fluidsynth and a soundfont: enables Play and Sound

    // Actions for the window's menus (the shortcuts live here, once); all are disabled unless a
    // score tab is current.
    QAction* insertStagedAction() const { return insertStagedAction_; } // Alt+N, needs staged notes
    void tidyScore(); // the current tab's: its white space (zub::score::format), one undo step
    QAction* clearStagedAction() const { return clearStagedAction_; } // no key (Escape is per tab)
    QAction* playAction() const { return playAction_; }               // Ctrl+Space: Play / Pause
    QAction* playFromStartAction() const { return playFromStartAction_; } // Ctrl+Shift+Space
    QAction* previousBarAction() const { return previousBarAction_; }     // Alt+PgUp
    QAction* nextBarAction() const { return nextBarAction_; }             // Alt+PgDown
    QAction* repeatAction() const { return repeatAction_; } // loop the selection or the score
    QAction* fretboardAction() const { return fretboardAction_; } // the score tabs' fretboard
    QAction* rebuildAction() const { return rebuildAction_; } // Ctrl+R: Rebuild Score Preview

signals:
    void statusMessage(const QString& text, int timeoutMs);
    // The song's text should become this (one undo step).
    void songTextReplaceRequested(const std::string& text);
    void songPdfRequested(); // the song's PDF should be rebuilt
    void actionsChanged();   // the window's actions depend on the current tab and editors
    void windowTitleChanged();
    void editStateChanged(); // Undo, Redo, Cut, Copy, Paste follow the current editor
    void scoreForgotten(const std::filesystem::path& path); // its approvals end

private:
    struct ScoreTab {
        std::string name;            // "Artist/X.ly", as in \lilypondfile{}
        QWidget* page = nullptr;     // the tab's widget
        QPointer<SongEditor> editor; // null while the score is missing
        ScoreInputBar* inputBar = nullptr;
        FretboardWidget* fretboard = nullptr;
        QWidget* inputPanel = nullptr; // {input bar, fretboard, drum kit}; with fretboardAction_
        // The event (editor text range) whose positions the fretboard staging was loaded from while
        // it is the one selected note or chord: Insert replaces it then.
        std::optional<zub::scoreregion::Range> replaceTarget;
        QWidget* editorPane = nullptr;       // the editor and the Selection row
        QStackedWidget* regionBar = nullptr; // the Selection row: hint (0) or the buttons (1)
        QCheckBox* soundButton = nullptr;    // "Click Sound": only with the fretboard
        DrumKitWidget* drumKit = nullptr;    // in the fretboard's place in a drum staff
    };

    // The scores the song's text includes, then also those that are its own by their name
    // (zub::songfiles::ownScores), as "Artist/X.ly".
    std::vector<std::string> includedScores() const;
    std::vector<std::string> songScores() const;
    // Adds the tab of score `name` ("Artist/X.ly"). Without `editor` the score is loaded from
    // disk, or shown as missing.
    void addScoreTab(const std::string& name, SongEditor* editor = nullptr);
    void createMissingScore(const std::string& name); // a missing score's tab becomes a new score
    void attachScoreEditor(int tabIndex, SongEditor* editor);
    int scoreTabIndex(const std::string& name) const; // tab widget index, or -1
    void closeScoreTab(int tabIndex);                 // asks to save a modified score
    void updateCloseButtons();                        // which tabs can be closed
    void dropScoreTab(int tabIndex);                  // removes the tab without asking
    void updateScoreTabTitle(const SongEditor* editor);
    std::filesystem::path newScorePath(const std::string& name) const;
    void onTabChanged();
    bool confirmCloseScore(const std::string& name, SongEditor* score);
    void removeScoreReference(const std::string& name);

    void setScoreWidth(const std::string& name, bool narrow);

    void updateFretboard(); // the current score tab's input panel
    void updateKeyActions();         // enabled state of the window's score actions
    bool regionHasSelection() const; // the Selection row shows its buttons
    // The music event the editor's selection touches, when it is exactly one.
    std::optional<zub::scoreregion::Range> singleSelectedEvent(SongEditor* editor) const;
    std::string stagedToken(const ScoreTab& tab) const;
    void splitDrumVoices();   // the selected bars, by the remembered rule
    void joinDrumVoices();    // ... in one voice again
    void toggleDrumMark(bool flam); // ghost notes or flams of the selected drums, on or off
    void insertStagedNotes(); // of the current tab: the staged positions as a note or chord
    void showInputName(bool drums);
    void instrumentChosen(); // the input bar's Instrument box: may change the cursor's staff
    void soundFret(FretboardWidget* fretboard, int string, int fret);
    void soundDrum(int key);

    void requestScorePreview(bool userAsked = false);
    void showScoreResult(const ScoreResult& result);
    void showStaves(SongEditor* editor, const std::string& name);
    void saveStaffInstrument(int staff, const QString& gmName, bool twelveString);

    // Playback of the score preview (fluidsynth renders the build's MIDI file, Qt Multimedia plays
    // the WAV) and the sound of a clicked fret.
    void connectPlayer();
    void playScore();
    void stopPlayback();
    void forgetScoreMidi(); // stops Play and drops the MIDI file of the last build
    void showPlaybackResult(const PlaybackResult& result);
    // The score cursor as the play position: the timeline of the latest build (note list, MIDI
    // tempo map) tells where in the audio the cursor's note sounds, and which note sounds now.
    void buildTimeline(const ScoreResult& result);
    void showMismatch(const zub::scoretiming::Source& source); // parts that do not fit together
    std::optional<double> startSeconds() const; // where Play starts for the cursor or selection
    void rememberPlayStart(); // Play was asked for: where it starts, what Repeat loops
    void startPlayback();     // renders (or takes the cached audio) and plays from playFrom_
    void playFromStart();
    void stepBar(bool forward); // Previous Bar / Next Bar
    void seekTo(double seconds); // while playing: the player and the cursor go there
    void startFollowing();                                   // the cursor follows the playing notes
    void stopFollowing();              // the cursor stays at the last note played
    void followTick();                 // a timer: the player's position -> followAt
    void followAt(double seconds);     // cursor behind the note that began last, marks all sounding
                                       // that sounds in the preview
    void playbackEnded(); // the music (or the audio) is over
    void showSounding(double seconds); // the editor's marks and the preview's boxes for that time

    void updateScoreHighlights();
    // From the preview; `copy`: which printed copy of the note's text.
    void clickScoreNote(const QPoint& position, int copy, bool after, bool extend);
    void selectScoreNotes(const QPoint& anchor, int anchorCopy, bool anchorAfter,
                          const QPoint& current, int currentCopy, bool currentAfter); // a drag
    void doubleClickScoreNote(const QPoint& position, int copy); // selects that event
    // A key pressed while the preview has the focus: moves the score cursor, extends the
    // selection, deletes events, undoes.
    void inputKey(const QString& text); // a note-input key on the preview or the fretboard
    void scoreKey(ScorePreviewPane::KeyCommand command, bool extend, bool wholeScore);
    // Caret offsets, any order; `lowCopy`: the printed copy of the lower one's note.
    void selectScoreOffsets(std::size_t anchor, std::size_t current, int lowCopy);
    int copyAt(std::size_t offset) const; // the printed copy the caret there stands at
    std::optional<std::size_t> caretOffsetOf(const QPoint& position, bool after) const;
    void indexScoreEvents();

    QTabWidget* tabs_;             // song tab (index 0) + one tab per score
    QStackedWidget* previewStack_; // {song PDF preview, score preview}
    QWidget* songPreview_;
    KSyntaxHighlighting::Repository& repository_;
    Hooks hooks_;
    SongEditor* song_ = nullptr; // the open song, if any
    std::filesystem::path songbookRoot_;
    std::filesystem::path packageDir_;

    std::vector<ScoreTab> scoreTabs_;  // in tab order, from index 1
    QTimer* fretboardTimer_ = nullptr; // cursor or text moved: refresh the fretboard
    QList<QAction*> regionActions_;    // Tie, Slur ...: on the selected notes of a score
    QTimer* highlightTimer_ = nullptr; // selection moved: mark its notes in the preview
    bool scoreLinksFresh_ = false;     // the preview's note positions match the editor text
    // Of the text the preview was built from (valid while scoreLinksFresh_): the music events, the
    // event of each link ({line, column}), a link of each event, the event a selection started at.
    std::vector<zub::scoreregion::Range> scoreEvents_;
    // Every link of the preview (any kind) with its offset in the text, by offset: the links that
    // sound at a time are those inside the sounding ranges. `head`: the link is at a note's own
    // text (a pitch, a rest), not at what is written after it (a slur, a tie, a glissando).
    struct LinkOffset {
        std::size_t offset;
        QPoint position;
        bool head;
    };
    std::vector<LinkOffset> linkOffsets_;
    std::map<std::pair<int, int>, std::size_t> linkEvent_;
    std::map<std::size_t, QPoint> eventLink_;
    // The stops (zub::scoreregion::caretStop) the keys of the preview selected from and to; valid
    // while the editor's selection is still what they stand for.
    std::optional<std::pair<std::size_t, std::size_t>> scoreStops_;
    std::optional<std::size_t> scoreAnchor_; // byte offset where a selection started
    // A text may be printed several times: the copy that was clicked or played last, for a caret
    // (or the start of a selection) at this offset. Elsewhere the first one.
    std::optional<std::pair<std::size_t, int>> caretCopy_;
    QAction* fretboardAction_ = nullptr;  // "Fretboard" / "Drum Kit": shows the input panels
    QTimer* scoreSyncTimer_ = nullptr;    // song text changed: look for new \lilypondfile
    QTimer* scorePreviewTimer_ = nullptr; // score text changed: rebuild the score preview
    bool pdfStale_ = false;               // a score changed since the song's PDF was built
    ScorePreviewPane* scorePreview_ = nullptr;
    ScoreRunner* scoreRunner_ = nullptr;
    PlaybackRunner* playbackRunner_ = nullptr;
    ScorePlayer* scorePlayer_ = nullptr;
    // Valid while scoreLinksFresh_ (the editor's text is the text the build was made from).
    zub::scoretiming::Timeline timeline_;
    std::optional<double> playFrom_; // seconds Play was asked to start at; none: the start
    QTimer* followTimer_ = nullptr;
    bool following_ = false; // the cursor moves with the playing notes
    std::filesystem::path playingWav_; // what the player plays (a click restarts it from there)
    std::optional<std::size_t> endedAt_; // the caret the end of the playback left; Play: from 0
    qint64 seekMs_ = -1;               // the position the player was just sent to, else -1
    QElapsedTimer seekGuard_;
    std::optional<std::size_t> followOffset_; // where following put the cursor
    int followCopy_ = 0;                      // ... at which printed copy
    double followSeconds_ = 0;                // the time followAt last showed
    std::optional<std::size_t> shownBar_;     // the bar the status line names while playing
    // Repeat with a selection: the selection stays while its music loops (seconds, first pass).
    std::optional<std::pair<std::size_t, std::size_t>> loopSelection_;
    double loopStart_ = 0;
    double loopEnd_ = 0;
    // Previous/Next Bar while idle put the caret before a bar's first note: which pass of it (a
    // repeat plays the same text twice), while the caret stays there.
    std::optional<std::pair<std::size_t, double>> barCaret_;
    QPointer<SongEditor> markedEditor_;       // the editor that has playback marks
    std::vector<std::pair<std::size_t, std::size_t>> markedRanges_; // ... and which
    std::string timelineText_; // the score text timeline_ was built for
    NoteSounds* noteSounds_ = nullptr;
    bool scoreAmp_ = false; // the latest preview build's MIDI file is for the amp instrument
    std::filesystem::path
        scoreAmpMidi_; // ... and the amp staves' own file when others don't use it
    // The instrument choices of each staff (zub::midi::Instrument ids, "auto" = as the file), by
    // score name ("Artist/X.ly"): kept for the session only.
    std::map<std::string, QStringList> staffChoices_;
    std::map<std::string, QString> chordChoices_; // the chord names' instrument per score (session)
    std::map<std::string, QString> melodyChoices_; // the hidden melody's instrument (session)
    QAction* insertStagedAction_ = nullptr;
    QAction* clearStagedAction_ = nullptr;
    QAction* playAction_ = nullptr;
    QAction* playFromStartAction_ = nullptr;
    QAction* previousBarAction_ = nullptr;
    QAction* nextBarAction_ = nullptr;
    QAction* repeatAction_ = nullptr;
    QAction* rebuildAction_ = nullptr;
    QAction* soundAction_ = nullptr;               // "Sound": clicking a fret plays the note
    std::filesystem::path scoreMidi_;              // the MIDI file of the latest successful build
    std::filesystem::path playbackCacheDir_;       // the rendered WAV files
    std::filesystem::path scoreWorkDir_;
};
