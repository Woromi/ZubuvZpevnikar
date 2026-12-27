#pragma once

#include <QList>
#include <QPoint>
#include <QString>
#include <QWidget>
#include <optional>

struct ScoreResult;
class QAction;
class QComboBox;
class QFrame;
class QHBoxLayout;
class QVBoxLayout;
class StaffInstrumentRow;
class QLabel;
class QListWidget;
class QScrollArea;
class QToolButton;
class SvgCanvas;

// Shows the engraved SVG of the latest successful score build, the build status, and the errors
// of a failed build. A failed build keeps the last good image on screen.
class ScorePreviewPane : public QWidget {
    Q_OBJECT
    friend struct AppTestAccess;

public:
    explicit ScorePreviewPane(QWidget* parent = nullptr);

    void showBuilding();
    void showResult(const ScoreResult& result);
    // Something about a score that was built all the same, until the next build: under the score,
    // like the errors. A double-click goes to its 1-based line and 0-based column.
    void showNotice(const QString& text, int line, int column);
    // The score is not built (e.g. not approved): `message` is shown in place of the errors.
    void showBlocked(const QString& message);
    void clear(); // no score: empty view, no status, no errors

    // Playback: the Play/Pause button and the tempo. Disabled with `reason` as its tooltip when
    // sound is not available (no fluidsynth or soundfont).
    enum class PlayState { Idle, Preparing, Playing };
    void setPlaybackAvailable(bool available, const QString& reason);
    void setPlayState(PlayState state);
    // The window's Play / Stop and Rebuild actions: the keys live there (the buttons have none),
    // their tooltips name them. The pane does not own them.
    void setKeyActions(QAction* play, QAction* rebuild);
    // The transport buttons beside Play (icons of the actions; greyed out while they cannot work):
    // Play from Start, Previous Bar, Next Bar, Repeat.
    void setTransportActions(QAction* fromStart, QAction* previousBar, QAction* nextBar,
                             QAction* repeat);
    bool playEnabled() const; // the Play / Pause button would work now
    void pressPlay();         // what the button does: Play when idle, else Pause
    // In the status line; an empty message brings the build's status back ("Built in 1.2 s").
    void showPlaybackMessage(const QString& message, bool error);
    double tempoFactor() const; // 0.5 ... 1.25 of the song's tempo
    // The staves of the shown score (zub::score::staves), one instrument choice each. A score with
    // one staff gets a combo in the toolbar, one with more an "Instruments..." button that opens a
    // list of them; none without staves. `label` names the staff, `fileInstrument` is the General
    // MIDI name the score file sets ("" if none: then "Automatic" means the app's guess).
    // `choices` are zub::midi::Instrument ids ("auto" = as the file or the app's guess), by index;
    // missing ones are "auto". Setting them emits nothing.
    // `chords`: the score's chord names get a row of their own after the staves, silent unless
    // `chordChoice` (an instrument id, "silent") picks an instrument; it has no "Save to file".
    // `melody`: likewise a row for the hidden melody (`\new Devnull`, the notes the lyrics follow).
    struct StaffInfo {
        QString label;
        QString fileInstrument;
        bool drums = false; // a drum staff: nothing to choose
        bool operator==(const StaffInfo&) const = default;
    };
    void setStaves(const QList<StaffInfo>& staves, const QStringList& choices, bool chords = false,
                   const QString& chordChoice = QStringLiteral("silent"), bool melody = false,
                   const QString& melodyChoice = QStringLiteral("voice"));
    QStringList staffChoices() const; // by staff index
    QString chordChoice() const;      // "silent" without chord names
    QString melodyChoice() const;     // "voice" without a hidden melody
    QWidget* playButton() const;      // for tests

    // Where the note that LilyPond linked to `line` (1-based) and `column` (0-based) is drawn, in
    // widget coordinates of the score view; a null point when the score has no such link. For
    // tests.
    QPoint noteViewPosition(int line, int column, int copy = 0) const;
    QWidget* scoreView() const; // the widget that shows the score (clicks on it jump to notes)

    // Where the notes of the score are linked to: x = 0-based column, y = 1-based line (like a
    // click's noteClicked), every link of the last successful build.
    QList<QPoint> notePositions() const;
    // The links that are notes of the music (the others are chord names, lyrics ...): only these
    // can be clicked, dragged over, or carry the caret. A new build clears them.
    void setSelectableNotes(const QList<QPoint>& positions);
    // Positions whose text is printed several times (a section used twice, `\repeat unfold`) and
    // how often: with them every link is a `copy` of its text, numbered from 0 in reading order
    // (-1: which one cannot be told). A new build has none until they are set.
    // `stavesPerSystem`: how many staves the score has.
    struct PrintedCopies {
        QPoint position; // x = column, y = line
        int count = 2;
    };
    void setCopies(const QList<PrintedCopies>& copies, int stavesPerSystem);
    // The score cursor, a vertical line before (`after`: behind) the note at this position
    // (x = column, y = line), at that printed copy of it; a null point hides it.
    void setCaretNote(const QPoint& position, bool after = false, int copy = 0);
    bool hasCaret() const; // for tests
    // Draws a translucent box around the notes at these positions (the editor's selection);
    // empty clears them. A new build clears them too: positions refer to its text.
    void setHighlightedNotes(const QList<QPoint>& positions);
    int highlightedNoteCount() const; // how many links are drawn highlighted; for tests
    // Draws everything that sounds now (notes of every staff, chord names, lyric syllables) in
    // an accent colour of its own, apart from the selection; empty clears it. A new build clears
    // it too.
    // `notes` are boxed around their link, `texts` (chord names, lyric syllables: the link is
    // where the text starts) over the text of that many characters.
    // `copy`: only that printed copy of the text, -1: all.
    struct SoundingNote {
        QPoint position; // x = column, y = line
        int copy = -1;
    };
    struct SoundingText {
        QPoint position;
        int characters = 1;
        int copy = -1;
    };
    void setSoundingNotes(const QList<SoundingNote>& notes, const QList<SoundingText>& texts = {});
    int soundingNoteCount() const; // how many links are drawn as sounding; for tests
    // The box drawn around the sounding link at this position, in widget coordinates of the score
    // view; none when it does not sound. For tests.
    std::optional<QRectF> soundingBox(const QPoint& position) const;
    // The leftmost (`right`: rightmost) selectable note on the staff the score cursor is on (x =
    // column, y = line) and its printed copy; none without a score cursor (the links are stale)
    // or off any staff.
    std::optional<std::pair<QPoint, int>> staffEdgeNote(bool right) const;
    QWidget* canvasWidget() const; // takes the keyboard focus; for tests
    // The actions of the context menu (the owner keeps them and their enabled state).
    void setRegionActions(const QList<QAction*>& actions);

    // Keys that edit the score like a text cursor, while the score has the keyboard focus.
    enum class KeyCommand { Left, Right, Home, End, Backspace, Delete, Undo, Redo };

signals:
    void playEnabledChanged(); // Play / Stop was enabled or disabled
    void rebuildRequested();
    void tempoChanged();      // the playback speed combo changed: the MIDI file must be built again
    void instrumentChanged(); // ... and so did a staff's instrument choice
    // "Save to file" of a staff: the General MIDI name of its chosen instrument.
    // `twelveString`: the 12-string guitar, written as the steel guitar (`gmName`) with its comment.
    void saveInstrumentRequested(int staff, const QString& gmName, bool twelveString);
    void playRequested(); // the Play button was pressed while idle
    void stopRequested(); // ... or Stop while preparing or playing
    // An error located in the score was double-clicked (1-based line and column).
    void errorActivated(int line, int column);
    // A note of the rendered score was clicked: its position in the score text (x = 0-based
    // column in code points, y = 1-based line). `after`: the click was right of the note (the text
    // cursor goes behind it, else before it). `extend`: Shift was held (select up to it).
    // `copy`: which printed copy of the note's text it was (setCopies).
    void noteClicked(const QPoint& position, int copy, bool after, bool extend);
    // The mouse was dragged from the note `anchor` over the score; `current` is the note nearest
    // the mouse, each with the side the mouse was on. Emitted whenever that changes.
    void notesDragged(const QPoint& anchor, int anchorCopy, bool anchorAfter, const QPoint& current,
                      int currentCopy, bool currentAfter);
    // A key of the score cursor: `extend` is Shift (select), `wholeScore` is Ctrl (Home/End go to
    // the whole score's start/end instead of the staff's).
    void keyCommand(ScorePreviewPane::KeyCommand command, bool extend, bool wholeScore);
    // A key of note input (ScoreInputBar::isInputKey) with the score focused: its text.
    void inputKey(const QString& text);
    // A note was double-clicked: select exactly it.
    void noteDoubleClicked(const QPoint& position, int copy);

private:
    void showLog();

    QToolButton* rebuild_ = nullptr;
    QToolButton* logButton_ = nullptr;
    QToolButton* play_ = nullptr;
    QComboBox* tempo_ = nullptr;
    void rebuildStaffRows();
    void markStaffChoicesFromRows();

    QToolButton* instrumentsButton_ = nullptr; // opens the popup (two or more staves)
    QFrame* instrumentsPopup_ = nullptr;
    QVBoxLayout* popupLayout_ = nullptr;
    QHBoxLayout* instrumentSlot_ = nullptr; // the toolbar's place of the single staff's row
    QList<StaffInfo> staves_;
    bool chords_ = false; // a row after the staves is the chord names'
    bool melody_ = false; // the last row is the hidden melody's
    QString melodyChoice_ = QStringLiteral("voice");
    QStringList staffChoices_;
    QString chordChoice_ = QStringLiteral("silent");
    QList<StaffInstrumentRow*> staffRows_;
    PlayState playState_ = PlayState::Idle;
    QAction* playAction_ = nullptr;
    QAction* rebuildAction_ = nullptr;
    bool playbackAvailable_ = true;
    QString unavailableReason_;
    QLabel* status_ = nullptr;
    QString buildStatus_; // what the status line says about the build, between playbacks
    bool buildStatusError_ = false;
    QList<QToolButton*> transport_; // Play from Start, Previous Bar, Next Bar, Repeat
    QScrollArea* scroll_ = nullptr;
    SvgCanvas* canvas_ = nullptr;
    QListWidget* errors_ = nullptr;
    QString log_;
    QList<QAction*> regionActions_;
};
