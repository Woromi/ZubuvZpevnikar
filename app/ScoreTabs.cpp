#include "ScoreTabs.hpp"

#include "DrumKitWidget.hpp"
#include "FretboardWidget.hpp"
#include "NoteSounds.hpp"
#include "PlaybackRunner.hpp"
#include "ScoreInputBar.hpp"
#include "ScorePlayer.hpp"
#include "ScoreRunner.hpp"
#include "SongEditor.hpp"
#include "SoundTools.hpp"
#include "convert.hpp"

#include <KSyntaxHighlighting/Repository>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QTextBlock>
#include <QTextCursor>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <zub/core/drums.hpp>
#include <zub/core/drumvoices.hpp>
#include <zub/core/fretboard.hpp>
#include <zub/core/fullscore.hpp>
#include <zub/core/library.hpp>
#include <zub/core/midi.hpp>
#include <zub/core/safety.hpp>
#include <zub/core/score.hpp>
#include <zub/core/scoreformat.hpp>
#include <zub/core/scoreregion.hpp>
#include <zub/core/scorestaff.hpp>
#include <zub/core/song.hpp>
#include <zub/core/songbook.hpp>
#include <zub/core/songedit.hpp>
#include <zub/core/songfiles.hpp>
#include <zub/core/textfile.hpp>

namespace {
// How long the last note may ring after the music's end before playback stops (the audio's tail is
// the soundfont's release, seconds long).
constexpr double ringOut = 0.3;
} // namespace

namespace {

const auto fretboardKey = QStringLiteral("score/fretboard");
const auto fretboardSoundKey = QStringLiteral("playback/fretboardSound");
const auto drumVoicesKey = QStringLiteral("score/drumVoices"); // "hands" (default) or "cymbals"

zub::drums::VoiceRule drumVoiceRule() {
    return QSettings().value(drumVoicesKey).toString() == QStringLiteral("cymbals")
               ? zub::drums::VoiceRule::CymbalsDrums
               : zub::drums::VoiceRule::HandsFeet;
}

std::filesystem::path pathOfName(const std::string& name) {
    return std::filesystem::path(std::u8string(name.begin(), name.end()));
}

// "Artist/X.ly": the name a \lilypondfile can carry that the app edits as a score.
bool validScoreName(const std::string& name) {
    return !zub::invalidInputName(name) && name.size() > 3 && name.ends_with(".ly") &&
           name[name.size() - 4] != '/';
}

// The action's key as the user sees it, for tooltips.
QString keyOf(const QAction* action) {
    return action->shortcut().toString(QKeySequence::NativeText);
}

} // namespace

namespace {
// A checkbox that shows and switches a checkable action (its text, tooltip, enabled state).
QCheckBox* checkBoxFor(QAction* action, QWidget* parent) {
    auto* box = new QCheckBox(parent);
    const auto sync = [box, action] {
        const QSignalBlocker blocker(box);
        box->setText(action->text());
        box->setToolTip(action->toolTip());
        box->setEnabled(action->isEnabled());
        box->setChecked(action->isChecked());
    };
    sync();
    QObject::connect(action, &QAction::changed, box, sync);
    QObject::connect(action, &QAction::toggled, box, sync);
    QObject::connect(box, &QCheckBox::toggled, action, &QAction::setChecked);
    return box;
}
} // namespace

ScoreTabs::ScoreTabs(QTabWidget* tabs, QStackedWidget* previewStack, QWidget* songPreview,
                     KSyntaxHighlighting::Repository& repository, const Dirs& dirs, Hooks hooks,
                     QObject* parent)
    : QObject(parent), tabs_(tabs), previewStack_(previewStack), songPreview_(songPreview),
      repository_(repository), hooks_(std::move(hooks)), playbackCacheDir_(dirs.playbackDir),
      scoreWorkDir_(dirs.workDir) {
    scorePreview_ = new ScorePreviewPane(previewStack_);
    previewStack_->addWidget(scorePreview_);
    noteSounds_ = new NoteSounds(dirs.soundsDir, this);
    connect(noteSounds_, &NoteSounds::failed, this,
            [this](const QString& message) { emit statusMessage(message, 8000); });

    // Scores: the song's \lilypondfile references become tabs (a moment after the text stops
    // changing); the score preview rebuilds a moment after the score text stops changing.
    scoreSyncTimer_ = new QTimer(this);
    scoreSyncTimer_->setSingleShot(true);
    scoreSyncTimer_->setInterval(600);
    connect(scoreSyncTimer_, &QTimer::timeout, this, &ScoreTabs::syncScoreTabs);
    scorePreviewTimer_ = new QTimer(this);
    scorePreviewTimer_->setSingleShot(true);
    scorePreviewTimer_->setInterval(600);
    connect(scorePreviewTimer_, &QTimer::timeout, this, [this] { requestScorePreview(); });
    // The fretboard follows the score's cursor and text a moment after they stop moving.
    fretboardTimer_ = new QTimer(this);
    fretboardTimer_->setSingleShot(true);
    fretboardTimer_->setInterval(80);
    connect(fretboardTimer_, &QTimer::timeout, this, &ScoreTabs::updateFretboard);
    // The keys of these actions; the tooltips take them from here, never typed by hand.
    insertStagedAction_ = new QAction(tr("Insert Staged Notes"), this);
    insertStagedAction_->setObjectName(QStringLiteral("scoreInsertStaged"));
    insertStagedAction_->setShortcut(QKeySequence(Qt::ALT | Qt::Key_N));
    insertStagedAction_->setShortcutContext(Qt::WindowShortcut);
    insertStagedAction_->setEnabled(false);
    clearStagedAction_ = new QAction(tr("Clear Staged Notes"), this);
    clearStagedAction_->setObjectName(QStringLiteral("scoreClearStagedMenu"));
    clearStagedAction_->setEnabled(false);
    playAction_ = new QAction(tr("Play / Pause"), this);
    playAction_->setObjectName(QStringLiteral("scorePlayAction"));
    playAction_->setIcon(
        QIcon::fromTheme(QStringLiteral("media-playback-start"),
                         QApplication::style()->standardIcon(QStyle::SP_MediaPlay)));
    playAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Space));
    playAction_->setShortcutContext(Qt::WindowShortcut);
    playAction_->setEnabled(false);
    // The transport beside Play: icons from the theme, Qt's own where it has none (Windows).
    const auto transport = [this](const QString& text, const char* name, const char* icon,
                                  QStyle::StandardPixmap fallback, const QKeySequence& key) {
        auto* action = new QAction(text, this);
        action->setObjectName(QString::fromLatin1(name));
        action->setIcon(QIcon::fromTheme(QString::fromLatin1(icon),
                                         fallback == QStyle::SP_CustomBase
                                             ? QIcon()
                                             : QApplication::style()->standardIcon(fallback)));
        action->setShortcut(key);
        action->setShortcutContext(Qt::WindowShortcut);
        action->setEnabled(false);
        return action;
    };
    playFromStartAction_ =
        transport(tr("Play from Start"), "scorePlayFromStartAction", "media-skip-backward",
                  QStyle::SP_MediaSkipBackward, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Space));
    previousBarAction_ =
        transport(tr("Previous Bar"), "scorePreviousBarAction", "media-seek-backward",
                  QStyle::SP_MediaSeekBackward, QKeySequence(Qt::ALT | Qt::Key_PageUp));
    nextBarAction_ =
        transport(tr("Next Bar"), "scoreNextBarAction", "media-seek-forward",
                  QStyle::SP_MediaSeekForward, QKeySequence(Qt::ALT | Qt::Key_PageDown));
    repeatAction_ = transport(tr("Repeat", "playback: loop the music"), "scoreRepeatAction",
                              "media-playlist-repeat", QStyle::SP_CustomBase, {});
    repeatAction_->setCheckable(true); // for the session
    repeatAction_->setToolTip(tr("Repeat the selection, or the whole score"));
    connect(playFromStartAction_, &QAction::triggered, this, &ScoreTabs::playFromStart);
    connect(previousBarAction_, &QAction::triggered, this, [this] { stepBar(false); });
    connect(nextBarAction_, &QAction::triggered, this, [this] { stepBar(true); });
    rebuildAction_ = new QAction(tr("Rebuild Score Preview"), this);
    rebuildAction_->setObjectName(QStringLiteral("scoreRebuildAction"));
    rebuildAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
    rebuildAction_->setShortcutContext(Qt::WindowShortcut);
    rebuildAction_->setEnabled(false);
    // Window shortcuts need a widget of the window; the main window may add them to menus too.
    for (QAction* action : {insertStagedAction_, playAction_, playFromStartAction_,
                            previousBarAction_, nextBarAction_, rebuildAction_})
        tabs_->addAction(action);
    connect(insertStagedAction_, &QAction::triggered, this, &ScoreTabs::insertStagedNotes);
    connect(clearStagedAction_, &QAction::triggered, this, [this] {
        if (const int index = tabs_->currentIndex(); index >= 1 && !onSongTab()) {
            const ScoreTab& tab = scoreTabs_[static_cast<std::size_t>(index - 1)];
            tab.fretboard->clearStaged();
            tab.drumKit->clearStaged();
        }
    });
    connect(playAction_, &QAction::triggered, scorePreview_, &ScorePreviewPane::pressPlay);
    connect(rebuildAction_, &QAction::triggered, this, [this] {
        if (!onSongTab() && tabs_->currentIndex() >= 1)
            requestScorePreview(true);
    });
    scorePreview_->setKeyActions(playAction_, rebuildAction_);
    scorePreview_->setTransportActions(playFromStartAction_, previousBarAction_, nextBarAction_,
                                       repeatAction_);
    // The key (shown in the Rebuild button's tooltip above) is View > Rebuild Preview's
    // (MainWindow): one Ctrl+R for the song's PDF, a score and a songbook.
    rebuildAction_->setShortcut({});
    connect(scorePreview_, &ScorePreviewPane::playEnabledChanged, this,
            &ScoreTabs::updateKeyActions);
    fretboardAction_ = new QAction(this);
    fretboardAction_->setCheckable(true);
    fretboardAction_->setChecked(QSettings().value(fretboardKey, true).toBool());
    showInputName(false);
    connect(fretboardAction_, &QAction::toggled, this, [this](bool shown) {
        QSettings().setValue(fretboardKey, shown);
        for (const ScoreTab& tab : scoreTabs_) {
            if (tab.inputPanel)
                tab.inputPanel->setVisible(shown);
            if (tab.soundButton)
                tab.soundButton->setVisible(shown);
        }
        updateFretboard();
        updateKeyActions();
    });
    // An on/off switch: a speaker icon shows whether a click on a fret or a drum sounds.
    soundAction_ = new QAction(tr("Click Sound"), this);
    soundAction_->setCheckable(true);
    soundAction_->setChecked(QSettings().value(fretboardSoundKey, true).toBool());
    soundAction_->setToolTip(tr("Play the note when a fret or a drum is clicked"));
    const auto showSoundState = [this](bool on) {
        const QString icon =
            on ? QStringLiteral("audio-volume-high") : QStringLiteral("audio-volume-muted");
        soundAction_->setIcon(QIcon::fromTheme(icon));
        soundAction_->setStatusTip(on ? tr("Clicks on frets and drums play their note.")
                                      : tr("Clicks on frets and drums are silent."));
    };
    showSoundState(soundAction_->isChecked());
    connect(soundAction_, &QAction::toggled, this, [this, showSoundState](bool on) {
        QSettings().setValue(fretboardSoundKey, on);
        showSoundState(on);
        emit statusMessage(soundAction_->statusTip(), 3000);
    });
    // Actions on the selected notes of a score: one undo step each, the notes stay selected.
    highlightTimer_ = new QTimer(this);
    highlightTimer_->setSingleShot(true);
    highlightTimer_->setInterval(120);
    connect(highlightTimer_, &QTimer::timeout, this, &ScoreTabs::updateScoreHighlights);
    {
        using zub::scoreregion::Action;
        struct Entry {
            const char* name;
            QString text;
            QString tip;
            Action action;
        };
        const Entry entries[] = {
            {"Tie", tr("Tie"), tr("Tie the selected notes: ~ after each one but the last"),
             Action::Tie},
            {"Slur", tr("Slur"),
             tr("Slur over the selected notes: ( after the first, ) after the last"), Action::Slur},
            {"Glissando", tr("Glissando"), tr("Glissando after the first selected note"),
             Action::Glissando},
            {"Repeat", tr("Repeat"), tr("Play the selected notes twice: \\repeat volta 2 { ... }"),
             Action::Repeat},
            {"StrokeDown", tr("Stroke Down"),
             tr("Down stroke over every selected chord and note (replaces an up stroke)"),
             Action::StrokeDown},
            {"StrokeUp", tr("Stroke Up"),
             tr("Up stroke over every selected chord and note (replaces a down stroke)"),
             Action::StrokeUp},
            {"DeadNotes", tr("Dead Notes"),
             tr("Dead (muted) notes: \\deadNote before every selected note; again removes them"),
             Action::DeadNotes},
        };
        for (const Entry& entry : entries) {
            auto* action = new QAction(entry.text, this);
            action->setObjectName(QString::fromLatin1(entry.name));
            action->setToolTip(entry.tip);
            action->setEnabled(false);
            connect(action, &QAction::triggered, this, [this, a = entry.action] {
                if (SongEditor* editor = currentEditor(); editor && !onSongTab()) {
                    zub::scoreregion::Refusal why = zub::scoreregion::Refusal::NothingToApply;
                    editor->applyRegionAction(a, &why);
                    if (why == zub::scoreregion::Refusal::SlurPresent)
                        emit statusMessage(
                            tr("A slur is already open here or the selection has slur marks."),
                            6000);
                    if (why == zub::scoreregion::Refusal::CrossesBlock)
                        emit statusMessage(
                            tr("The selection crosses a { } block: select notes within one "
                               "block."),
                            6000);
                    updateRegionActions();
                }
            });
            regionActions_.append(action);
        }
        // Drums: the marks of a note.
        const auto addMark = [this](const QString& name, const QString& text, const QString& tip,
                                    bool flam) {
            auto* mark = new QAction(text, this);
            mark->setObjectName(name);
            mark->setToolTip(tip);
            mark->setEnabled(false);
            connect(mark, &QAction::triggered, this, [this, flam] { toggleDrumMark(flam); });
            regionActions_.append(mark);
        };
        addMark(QStringLiteral("GhostNote"), tr("Ghost Note"),
                tr("Ghost notes: the selected snare and tom notes in brackets, played very softly; "
                   "again removes them"),
                false);
        addMark(QStringLiteral("Flam"), tr("Flam"),
                tr("Flam: a small note right before the selected snare and tom notes; again "
                   "removes it"),
                true);
        // Drums: the selected bars in two voices. The menu says which drums go up.
        auto* split = new QAction(tr("Split Voices"), this);
        split->setObjectName(QStringLiteral("SplitVoices"));
        split->setToolTip(tr("Write the selected bars in two voices, stems up and stems down; the "
                             "arrow chooses which drums go up"));
        split->setEnabled(false);
        auto* menu = new QMenu(tabs_);
        auto* rules = new QActionGroup(menu);
        const auto addRule = [this, menu, rules](const QString& text, const QString& value) {
            QAction* rule = menu->addAction(text);
            rule->setCheckable(true);
            rules->addAction(rule);
            connect(rule, &QAction::triggered, this, [this, value] {
                QSettings().setValue(drumVoicesKey, value);
                splitDrumVoices();
            });
            return rule;
        };
        QAction* hands = addRule(tr("Hands Up, Feet Down"), QStringLiteral("hands"));
        QAction* cymbals =
            addRule(tr("Cymbals Up, Snare and Kick Down"), QStringLiteral("cymbals"));
        connect(menu, &QMenu::aboutToShow, this, [hands, cymbals] {
            (drumVoiceRule() == zub::drums::VoiceRule::HandsFeet ? hands : cymbals)
                ->setChecked(true);
        });
        split->setMenu(menu);
        connect(split, &QAction::triggered, this, &ScoreTabs::splitDrumVoices);
        regionActions_.append(split);
        auto* join = new QAction(tr("Join Voices"), this);
        join->setObjectName(QStringLiteral("JoinVoices"));
        join->setToolTip(tr("Write the selected bars in one voice again: every moment is one "
                            "chord to edit"));
        join->setEnabled(false);
        connect(join, &QAction::triggered, this, &ScoreTabs::joinDrumVoices);
        regionActions_.append(join);
    }
    scorePreview_->setRegionActions(regionActions_);
    connect(scorePreview_, &ScorePreviewPane::notesDragged, this, &ScoreTabs::selectScoreNotes);
    connect(scorePreview_, &ScorePreviewPane::noteClicked, this, &ScoreTabs::clickScoreNote);
    connect(scorePreview_, &ScorePreviewPane::keyCommand, this, &ScoreTabs::scoreKey);
    connect(scorePreview_, &ScorePreviewPane::inputKey, this, &ScoreTabs::inputKey);
    connect(scorePreview_, &ScorePreviewPane::noteDoubleClicked, this,
            &ScoreTabs::doubleClickScoreNote);
    scoreRunner_ = new ScoreRunner(this);
    connect(scoreRunner_, &ScoreRunner::started, scorePreview_, &ScorePreviewPane::showBuilding);
    connect(scoreRunner_, &ScoreRunner::started, this, [this] {
        // The build replaces the MIDI file: nothing to play until it is done.
        playbackRunner_->cancel();
        scorePlayer_->stop();
        stopFollowing();
        timeline_ = {};
        endedAt_.reset();
        scorePreview_->setPlayState(ScorePreviewPane::PlayState::Idle);
        scoreMidi_.clear();
        updateSoundAvailability();
    });
    // A new tempo is a new MIDI file: rebuild the preview like after an edit.
    connect(scorePreview_, &ScorePreviewPane::tempoChanged, this,
            [this] { scorePreviewTimer_->start(); });
    // ... and a new instrument is another instrument in the MIDI file.
    connect(scorePreview_, &ScorePreviewPane::instrumentChanged, this, [this] {
        if (!onSongTab() && tabs_->currentIndex() >= 1) {
            const std::string& name =
                scoreTabs_[static_cast<std::size_t>(tabs_->currentIndex() - 1)].name;
            staffChoices_[name] = scorePreview_->staffChoices();
            chordChoices_[name] = scorePreview_->chordChoice();
            melodyChoices_[name] = scorePreview_->melodyChoice();
        }
        scoreRunner_->cancel(); // a build under way has the old instrument
        forgetScoreMidi(); // the old MIDI file has the old instrument: no Play until the rebuild
        scorePreviewTimer_->start();
    });
    connect(scorePreview_, &ScorePreviewPane::saveInstrumentRequested, this,
            &ScoreTabs::saveStaffInstrument);
    connect(scoreRunner_, &ScoreRunner::finished, this, &ScoreTabs::showScoreResult);
    playbackRunner_ = new PlaybackRunner(this);
    scorePlayer_ = new ScorePlayer(this);
    followTimer_ = new QTimer(this);
    followTimer_->setInterval(30);
    connect(followTimer_, &QTimer::timeout, this, &ScoreTabs::followTick);
    connect(playbackRunner_, &PlaybackRunner::started, this, [this] {
        scorePreview_->setPlayState(ScorePreviewPane::PlayState::Preparing);
        scorePreview_->showPlaybackMessage(tr("Preparing playback…"), false);
    });
    connect(playbackRunner_, &PlaybackRunner::finished, this, &ScoreTabs::showPlaybackResult);
    connectPlayer();
    connect(scorePreview_, &ScorePreviewPane::playRequested, this, &ScoreTabs::playScore);
    connect(scorePreview_, &ScorePreviewPane::stopRequested, this, &ScoreTabs::stopPlayback);
    updateSoundAvailability();
    connect(scorePreview_, &ScorePreviewPane::rebuildRequested, this,
            [this] { requestScorePreview(true); });
    connect(scorePreview_, &ScorePreviewPane::errorActivated, this, [this](int line, int) {
        if (SongEditor* editor = currentEditor(); editor && !onSongTab())
            editor->goToLine(line);
    });
    connect(tabs_, &QTabWidget::currentChanged, this, &ScoreTabs::onTabChanged);
}

// The player's signals (a test stands in another player, see AppTestAccess).
void ScoreTabs::connectPlayer() {
    connect(scorePlayer_, &ScorePlayer::finished, this, &ScoreTabs::playbackEnded);
    connect(scorePlayer_, &ScorePlayer::failed, this, [this](const QString& message) {
        stopFollowing();
        scorePreview_->setPlayState(ScorePreviewPane::PlayState::Idle);
        scorePreview_->showPlaybackMessage(tr("Cannot play: %1").arg(message), true);
    });
}

void ScoreTabs::setSong(SongEditor* song) {
    song_ = song;
}

void ScoreTabs::setSongbook(const std::filesystem::path& root,
                            const std::filesystem::path& packageDir) {
    songbookRoot_ = root;
    packageDir_ = packageDir;
}

void ScoreTabs::shutdown() {
    scoreRunner_->cancel();
    playbackRunner_->cancel();
    for (const ScoreTab& tab : scoreTabs_) {
        if (tab.editor) {
            disconnect(tab.editor, nullptr, this, nullptr);
            disconnect(tab.editor->textEdit(), nullptr, this, nullptr);
            delete tab.editor;
        }
    }
    scoreTabs_.clear();
    // The window's widgets (the tabs, the song editor) go next, while this object lives on as
    // its child: nothing may reach them from here any more.
    disconnect(tabs_, nullptr, this, nullptr);
    song_ = nullptr;
}

bool ScoreTabs::confirmCloseScores() {
    // Scores first: discarding a new one edits the song, which is asked about after.
    // Copies: saving a score may change the tabs.
    std::vector<std::pair<std::string, QPointer<SongEditor>>> scores;
    for (const ScoreTab& tab : scoreTabs_)
        if (tab.editor)
            scores.emplace_back(tab.name, tab.editor);
    for (const auto& [name, score] : scores) {
        if (!score || !(score->isModified() || score->isNew()))
            continue;
        if (const int index = scoreTabIndex(name); index > 0)
            tabs_->setCurrentIndex(index); // show what is being asked about
        if (!confirmCloseScore(name, score))
            return false;
    }
    return true;
}

bool ScoreTabs::confirmCloseScore(const std::string& name, SongEditor* score) {
    if (!score->isNew())
        return hooks_.confirmClose(score);
    const auto answer = QMessageBox::question(
        tabs_->window(), tr("Unsaved changes"),
        tr("Discard the new score %1? Its \\lilypondfile line is removed from the song too.")
            .arg(toQString(name)),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Cancel)
        return false;
    if (answer == QMessageBox::Save) {
        if (auto saved = score->save(); !saved) {
            QMessageBox::warning(tabs_->window(), tr("Cannot save score"), saved.error());
            return false;
        } else if (*saved == SongEditor::SaveResult::Cancelled) {
            return false;
        }
        return true;
    }
    removeScoreReference(name);
    return true;
}

void ScoreTabs::removeScoreReference(const std::string& name) {
    if (!song_ || song_->textEdit()->isReadOnly())
        return;
    emit songTextReplaceRequested(zub::songedit::removeScoreReference(song_->content(), name));
}

SongEditor* ScoreTabs::currentEditor() const {
    if (!song_)
        return nullptr;
    const int index = tabs_->currentIndex();
    if (index <= 0 || index > static_cast<int>(scoreTabs_.size()))
        return song_;
    return scoreTabs_[static_cast<std::size_t>(index - 1)].editor.data();
}

bool ScoreTabs::onSongTab() const {
    return song_ && tabs_->currentIndex() <= 0;
}

bool ScoreTabs::anyScoreModified() const {
    return std::ranges::any_of(
        scoreTabs_, [](const ScoreTab& tab) { return tab.editor && tab.editor->isModified(); });
}

std::vector<SongEditor*> ScoreTabs::scoreEditors() const {
    std::vector<SongEditor*> editors;
    for (const ScoreTab& tab : scoreTabs_)
        if (tab.editor)
            editors.push_back(tab.editor.data());
    return editors;
}

SongEditor* ScoreTabs::scoreEditor(const std::string& name) const {
    const int tab = scoreTabIndex(name);
    return tab > 0 ? scoreTabs_[static_cast<std::size_t>(tab - 1)].editor.data() : nullptr;
}

std::vector<std::pair<std::string, std::string>> ScoreTabs::unsavedScores() const {
    std::vector<std::pair<std::string, std::string>> unsaved;
    for (const ScoreTab& tab : scoreTabs_) {
        if (tab.editor && (tab.editor->isModified() || tab.editor->isNew()))
            unsaved.emplace_back(tab.name, tab.editor->content());
    }
    return unsaved;
}

void ScoreTabs::songTextChanged() {
    scoreSyncTimer_->start(); // a \lilypondfile may have been typed
    updateScoreWidthBars();
    fretboardTimer_->start(); // lang or key may have changed
}

std::filesystem::path ScoreTabs::scorePath(const std::string& name) const {
    if (songbookRoot_.empty() || !validScoreName(name))
        return {};
    return zub::songbook::findScoreFile(songbookRoot_,
                                        song_ ? song_->path() : std::filesystem::path(), name);
}

std::filesystem::path ScoreTabs::newScorePath(const std::string& name) const {
    // Beside the song: in its own collection (songs/tinwhistle for a tin whistle song).
    const std::string collection =
        song_ ? zub::collectionOf(songbookRoot_, song_->path()).value_or("chords") : "chords";
    return songbookRoot_ / "songs" / collection / pathOfName(name);
}

int ScoreTabs::scoreTabIndex(const std::string& name) const {
    for (std::size_t i = 0; i < scoreTabs_.size(); ++i) {
        if (scoreTabs_[i].name == name)
            return static_cast<int>(i) + 1;
    }
    return -1;
}

std::vector<std::string> ScoreTabs::includedScores() const {
    std::vector<std::string> names;
    if (!song_)
        return names;
    for (std::string& name : zub::songbook::referencedFiles(song_->content())) {
        if (validScoreName(name) && std::ranges::find(names, name) == names.end())
            names.push_back(std::move(name));
    }
    return names;
}

std::vector<std::string> ScoreTabs::songScores() const {
    std::vector<std::string> names = includedScores();
    if (!song_ || songbookRoot_.empty())
        return names;
    const std::string inputName = hooks_.inputNameOf(song_); // "Artist/Title"
    const auto slash = inputName.rfind('/');
    if (slash == std::string::npos)
        return names;
    for (const auto& file : zub::songfiles::ownScores(songbookRoot_, song_->path())) {
        std::string name = inputName.substr(0, slash + 1) + toStdString(toQString(file.filename()));
        if (validScoreName(name) && std::ranges::find(names, name) == names.end())
            names.push_back(std::move(name));
    }
    return names;
}

void ScoreTabs::syncScoreTabs() {
    scoreSyncTimer_->stop();
    if (!song_)
        return;
    const auto scores = songScores();
    for (const std::string& name : scores) {
        if (scoreTabIndex(name) < 0)
            addScoreTab(name);
    }
    // A tab of a score that is no longer the song's stays while there is something in it worth
    // keeping.
    for (int index = static_cast<int>(scoreTabs_.size()); index >= 1; --index) {
        const ScoreTab& tab = scoreTabs_[static_cast<std::size_t>(index - 1)];
        if (std::ranges::find(scores, tab.name) != scores.end())
            continue;
        if (!tab.editor || (!tab.editor->isModified() && !tab.editor->isNew()))
            dropScoreTab(index);
    }
    updateCloseButtons();
    updateScoreWidthBars();
}

void ScoreTabs::addScoreTab(const std::string& name, SongEditor* editor) {
    auto* page = new QStackedWidget(tabs_);
    // Index 0: the notice of a missing (or unreadable) file. Index 1: the editor, with room
    // under it for the fretboard.
    auto* notice = new QWidget(page);
    auto* noticeLayout = new QVBoxLayout(notice);
    auto* noticeText = new QLabel(notice);
    noticeText->setObjectName(QStringLiteral("scoreNotice"));
    noticeText->setWordWrap(true);
    noticeText->setAlignment(Qt::AlignCenter);
    auto* create = new QPushButton(tr("Create It"), notice);
    create->setObjectName(QStringLiteral("scoreCreate"));
    noticeLayout->addStretch();
    noticeLayout->addWidget(noticeText);
    noticeLayout->addWidget(create, 0, Qt::AlignCenter);
    noticeLayout->addStretch();
    page->addWidget(notice);
    // The tab: the Width row (a fixed tool row) over a vertical splitter of the editor's pane
    // (editor, Selection row) and the input panel, which hides with the fretboard.
    auto* content = new QWidget(page);
    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setSpacing(0);
    auto* widthBar = new QWidget(content);
    widthBar->setObjectName(QStringLiteral("scoreWidthBar"));
    auto* widthLayout = new QHBoxLayout(widthBar);
    widthLayout->setContentsMargins(4, 2, 4, 2);
    auto* widthLabel = new QLabel(tr("Width in song:"), widthBar);
    widthLabel->setObjectName(QStringLiteral("scoreWidthLabel"));
    widthLayout->addWidget(widthLabel);
    auto* fullButton = new QRadioButton(tr("Full"), widthBar);
    fullButton->setObjectName(QStringLiteral("scoreWidthFull"));
    auto* narrowButton = new QRadioButton(tr("Narrow"), widthBar);
    narrowButton->setObjectName(QStringLiteral("scoreWidthNarrow"));
    fullButton->setToolTip(tr("The score spans the whole width of the page (\\lilypondfile)."));
    narrowButton->setToolTip(
        tr("On A4 the score is narrowed to 80 % of the width, so that it does not run into the "
           "song's details on the right (chord diagrams, tuning, tempo). On A5 it is full width "
           "anyway (\\narrowlilypondfile)."));
    widthLayout->addWidget(fullButton);
    widthLayout->addWidget(narrowButton);
    widthLayout->addStretch();
    contentLayout->addWidget(widthBar);
    auto* splitter = new QSplitter(Qt::Vertical, content);
    contentLayout->addWidget(splitter, 1);
    connect(fullButton, &QRadioButton::clicked, this, [this, name] { setScoreWidth(name, false); });
    connect(narrowButton, &QRadioButton::clicked, this,
            [this, name] { setScoreWidth(name, true); });

    // The editor's pane: the editor (added when it is loaded) and the Selection row under it.
    auto* editorPane = new QWidget(splitter);
    editorPane->setObjectName(QStringLiteral("scoreEditorPane"));
    auto* paneLayout = new QVBoxLayout(editorPane);
    paneLayout->setContentsMargins(0, 0, 0, 0);
    paneLayout->setSpacing(0);
    // Page 0 says what to do while nothing is selected; page 1 has the buttons (the row keeps
    // its height either way).
    auto* regionBar = new QStackedWidget(editorPane);
    regionBar->setObjectName(QStringLiteral("scoreRegionBar"));
    auto* hint = new QLabel(tr("Select notes in the preview"), regionBar);
    hint->setObjectName(QStringLiteral("scoreRegionHint"));
    hint->setEnabled(false); // grey
    hint->setContentsMargins(4, 2, 4, 2);
    regionBar->addWidget(hint);
    auto* regionButtons = new QWidget(regionBar);
    auto* regionLayout = new QHBoxLayout(regionButtons);
    regionLayout->setContentsMargins(4, 2, 4, 2);
    regionLayout->addWidget(new QLabel(tr("Selection:"), regionButtons));
    for (QAction* action : regionActions_) {
        auto* button = new QToolButton(regionButtons);
        button->setObjectName(QStringLiteral("scoreRegion") + action->objectName());
        button->setDefaultAction(action);
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        button->setAutoRaise(true);
        if (action->menu())
            button->setPopupMode(QToolButton::MenuButtonPopup);
        button->setVisible(action->isVisible());
        connect(action, &QAction::visibleChanged, button,
                [button, action] { button->setVisible(action->isVisible()); });
        regionLayout->addWidget(button);
    }
    regionLayout->addStretch();
    regionBar->addWidget(regionButtons);
    regionBar->setCurrentIndex(regionHasSelection() ? 1 : 0);
    paneLayout->addWidget(regionBar);
    splitter->addWidget(editorPane);
    splitter->setStretchFactor(0, 1);

    // Under the editor: the input panel {input bar, fretboard}, hidden with the fretboard.
    auto* inputPanel = new QWidget(splitter);
    inputPanel->setObjectName(QStringLiteral("scoreInputPanel"));
    auto* panelLayout = new QVBoxLayout(inputPanel);
    panelLayout->setContentsMargins(0, 0, 0, 0);
    panelLayout->setSpacing(0);
    auto* inputBar = new ScoreInputBar(inputPanel);
    inputBar->setObjectName(QStringLiteral("scoreInputBar"));
    auto* fretboard = new FretboardWidget(inputPanel);
    connect(fretboard, &FretboardWidget::inputKey, this, &ScoreTabs::inputKey);
    fretboard->setObjectName(QStringLiteral("scoreFretboard"));
    panelLayout->addWidget(inputBar);
    panelLayout->addWidget(fretboard);
    auto* drumKit = new DrumKitWidget(inputPanel);
    drumKit->setObjectName(QStringLiteral("scoreDrumKit"));
    drumKit->hide(); // until the cursor is in a drum staff (updateFretboard)
    connect(drumKit, &DrumKitWidget::inputKey, this, &ScoreTabs::inputKey);
    panelLayout->addWidget(drumKit);
    inputPanel->setVisible(fretboardAction_->isChecked());
    splitter->addWidget(inputPanel);
    splitter->setStretchFactor(1, 0); // the input panel keeps its height
    splitter->setCollapsible(1, false);
    // The switches for the panel and its sound sit in the width bar (the tab's tool row):
    // checkboxes, which read as on/off where a pressed button does not.
    auto* fretboardButton = checkBoxFor(fretboardAction_, widthBar);
    fretboardButton->setObjectName(QStringLiteral("scoreFretboardToggle"));
    widthLayout->addWidget(fretboardButton);
    auto* soundButton = checkBoxFor(soundAction_, widthBar);
    soundButton->setObjectName(QStringLiteral("scoreSoundToggle"));
    soundButton->setVisible(fretboardAction_->isChecked()); // it is about fret clicks
    widthLayout->addWidget(soundButton);
    connect(fretboard, &FretboardWidget::fretClicked, this,
            [this, fretboard](int string, int fret) { soundFret(fretboard, string, fret); });
    connect(drumKit, &DrumKitWidget::pieceClicked, this, &ScoreTabs::soundDrum);
    // Clear works anywhere on the tab while something is staged (Insert is the window's action).
    auto* clearAction = new QAction(tr("Clear Staged Notes"), page);
    clearAction->setObjectName(QStringLiteral("scoreClearStaged"));
    clearAction->setShortcut(QKeySequence(Qt::Key_Escape));
    clearAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    clearAction->setEnabled(false);
    page->addAction(clearAction);
    inputBar->setKeyHints(keyOf(insertStagedAction_), keyOf(clearAction));
    fretboard->setKeyHints(keyOf(insertStagedAction_), keyOf(clearAction));
    drumKit->setKeyHints(keyOf(insertStagedAction_), keyOf(clearAction));
    // Only the one that is shown has anything staged.
    const auto clearStaged = [fretboard, drumKit] {
        fretboard->clearStaged();
        drumKit->clearStaged();
    };
    connect(clearAction, &QAction::triggered, this, clearStaged);
    connect(inputBar, &ScoreInputBar::clearRequested, this, clearStaged);
    connect(fretboard, &FretboardWidget::insertRequested, this, &ScoreTabs::insertStagedNotes);
    connect(drumKit, &DrumKitWidget::insertRequested, this, &ScoreTabs::insertStagedNotes);
    connect(inputBar, &ScoreInputBar::insertRequested, this, &ScoreTabs::insertStagedNotes);
    connect(inputBar, &ScoreInputBar::tuningChoiceChanged, this, &ScoreTabs::instrumentChosen);
    const auto stagedChanged = [this, fretboard, drumKit, inputBar, clearAction] {
        const int count = static_cast<int>(fretboard->staged().size() + drumKit->staged().size());
        inputBar->setStagedCount(count);
        clearAction->setEnabled(count > 0);
        updateKeyActions();
    };
    connect(fretboard, &FretboardWidget::stagedChanged, this, stagedChanged);
    connect(drumKit, &DrumKitWidget::stagedChanged, this, stagedChanged);
    // The note keys on the preview, the fretboard or the drum kit keep the focus there.
    const auto keepsFocus = [this, fretboard, drumKit] {
        const QWidget* focus = QApplication::focusWidget();
        return focus &&
               (focus == fretboard || focus == drumKit || scorePreview_->isAncestorOf(focus));
    };
    connect(inputBar, &ScoreInputBar::restRequested, this, [this, keepsFocus] {
        if (SongEditor* current = currentEditor(); current && !onSongTab()) {
            const auto& tab = scoreTabs_[static_cast<std::size_t>(tabs_->currentIndex() - 1)];
            if (current->cursorInScoreComment()) {
                emit statusMessage(tr("The cursor is in a comment."), 5000);
                return;
            }
            current->insertScoreRest(toStdString(tab.inputBar->duration()));
            if (!keepsFocus())
                current->textEdit()->setFocus();
        }
    });
    connect(inputBar, &ScoreInputBar::barCheckRequested, this, [this, keepsFocus] {
        if (SongEditor* current = currentEditor(); current && !onSongTab()) {
            if (current->cursorInScoreComment()) {
                emit statusMessage(tr("The cursor is in a comment."), 5000);
                return;
            }
            current->insertScoreBarCheck();
            if (!keepsFocus())
                current->textEdit()->setFocus();
        }
    });
    page->addWidget(content);

    const QString fileName = toQString(std::filesystem::path(pathOfName(name)).filename());
    const int index = tabs_->addTab(page, fileName);
    scoreTabs_.push_back({name,
                          page,
                          nullptr,
                          inputBar,
                          fretboard,
                          inputPanel,
                          {},
                          editorPane,
                          regionBar,
                          soundButton,
                          drumKit});
    connect(create, &QPushButton::clicked, this, [this, name] { createMissingScore(name); });

    if (!editor) {
        if (const auto path = scorePath(name); !path.empty()) {
            editor = new SongEditor(path, repository_, nullptr, SongEditor::Kind::Score);
            if (auto loaded = editor->load(); !loaded) {
                delete editor;
                editor = nullptr;
                noticeText->setText(
                    tr("%1 cannot be opened: %2").arg(toQString(name), loaded.error()));
                create->hide();
            }
        } else {
            noticeText->setText(tr("%1 does not exist yet.").arg(toQString(name)));
            tabs_->setTabText(index, tr("%1 (missing)").arg(fileName));
        }
    }
    if (editor)
        attachScoreEditor(index, editor);
    updateScoreWidthBars();
}

void ScoreTabs::updateScoreWidthBars() {
    const bool enabled = song_ && !song_->textEdit()->isReadOnly();
    const std::string content = song_ ? song_->content() : std::string();
    const auto includes = includedScores();
    for (std::size_t i = 0; i < scoreTabs_.size(); ++i) {
        const ScoreTab& tab = scoreTabs_[i];
        const int index = static_cast<int>(i) + 1;
        auto* label = tab.page->findChild<QLabel*>(QStringLiteral("scoreWidthLabel"));
        auto* full = tab.page->findChild<QRadioButton*>(QStringLiteral("scoreWidthFull"));
        auto* narrow = tab.page->findChild<QRadioButton*>(QStringLiteral("scoreWidthNarrow"));
        if (!label || !full || !narrow)
            continue;
        // A score beside the song that it does not include: a grey tab, and why.
        const bool included = std::ranges::find(includes, tab.name) != includes.end();
        const bool fullScore = !included && zub::score::isFullScore(tab.name);
        const QString note =
            included    ? QString()
            : fullScore ? tr("All instruments of the whole song; not printed in its chord sheet")
                        : tr("The song has no \\lilypondfile{%1} line: this score is not printed.")
                              .arg(toQString(tab.name));
        tabs_->tabBar()->setTabTextColor(
            index,
            included || fullScore ? QColor() : tabs_->palette().color(QPalette::PlaceholderText));
        tabs_->setTabToolTip(index, note);
        label->setText(included    ? tr("Width in song:")
                       : fullScore ? tr("Full score")
                                   : tr("Not in the song"));
        label->setToolTip(note);
        full->setVisible(included);
        narrow->setVisible(included);
        const auto isNarrow = zub::songedit::scoreIsNarrow(content, tab.name);
        // Radio buttons in one parent are exclusive on their own.
        full->setChecked(isNarrow == false);
        narrow->setChecked(isNarrow == true);
        full->setEnabled(enabled && isNarrow.has_value());
        narrow->setEnabled(enabled && isNarrow.has_value());
    }
}

void ScoreTabs::setScoreWidth(const std::string& name, bool narrow) {
    if (song_)
        emit songTextReplaceRequested(zub::songedit::setScoreWidth(song_->content(), name, narrow));
    updateScoreWidthBars();
    emit songPdfRequested();
}

void ScoreTabs::attachScoreEditor(int tabIndex, SongEditor* editor) {
    ScoreTab& tab = scoreTabs_[static_cast<std::size_t>(tabIndex - 1)];
    auto* page = qobject_cast<QStackedWidget*>(tab.page);
    editor->setWindowTitle(toQString(editor->path().filename()));
    // In the editor's pane, above the Selection row.
    qobject_cast<QVBoxLayout*>(tab.editorPane->layout())->insertWidget(0, editor, 1);
    page->setCurrentIndex(1);
    tab.editor = editor;
    tab.fretboard->clearStaged(); // another file's score
    tab.drumKit->clearStaged();
    tabs_->setTabText(tabIndex, toQString(editor->path().filename()) +
                                    (editor->isModified() ? QStringLiteral("*") : QString()));

    connect(editor, &SongEditor::modificationChanged, this, [this, editor] {
        updateScoreTabTitle(editor);
        emit windowTitleChanged();
        emit actionsChanged();
    });
    connect(editor, &SongEditor::saved, this, [this] {
        updateCloseButtons(); // a new score that is saved now belongs to the song
        emit songPdfRequested();
    });
    updateCloseButtons();
    connect(editor, &SongEditor::reloadedFromDisk, this, [this, editor] {
        emit statusMessage(
            tr("%1 changed on disk and was reloaded.").arg(toQString(editor->path().filename())),
            5000);
        if (currentEditor() == editor)
            requestScorePreview();
        emit songPdfRequested();
    });
    QPlainTextEdit* edit = editor->textEdit();
    editor->setRegionMenuActions(regionActions_);
    connect(edit, &QPlainTextEdit::selectionChanged, this, [this, editor] {
        if (currentEditor() == editor) {
            updateRegionActions();
            highlightTimer_->start();
        }
    });
    connect(edit, &QPlainTextEdit::textChanged, this, [this, editor] {
        pdfStale_ = true;
        if (currentEditor() == editor) {
            scoreLinksFresh_ = false; // the note positions of the preview are of an older text
            endedAt_.reset();
            if (previousBarAction_->isEnabled())
                updateKeyActions(); // no bars until the next build
            if (following_)
                stopPlayback(); // an edit makes the timeline stale: stop, clear the marks
            scorePreview_->setHighlightedNotes({});
            scorePreview_->setSelectableNotes({});
            scorePreview_->setCaretNote({});
            scoreStops_.reset(); // the keys' stops and anchor were of the old text
            scoreAnchor_.reset();
            scorePreviewTimer_->start();
            fretboardTimer_->start();
        }
    });
    connect(edit, &QPlainTextEdit::cursorPositionChanged, this, [this, editor] {
        if (currentEditor() == editor) {
            fretboardTimer_->start();
            highlightTimer_->start(); // the score cursor follows the text cursor
        }
    });
    connect(edit, &QPlainTextEdit::undoAvailable, this, [this] { emit editStateChanged(); });
    connect(edit, &QPlainTextEdit::redoAvailable, this, [this] { emit editStateChanged(); });
    connect(edit, &QPlainTextEdit::copyAvailable, this, [this] { emit editStateChanged(); });
}

void ScoreTabs::updateScoreTabTitle(const SongEditor* editor) {
    for (std::size_t i = 0; i < scoreTabs_.size(); ++i) {
        if (scoreTabs_[i].editor == editor) {
            tabs_->setTabText(static_cast<int>(i) + 1,
                              toQString(editor->path().filename()) +
                                  (editor->isModified() ? QStringLiteral("*") : QString()));
        }
    }
}

void ScoreTabs::createMissingScore(const std::string& name) {
    const int index = scoreTabIndex(name);
    if (index < 0 || scoreTabs_[static_cast<std::size_t>(index - 1)].editor)
        return;
    auto* editor =
        new SongEditor(newScorePath(name), repository_, nullptr, SongEditor::Kind::Score);
    const auto skeleton = zub::score::newScore();
    editor->openNew(skeleton.text);
    editor->setCursorByteOffset(skeleton.cursor);
    attachScoreEditor(index, editor);
    tabs_->setCurrentIndex(index);
}

void ScoreTabs::dropScoreTab(int tabIndex) {
    if (tabIndex < 1 || tabIndex > static_cast<int>(scoreTabs_.size()))
        return;
    ScoreTab tab = scoreTabs_[static_cast<std::size_t>(tabIndex - 1)];
    if (tab.editor) {
        tab.editor->stopWatching();
        disconnect(tab.editor, nullptr, this, nullptr);
        disconnect(tab.editor->textEdit(), nullptr, this, nullptr);
        emit scoreForgotten(tab.editor->path());
    }
    {
        // The tab widget changes its current tab on removal; onTabChanged runs once, after.
        const QSignalBlocker blocker(tabs_);
        tabs_->removeTab(tabIndex);
        scoreTabs_.erase(scoreTabs_.begin() + (tabIndex - 1));
    }
    tab.page->hide();
    tab.page->deleteLater(); // the editor is its child
    onTabChanged();
    emit windowTitleChanged();
    emit actionsChanged();
}

void ScoreTabs::closeScoreTab(int tabIndex) {
    if (tabIndex < 1 || tabIndex > static_cast<int>(scoreTabs_.size()))
        return;
    // The question runs a nested event loop: tabs may be added or dropped meanwhile (syncing with
    // the song's references, a reload from disk), so keep the name, not the tab or its index.
    const std::string name = scoreTabs_[static_cast<std::size_t>(tabIndex - 1)].name;
    const QPointer<SongEditor> score = scoreTabs_[static_cast<std::size_t>(tabIndex - 1)].editor;
    if (score && !confirmCloseScore(name, score))
        return;
    tabIndex = scoreTabIndex(name);
    if (tabIndex < 1)
        return; // gone while the question was open
    // A score of the song has its tab: one that was saved from the question stays.
    const auto scores = songScores();
    const bool belongs = std::ranges::find(scores, name) != scores.end();
    if (belongs && score && !score->isNew()) {
        updateCloseButtons();
        return;
    }
    dropScoreTab(tabIndex);
    if (belongs)
        scoreSyncTimer_->start(); // its line could not be removed: shown as missing
    emit songPdfRequested();      // an unsaved score that was discarded must not stay in the PDF
}

// The song's scores (songScores) always have their tabs, so there is nothing to close. Only a tab
// that goes for good can be closed: a new score that was never saved (discarding it removes its
// line from the song), and one of another song that this one no longer includes.
void ScoreTabs::updateCloseButtons() {
    const auto scores = songScores();
    QTabBar* bar = tabs_->tabBar();
    const auto side = static_cast<QTabBar::ButtonPosition>(
        bar->style()->styleHint(QStyle::SH_TabBar_CloseButtonPosition, nullptr, bar));
    for (std::size_t i = 0; i < scoreTabs_.size(); ++i) {
        const ScoreTab& tab = scoreTabs_[i];
        const int index = static_cast<int>(i) + 1;
        const bool closable = tab.editor && (tab.editor->isNew() ||
                                             std::ranges::find(scores, tab.name) == scores.end());
        QWidget* button = bar->tabButton(index, side);
        if (closable == (button != nullptr))
            continue;
        if (!closable) {
            bar->setTabButton(index, side, nullptr);
            button->deleteLater();
            continue;
        }
        auto* close = new QToolButton(bar);
        close->setObjectName(QStringLiteral("scoreTabClose"));
        close->setIcon(QIcon::fromTheme(
            QStringLiteral("tab-close"),
            bar->style()->standardIcon(QStyle::SP_TitleBarCloseButton, nullptr, bar)));
        close->setAutoRaise(true);
        close->setFocusPolicy(Qt::NoFocus);
        close->setToolTip(tr("Close this score: it is not saved yet, or the song does not use it"));
        connect(close, &QToolButton::clicked, this,
                [this, name = tab.name] { closeScoreTab(scoreTabIndex(name)); });
        bar->setTabButton(index, side, close);
    }
}

void ScoreTabs::removeScoreTabs() {
    stopPlayback();
    scoreSyncTimer_->stop();
    scorePreviewTimer_->stop();
    scoreRunner_->cancel();
    scorePreview_->clear();
    pdfStale_ = false;
    {
        const QSignalBlocker blocker(tabs_);
        for (const ScoreTab& tab : scoreTabs_) {
            if (tab.editor) {
                tab.editor->stopWatching();
                disconnect(tab.editor, nullptr, this, nullptr);
                disconnect(tab.editor->textEdit(), nullptr, this, nullptr);
                emit scoreForgotten(tab.editor->path());
            }
            tab.page->hide();
            tab.page->deleteLater();
        }
        while (tabs_->count() > 1)
            tabs_->removeTab(1);
        scoreTabs_.clear();
        tabs_->setCurrentIndex(0);
    }
    previewStack_->setCurrentWidget(songPreview_);
}

void ScoreTabs::onTabChanged() {
    stopPlayback(); // another score or the song: the sound belongs to the score that was shown
    scoreMidi_.clear();
    const bool song = tabs_->currentIndex() <= 0;
    previewStack_->setCurrentWidget(song ? songPreview_ : scorePreview_);
    scorePreviewTimer_->stop();
    scoreLinksFresh_ = false;
    scorePreview_->setSelectableNotes({});
    scorePreview_->setCaretNote({});
    scoreStops_.reset(); // the keys' stops and anchor belong to the tab that was shown
    scoreAnchor_.reset();
    if (song) {
        scoreRunner_->cancel();
        if (pdfStale_ && song_)
            emit songPdfRequested();
    } else {
        scorePreview_->clear();
        requestScorePreview();
    }
    emit actionsChanged();
    updateFretboard();
    updateKeyActions();
    if (SongEditor* editor = currentEditor())
        editor->textEdit()->setFocus();
}

std::optional<zub::scoreregion::Range> ScoreTabs::singleSelectedEvent(SongEditor* editor) const {
    const auto selection = editor->selectedByteRange();
    if (!selection)
        return std::nullopt;
    std::optional<zub::scoreregion::Range> found;
    for (const auto& event : zub::scoreregion::musicEvents(editor->editorText())) {
        if (event.begin < selection->second && selection->first < event.end) {
            if (found)
                return std::nullopt;
            found = event;
        }
    }
    return found;
}

// The input panel's switch names what it shows.
void ScoreTabs::showInputName(bool drums) {
    fretboardAction_->setText(drums ? tr("Drum Kit") : tr("Fretboard"));
    fretboardAction_->setToolTip(
        (drums ? tr("Show the drum kit: click drums to stage them, Insert (%1) writes them as a "
                    "note or chord, Escape clears; double-click a drum inserts at once")
               : tr("Show the fretboard: click frets to stage notes (one per string), Insert (%1) "
                    "writes them as a note or chord, Escape clears; double-click a fret inserts "
                    "at once"))
            .arg(keyOf(insertStagedAction_)));
}

// Drums or a bass for a staff of something else (or the other way round) changes the staff: its
// notes would mean nothing there. Else the box forces what is shown, as long as it stays.
void ScoreTabs::instrumentChosen() {
    using Choice = ScoreInputBar::TuningChoice;
    SongEditor* editor = currentEditor();
    if (!editor || onSongTab() || tabs_->currentIndex() < 1)
        return;
    ScoreInputBar* inputBar =
        scoreTabs_[static_cast<std::size_t>(tabs_->currentIndex() - 1)].inputBar;
    const Choice choice = inputBar->tuningChoice();
    const std::string text = editor->editorText();
    const auto staff = zub::score::staffAt(text, editor->cursorByteOffset());
    // Drums and basses are staves of their own kind. A staff without a tab (notes only) takes any
    // fretboard.
    bool fits = true;
    bool wasDrums = false;
    if (staff) {
        const auto current = zub::score::staves(text)[*staff];
        wasDrums = current.drums();
        const bool wasBass = current.type == "TabStaff" &&
                             zub::fretboard::tuningAt(text, current.begin).tuning.isBass();
        fits = wasDrums == (choice == Choice::Drums) &&
               (current.type != "TabStaff" || wasBass == (choice == Choice::Bass));
    }
    if (choice == Choice::Automatic || fits || editor->textEdit()->isReadOnly()) {
        updateFretboard();
        return;
    }
    const auto kind = choice == Choice::Drums   ? zub::score::StaffKind::Drums
                      : choice == Choice::Bass  ? zub::score::StaffKind::Bass
                      : choice == Choice::Banjo ? zub::score::StaffKind::Banjo
                                                : zub::score::StaffKind::Guitar;
    inputBar->setAutomatic(); // it follows the new staff
    bool add = false;
    if (zub::score::staffHasMusic(text, *staff)) {
        QMessageBox box(QMessageBox::Question, tr("Change the Instrument"),
                        choice == Choice::Drums
                            ? tr("This staff has notes, and they cannot become drums.")
                        : wasDrums ? tr("This staff has drums, and they cannot become notes.")
                                   : tr("The notes of this staff are for the strings of another "
                                        "instrument."),
                        QMessageBox::Cancel, tabs_->window());
        box.setObjectName(QStringLiteral("changeStaffBox"));
        QPushButton* below = box.addButton(tr("Add a Staff Below"), QMessageBox::AcceptRole);
        QPushButton* replace = box.addButton(tr("Replace the Notes"), QMessageBox::DestructiveRole);
        box.setDefaultButton(below);
        const QPointer<SongEditor> guard(editor);
        box.exec();
        if (!guard || currentEditor() != editor || editor->editorText() != text)
            return; // gone or changed while the question was open
        if (box.clickedButton() != below && box.clickedButton() != replace) {
            updateFretboard();
            return;
        }
        add = box.clickedButton() == below;
    }
    const auto edit = add ? zub::score::addStaffBelow(text, *staff, kind)
                          : zub::score::changeStaff(text, *staff, kind);
    if (edit)
        editor->replaceScoreText(edit->text, edit->cursor, edit->cursor);
    updateFretboard();
}

void ScoreTabs::updateFretboard() {
    fretboardTimer_->stop();
    if (onSongTab() || !song_)
        return;
    const auto index = static_cast<std::size_t>(tabs_->currentIndex() - 1);
    if (index >= scoreTabs_.size())
        return;
    ScoreTab& tab = scoreTabs_[index];
    if (!tab.editor || !tab.fretboard)
        return;
    // The score's own text decides the tuning; the song's lang and key the note names.
    const std::string text = tab.editor->editorText();
    const std::size_t cursor = tab.editor->cursorByteOffset();
    // Automatic: the drum kit in a drum staff, else the tuning of the staff at the cursor; the
    // combo can force one.
    using Choice = ScoreInputBar::TuningChoice;
    const Choice choice = tab.inputBar->tuningChoice();
    const bool drums = choice == Choice::Drums ||
                       (choice == Choice::Automatic && zub::drums::drumsAt(text, cursor));
    const auto clearStaged = [&tab] {
        tab.fretboard->clearStaged();
        tab.drumKit->clearStaged();
    };
    if (drums == tab.drumKit->isHidden()) {
        clearStaged();
        tab.replaceTarget.reset();
        tab.fretboard->setVisible(!drums);
        tab.drumKit->setVisible(drums);
    }
    showInputName(drums);
    const auto meta = zub::parseSong(song_->content());
    const bool german = meta && zub::score::germanNames(meta->value("lang"));
    const bool flats = meta && zub::fretboard::prefersFlats(meta->value("key"));
    zub::fretboard::Tuning tuning;
    if (choice == Choice::Guitar)
        tuning = zub::fretboard::guitar();
    else if (choice == Choice::Bass)
        tuning = zub::fretboard::bass();
    else if (choice == Choice::Banjo)
        tuning = zub::fretboard::banjoOpenG();
    else
        tuning = zub::fretboard::tuningAt(text, cursor).tuning;
    if (!drums && tab.fretboard->tuning() != tuning)
        tab.replaceTarget.reset(); // a new tuning clears the staging
    tab.fretboard->setTuning(tuning);
    tab.fretboard->setNaming(german, flats);
    // Like a letter selected in a text: the rings show the one note or chord that is selected, and
    // its positions are staged so that they can be edited and replaced. A cursor between notes
    // shows nothing.
    const auto single = singleSelectedEvent(tab.editor);
    std::vector<zub::fretboard::Position> positions;
    std::vector<std::string_view> pieces;
    bool loaded = false; // the selection is something Insert can replace
    if (single && drums) {
        // In a bar of two voices: the drums of both at that moment, also none (a rest).
        if (auto moment = zub::drums::namesOfMoment(text, single->begin, single->end)) {
            pieces = std::move(*moment);
            loaded = true;
        } else {
            pieces = zub::drums::namesOfEvent(text, single->begin, single->end);
        }
    } else if (single) {
        positions =
            zub::fretboard::positionsOfEvent(text, single->begin, single->end, tuning, german);
    }
    loaded = loaded || !positions.empty() || !pieces.empty();
    tab.fretboard->setMarked(positions);
    tab.drumKit->setMarked(pieces);
    if (loaded) {
        if (tab.replaceTarget != single) {
            clearStaged();
            for (const auto& position : positions)
                tab.fretboard->stage(position.string, position.fret);
            tab.drumKit->setStaged(pieces);
            tab.replaceTarget = single;
        }
    } else if (tab.replaceTarget) { // moved off the event the staging came from
        clearStaged();
        tab.replaceTarget.reset();
    }
    tab.inputBar->setReplaceMode(tab.replaceTarget.has_value());
    tab.inputBar->setDuration(toQString(tab.editor->effectiveDurationAtCursor()));
}

// What is staged on the tab's fretboard or drum kit as a note or a chord; empty for nothing.
std::string ScoreTabs::stagedToken(const ScoreTab& tab) const {
    if (!tab.drumKit->staged().empty())
        return zub::drums::token(tab.drumKit->staged());
    // From the lowest string (the highest number) to string 1, like the real scores.
    const FretboardWidget& fretboard = *tab.fretboard;
    auto positions = fretboard.staged();
    std::ranges::sort(positions, std::greater<>{}, &zub::fretboard::Position::string);
    std::string token;
    for (const auto& position : positions) {
        if (!token.empty())
            token += ' ';
        token += zub::fretboard::noteToken(fretboard.midiAt(position.string, position.fret),
                                           position.string, fretboard.german(), fretboard.flats());
    }
    return positions.size() > 1 ? "<" + token + ">" : token;
}

void ScoreTabs::insertStagedNotes() {
    SongEditor* editor = currentEditor();
    if (!editor || onSongTab())
        return;
    ScoreTab& tab = scoreTabs_[static_cast<std::size_t>(tabs_->currentIndex() - 1)];
    const std::string token = stagedToken(tab);
    if (token.empty())
        return;
    const auto target = tab.replaceTarget;
    const bool replacing = target && singleSelectedEvent(editor) == target;
    if (!replacing && editor->cursorInScoreComment()) {
        emit statusMessage(tr("The cursor is in a comment."), 5000);
        return;
    }
    if (replacing) {
        // Drums in a bar of two voices: each goes into its own voice at that moment.
        if (const auto& names = tab.drumKit->staged(); !names.empty()) {
            const auto edit = zub::drums::setMoment(editor->editorText(), target->begin,
                                                    target->end, names, drumVoiceRule());
            if (edit) {
                if (!editor->replaceScoreText(edit->text, edit->selection.begin,
                                              edit->selection.end))
                    return;
                tab.replaceTarget = edit->selection;
                editor->textEdit()->setFocus();
                updateFretboard();
                return;
            }
        }
        // Only the notes change; the length, ties and articulations of the event stay.
        const auto replacement =
            zub::fretboard::replacePitches(editor->editorText(), target->begin, target->end, token);
        if (!replacement) {
            emit statusMessage(tr("The selected note cannot be replaced."), 5000);
            return;
        }
        const std::size_t newEnd =
            target->end + replacement->text.size() - (replacement->end - replacement->begin);
        if (!editor->replaceScoreRange(replacement->begin, replacement->end, replacement->text,
                                       target->begin, newEnd))
            return;
        tab.replaceTarget = zub::scoreregion::Range{target->begin, newEnd};
        editor->textEdit()->setFocus();
        updateFretboard();
        return;
    }
    editor->insertScoreNote(token, toStdString(tab.inputBar->duration()));
    tab.fretboard->clearStaged();
    tab.drumKit->clearStaged();
    editor->textEdit()->setFocus();
    updateFretboard(); // now: the next input must see the new cursor and text
}

void ScoreTabs::requestScorePreview(bool userAsked) {
    scorePreviewTimer_->stop();
    SongEditor* editor = currentEditor();
    if (!editor || onSongTab() || songbookRoot_.empty()) {
        scoreRunner_->cancel();
        scorePreview_->clear();
        forgetScoreMidi();
        return;
    }
    const std::string name = scoreTabs_[static_cast<std::size_t>(tabs_->currentIndex() - 1)].name;
    std::string content = editor->content();
    showStaves(editor, name);

    // lilypond runs Scheme: a score is code, like a song.
    QString list;
    if (!hooks_.approveScoreRisks(editor->path(), zub::safety::lilypondRisks(content), userAsked,
                                  &list)) {
        scoreRunner_->cancel();
        forgetScoreMidi();
        scorePreview_->showBlocked(
            tr("Not built automatically: the score uses %1, which scores normally don't. "
               "Building runs it with full access to your files. Check the score, then "
               "press Rebuild to build it anyway.")
                .arg(list));
        return;
    }

    zub::score::Request request;
    request.songbookRoot = songbookRoot_;
    request.workDir = scoreWorkDir_;
    request.inputName = name;
    request.content = std::move(content);
    // The note names follow the song's language, like the songbook's LaTeX does.
    if (const auto meta = zub::parseSong(song_->content()))
        request.germanNames = zub::score::germanNames(meta->value("lang"));
    request.includeDir = packageDir_ / "lilypond";
    // The build also writes the score's MIDI file, for Play.
    zub::score::MidiOptions midi;
    midi.factor = scorePreview_->tempoFactor();
    midi.instrument = zub::score::midiInstrument(request.content);
    {
        // A staff left on Automatic whose file sets the distorted guitar plays this app's amp
        // sound (the file's name for it, zub::midi::ampFileName), like choosing it; one whose
        // file marks the steel guitar as the 12-string (its comment) plays the 12-string.
        const auto fileStaves = zub::score::staves(request.content);
        const QStringList choices = scorePreview_->staffChoices();
        for (qsizetype i = 0; i < choices.size(); ++i) {
            const auto index = static_cast<std::size_t>(i);
            const bool fileAmp =
                index < fileStaves.size() && fileStaves[index].instrument == zub::midi::ampFileName;
            const bool fileTwelve = index < fileStaves.size() && fileStaves[index].twelveString;
            midi.staffInstruments.push_back(
                choices[i] != QStringLiteral("auto") ? toStdString(choices[i])
                : fileAmp                            ? std::string("amp")
                : fileTwelve                         ? std::string("twelve")
                                                     : std::string("auto"));
        }
    }
    midi.chordInstrument = toStdString(scorePreview_->chordChoice());
    midi.melodyInstrument = toStdString(scorePreview_->melodyChoice());
    if (const auto meta = zub::parseSong(song_->content())) {
        midi.tempo = zub::score::songTempo(meta->value("tem"));
        midi.transpose = zub::score::songCapo(meta->value("cap")); // sounds as with the capo on
    }
    request.midi = std::move(midi);
    scoreRunner_->request(std::move(request));
}

// The staves of the score in the editor for the toolbar's instrument choices, with the session's
// choices of this score (cut or padded to the staves that are there now).
void ScoreTabs::showStaves(SongEditor* editor, const std::string& name) {
    const std::string text = editor->editorText();
    QList<ScorePreviewPane::StaffInfo> infos;
    int number = 0;
    for (const zub::score::Staff& staff : zub::score::staves(text)) {
        ++number;
        ScorePreviewPane::StaffInfo info;
        const bool tab = staff.type == "TabStaff";
        if (!staff.name.empty())
            info.label = toQString(staff.name);
        else if (tab && staff.tuning.find("banjo") != std::string::npos)
            info.label = tr("Staff %1 (banjo tab)").arg(number);
        else if (const auto tuning = zub::fretboard::namedTuning(staff.tuning);
                 tab && tuning && tuning->isBass())
            info.label = tr("Staff %1 (bass tab)").arg(number);
        else if (staff.drums())
            info.label = tr("Staff %1 (drums)").arg(number);
        else if (tab)
            info.label = tr("Staff %1 (tab)").arg(number);
        else
            info.label = tr("Staff %1").arg(number);
        info.drums = staff.drums();
        info.fileInstrument =
            staff.twelveString ? tr("12-string guitar") : toQString(staff.instrument);
        infos.append(info);
    }
    QStringList choices = staffChoices_[name];
    while (choices.size() < infos.size())
        choices.append(QStringLiteral("auto"));
    while (choices.size() > infos.size())
        choices.removeLast();
    staffChoices_[name] = choices;
    const auto chordChoice = chordChoices_.find(name);
    const auto melodyChoice = melodyChoices_.find(name);
    scorePreview_->setStaves(
        infos, choices, zub::score::hasChordNames(text),
        chordChoice != chordChoices_.end() ? chordChoice->second : QStringLiteral("silent"),
        zub::score::hasHiddenMelody(text),
        melodyChoice != melodyChoices_.end() ? melodyChoice->second : QStringLiteral("voice"));
}

// "Save to file" of a staff: writes the chosen General MIDI instrument into the score as one edit.
void ScoreTabs::saveStaffInstrument(int staff, const QString& gmName, bool twelveString) {
    SongEditor* editor = currentEditor();
    if (!editor || onSongTab() || staff < 0)
        return;
    const auto change = zub::score::saveStaffInstrument(
        editor->editorText(), static_cast<std::size_t>(staff), toStdString(gmName), twelveString);
    if (!change || !editor->replaceScoreText(change->text)) {
        emit statusMessage(
            tr("The instrument cannot be written into this score (read-only, or the staff's music "
               "is a bare variable)."),
            6000);
        return;
    }
    // The file says it now: back to "as the file" for this staff.
    const std::string name = scoreTabs_[static_cast<std::size_t>(tabs_->currentIndex() - 1)].name;
    QStringList& choices = staffChoices_[name];
    if (staff < choices.size())
        choices[staff] = QStringLiteral("auto");
    showStaves(editor, name);
    emit statusMessage(tr("Instrument written into the score; save the file to keep it."), 6000);
}

void ScoreTabs::updateSoundAvailability() {
    const SoundTools tools = findSoundTools();
    QString reason = tools.missingHint();
    if (reason.isEmpty() && scoreMidi_.empty())
        reason = tr("The score has no MIDI file yet: it is being built, or the build failed.");
    scorePreview_->setPlaybackAvailable(reason.isEmpty(), reason);
    if (soundAction_) {
        soundAction_->setEnabled(tools.available());
        soundAction_->setToolTip(tools.available()
                                     ? tr("Play the note when a fret or a drum is clicked")
                                     : tools.missingHint());
    }
}

// The MIDI file of an earlier build must not be played when no build of the shown score follows.
void ScoreTabs::forgetScoreMidi() {
    stopPlayback();
    scoreMidi_.clear();
    updateSoundAvailability();
}

void ScoreTabs::stopPlayback() {
    loopSelection_.reset();
    playbackRunner_->cancel();
    scorePlayer_->stop();
    stopFollowing();
    scorePreview_->setPlayState(ScorePreviewPane::PlayState::Idle);
    scorePreview_->showPlaybackMessage({}, false);
}

// Plays the MIDI file of the latest successful preview build: that build was approved (the
// preview's gate), and playing runs only fluidsynth.
void ScoreTabs::playScore() {
    if (scoreMidi_.empty() || onSongTab())
        return;
    rememberPlayStart();
    startPlayback();
}

// Where Play starts (the caret's note); with Repeat and a selection, the selection's music is
// what loops: from its first note to the end of its last, in that pass (the notes of the
// selection that follow each other without a gap).
void ScoreTabs::rememberPlayStart() {
    playFrom_ = startSeconds();
    barCaret_.reset();
    loopSelection_.reset();
    SongEditor* editor = currentEditor();
    const auto selection = editor && !onSongTab() ? editor->selectedByteRange() : std::nullopt;
    if (!selection || !playFrom_ || !repeatAction_->isChecked())
        return;
    bool any = false;
    double end = *playFrom_;
    // Rests are part of it: their silence is played.
    std::vector<zub::scoretiming::Sound> music = timeline_.rests;
    std::ranges::copy_if(timeline_.sounds, std::back_inserter(music), [](const auto& sound) {
        return sound.kind == zub::scoretiming::Kind::Note;
    });
    std::ranges::stable_sort(music, {}, &zub::scoretiming::Sound::start);
    for (const auto& sound : music) {
        if (sound.range.begin < selection->first || sound.range.end > selection->second ||
            sound.start < *playFrom_ - 1e-6)
            continue;
        if (any && sound.start > end + 1e-6)
            break; // a later pass of the same notes
        end = std::max(end, sound.end);
        any = true;
    }
    if (any) {
        loopSelection_ = selection;
        loopStart_ = *playFrom_;
        loopEnd_ = end;
    }
}

void ScoreTabs::startPlayback() {
    if (scoreMidi_.empty() || onSongTab())
        return;
    const SoundTools tools = findSoundTools();
    if (!tools.available()) {
        updateSoundAvailability();
        return;
    }
    PlaybackRequest request;
    request.midiFile = scoreMidi_;
    request.fluidsynth = tools.fluidsynth;
    request.soundfont = tools.soundfont;
    request.cacheDir = playbackCacheDir_;
    request.amp = scoreAmp_;
    request.ampMidiFile = scoreAmpMidi_;
    stopFollowing();
    scorePlayer_->stop();
    playbackRunner_->request(std::move(request));
}

void ScoreTabs::showPlaybackResult(const PlaybackResult& result) {
    if (onSongTab() || !currentEditor())
        return;
    if (!result.success) {
        scorePreview_->setPlayState(ScorePreviewPane::PlayState::Idle);
        scorePreview_->showPlaybackMessage(result.message, true);
        return;
    }
    scorePreview_->setPlayState(ScorePreviewPane::PlayState::Playing);
    scorePreview_->showPlaybackMessage(tr("Playing"), false);
    playingWav_ = result.wav;
    endedAt_.reset();
    seekMs_ = -1;
    scorePlayer_->play(result.wav, std::llround(playFrom_.value_or(0.0) * 1000.0));
    startFollowing();
}

// The timeline of the latest build: the playback score's note list (when each note sounds and
// where it is written), mapped onto the music events of the editor's text and the MIDI file's
// tempo map. Without one Play starts at the beginning and the cursor stays where it is.
void ScoreTabs::buildTimeline(const ScoreResult& result) {
    timeline_ = {};
    barCaret_.reset();
    SongEditor* editor = currentEditor();
    if (!scoreLinksFresh_ || !editor || result.notes.empty() || result.midi.empty())
        return;
    const auto notes = zub::readTextFile(result.notes);
    const auto copy = zub::readTextFile(result.scoreCopy);
    const auto midi = zub::readTextFile(result.midi);
    if (!notes || !copy || !midi)
        return;
    const std::string text = editor->editorText();
    const zub::scoretiming::Source source{
        *notes, *midi, *copy, text, result.scoreCopy, result.generatedFromLine};
    auto built = zub::scoretiming::buildTimeline(source);
    if (built) {
        timeline_ = std::move(*built);
        timelineText_ = text; // for the sounding texts' widths
        showMismatch(source);
    }
}

void ScoreTabs::showMismatch(const zub::scoretiming::Source& source) {
    using What = zub::scoretiming::PartMismatch::What;
    const auto mismatch = zub::scoretiming::partMismatch(source);
    if (!mismatch)
        return;
    const auto part = [](char type, int staff) {
        return type == 'C'   ? tr("the chord names")
               : type == 'D' ? tr("the drums")
                             : tr("staff %1").arg(staff);
    };
    const auto number = [](double bars) {
        return QLocale().toString(std::round(bars * 100) / 100, 'g', 6);
    };
    QString text;
    std::size_t where = mismatch->where.begin;
    if (mismatch->what == What::Repeats) {
        text = tr("From bar %1 on, %2 and %3 do not fit together on paper: they repeat different "
                  "bars, or a repeated bar has a wrong length. Repeats (volta) must be around the "
                  "same bars in every part.")
                   .arg(mismatch->bar)
                   .arg(part(mismatch->typeA, mismatch->staffA),
                        part(mismatch->typeB, mismatch->staffB));
        // A note written in the \score itself: the first one of that bar.
        const auto bar = static_cast<std::size_t>(std::max(1, mismatch->bar)) - 1;
        if (mismatch->where == zub::scoreregion::Range{} && bar < timeline_.bars.size()) {
            const auto cue = std::ranges::find_if(timeline_.cues, [&](const auto& c) {
                return c.seconds >= timeline_.bars[bar] - 1e-6;
            });
            if (cue != timeline_.cues.end())
                where = cue->event.begin;
        }
    } else {
        const QString lengths = QStringLiteral("%1 %2, %3 %4")
                                    .arg(toQString(mismatch->nameA), number(mismatch->barsA),
                                         toQString(mismatch->nameB), number(mismatch->barsB));
        text = mismatch->what == What::Played
                   ? tr("These sections are not equally long (in bars, as played): %1. The parts "
                        "play apart from there on.")
                         .arg(lengths)
                   : tr("These sections are not equally long on paper (in printed bars): %1. "
                        "Repeats (volta) must be around the same bars in every part.")
                         .arg(lengths);
    }
    // 1-based line and 0-based column in code points, like LilyPond's messages.
    const std::string_view before = source.original.substr(0, where);
    const auto lineBegin =
        before.rfind('\n') == std::string_view::npos ? 0 : before.rfind('\n') + 1;
    const int line = static_cast<int>(std::ranges::count(before, '\n')) + 1;
    const auto column = std::ranges::count_if(before.substr(lineBegin), [](char c) {
        return (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    });
    scorePreview_->showNotice(text, line, static_cast<int>(column));
}

// Where Play starts: the cursor's note (the start of a selection), its first pass if it is
// repeated; the beginning without a timeline (the text changed since the build) or when the cursor
// is before the music.
std::optional<double> ScoreTabs::startSeconds() const {
    SongEditor* editor = currentEditor();
    if (!editor || onSongTab() || !scoreLinksFresh_ || timeline_.empty())
        return std::nullopt;
    const auto selection = editor->selectedByteRange();
    const std::size_t caret = selection ? selection->first : editor->cursorByteOffset();
    if (!selection && endedAt_ == caret)
        return 0.0; // the caret is where the end of the playback left it: again from the start
    if (!selection && barCaret_ && barCaret_->first == caret)
        return barCaret_->second; // Previous/Next Bar put it there: that bar, in that pass
    return zub::scoretiming::startSeconds(timeline_, caret, copyAt(caret));
}

void ScoreTabs::startFollowing() {
    followOffset_.reset();
    following_ = scoreLinksFresh_ && !timeline_.empty();
    if (following_)
        followTimer_->start();
}

void ScoreTabs::stopFollowing() {
    following_ = false;
    seekMs_ = -1;
    shownBar_.reset();
    followTimer_->stop();
    scorePreview_->setSoundingNotes({});
    if (markedEditor_)
        markedEditor_->setPlaybackMarks({});
    markedEditor_.clear();
    markedRanges_.clear();
}

void ScoreTabs::followTick() {
    const qint64 position = scorePlayer_->positionMs();
    // Just after a seek the player may still report the old position (or 0): wait for it.
    if (seekMs_ >= 0) {
        // The player reports the new position (also after a seek backwards), or it took too long.
        if (std::abs(position - seekMs_) < 150 ||
            (seekGuard_.isValid() && seekGuard_.elapsed() > 500))
            seekMs_ = -1;
        else
            return;
    }
    if (position >= 0)
        followAt(static_cast<double>(position) / 1000.0);
}

// The cursor goes right behind the note that began last at `seconds` (a plain cursor: the preview's
// caret line stands behind that note, the orange boxes and the editor's marks show what sounds).
// Cue, cursor, marks and boxes all come from this one time. Following ends when the text changed
// (then the playback stops too: the timeline is stale). When the user moved the cursor or selected
// (a click in the preview or the editor, a key in the preview) the playback restarts from there,
// like Play at that caret (a selection: at its first note), and the following goes on.
void ScoreTabs::followAt(double seconds) {
    SongEditor* editor = currentEditor();
    if (!following_)
        return;
    if (!editor || onSongTab() || !scoreLinksFresh_) {
        stopFollowing();
        return;
    }
    // The user moved the caret or selected (with a looping selection: changed it). Repeat then
    // loops the whole score.
    const bool moved = loopSelection_
                           ? editor->selectedByteRange() != loopSelection_
                           : followOffset_ && (editor->selectedByteRange() ||
                                               editor->cursorByteOffset() != followOffset_ ||
                                               copyAt(*followOffset_) != followCopy_);
    if (moved) {
        followOffset_.reset();
        loopSelection_.reset();
        if (const auto start = startSeconds(); start && !playingWav_.empty()) {
            playFrom_ = start;
            scorePlayer_->play(playingWav_, std::llround(*start * 1000.0));
            seekMs_ = std::llround(*start * 1000.0);
            seekGuard_.start();
            seconds = *start;
        }
    }
    // The music is over: the soundfont's release would go on for seconds more in the audio.
    // Repeat goes back instead: to the selection's first note, or to the start.
    const auto end = loopSelection_ && repeatAction_->isChecked()
                         ? std::optional<double>(loopEnd_)
                         : zub::scoretiming::musicEnd(timeline_);
    if (end && repeatAction_->isChecked() && seconds >= *end) {
        seekTo(loopSelection_ ? loopStart_ : 0.0);
        return;
    }
    if (end && seconds >= *end + ringOut) {
        scorePlayer_->stop();
        playbackEnded();
        return;
    }
    followSeconds_ = seconds;
    showSounding(seconds);
    // Where the music is, in bars (musicians count bars, not seconds).
    if (!timeline_.bars.empty()) {
        const std::size_t bar = zub::scoretiming::barAt(timeline_, seconds);
        if (shownBar_ != bar) {
            shownBar_ = bar;
            scorePreview_->showPlaybackMessage(
                tr("Bar %1 of %2").arg(bar + 1).arg(timeline_.bars.size()), false);
        }
    }
    // A looping selection stays: the boxes show where the music is.
    if (loopSelection_)
        return;
    const auto* cue = zub::scoretiming::cueAt(timeline_, seconds);
    // Of the events that begin together (the latest in the text first) the caret goes behind the
    // last one the preview shows: a hidden melody's voice has no note there.
    if (cue && !eventLink_.empty()) {
        const auto shown = [this](const zub::scoretiming::Cue& c) {
            const auto event = zub::scoreregion::eventAt(scoreEvents_, c.event.begin);
            return event && eventLink_.contains(*event);
        };
        const auto first = static_cast<std::size_t>(cue - timeline_.cues.data());
        for (std::size_t i = first + 1; i-- > 0;) {
            const auto& c = timeline_.cues[i];
            if (std::abs(c.seconds - cue->seconds) >= 1e-6)
                break;
            if (shown(c)) {
                cue = &c;
                break;
            }
        }
    }
    if (!cue || (followOffset_ == cue->event.end && followCopy_ == cue->copy))
        return;
    scoreAnchor_ = cue->event.end;
    scoreStops_.reset();
    editor->selectByteRange(cue->event.end, cue->event.end, false); // a cursor; keeps it in view
    followOffset_ = editor->cursorByteOffset();
    followCopy_ = cue->copy;
    caretCopy_ = std::pair(*followOffset_, followCopy_);
    updateScoreHighlights(); // now, not on the highlight timer: the caret line and the boxes agree
}

// Play from Start: from 0, also while playing (or preparing: the audio starts at 0 then).
void ScoreTabs::playFromStart() {
    if (onSongTab() || !scorePreview_->playEnabled())
        return;
    barCaret_.reset();
    loopSelection_.reset();
    if (scorePlayer_->isPlaying() && !playingWav_.empty()) {
        seekTo(0.0);
        return;
    }
    playFrom_ = 0.0;
    if (!playbackRunner_->isRunning())
        startPlayback();
}

// Previous Bar / Next Bar: while playing the music jumps there; idle the caret goes before the
// bar's first note, and Play starts at that bar (in that pass, should it be repeated).
void ScoreTabs::stepBar(bool forward) {
    SongEditor* editor = currentEditor();
    if (!editor || onSongTab() || !scoreLinksFresh_ || timeline_.bars.empty())
        return;
    const bool playing = following_; // also right after a seek, while the player loads
    const double now = playing ? followSeconds_ : startSeconds().value_or(0.0);
    const auto target = forward ? zub::scoretiming::nextBar(timeline_, now)
                                : zub::scoretiming::previousBar(timeline_, now);
    if (!target)
        return;
    if (playing) {
        loopSelection_.reset();
        seekTo(*target);
        return;
    }
    // The first note at or after the bar's start (cues are in time, then text order).
    const auto first = std::ranges::find_if(
        timeline_.cues, [&](const auto& cue) { return cue.seconds >= *target - 1e-6; });
    if (first == timeline_.cues.end())
        return;
    editor->selectByteRange(first->event.begin, first->event.begin, false);
    barCaret_ = std::pair(editor->cursorByteOffset(), *target);
    caretCopy_ = std::pair(editor->cursorByteOffset(), first->copy);
    endedAt_.reset();
    updateScoreHighlights();
}

// While playing: the player and the cursor go to `seconds` at once (the player reports its new
// position a moment later; followTick waits for it).
void ScoreTabs::seekTo(double seconds) {
    if (playingWav_.empty())
        return;
    const qint64 ms = std::llround(seconds * 1000.0);
    scorePlayer_->play(playingWav_, ms);
    seekMs_ = ms;
    seekGuard_.start();
    playFrom_ = seconds;
    endedAt_.reset();
    followOffset_.reset();
    followAt(seconds);
}

// Played to the end (of the music, or of the audio when there is no timeline): the caret stays
// behind the last note, and Play from there (the caret unmoved) plays the whole score again.
void ScoreTabs::playbackEnded() {
    loopSelection_.reset();
    SongEditor* editor = currentEditor();
    if (following_ && editor && !onSongTab() && !editor->selectedByteRange())
        endedAt_ = editor->cursorByteOffset();
    else
        endedAt_.reset();
    stopFollowing();
    scorePreview_->setPlayState(ScorePreviewPane::PlayState::Idle);
    scorePreview_->showPlaybackMessage({}, false);
}

// Everything that sounds at `seconds` in all parts (the staves' notes, chord names, the melody,
// lyric syllables): marked in the editor's text, and boxed in the preview on its links inside those
// texts (links that do not exist are skipped).
void ScoreTabs::showSounding(double seconds) {
    QList<ScorePreviewPane::SoundingNote> notes;
    QList<ScorePreviewPane::SoundingText> texts;
    std::vector<std::pair<std::size_t, std::size_t>> ranges;
    for (const auto& sound : zub::scoretiming::soundingAt(timeline_, seconds)) {
        ranges.emplace_back(sound.range.begin, sound.range.end);
        auto link =
            std::ranges::lower_bound(linkOffsets_, sound.range.begin, {}, &LinkOffset::offset);
        for (; link != linkOffsets_.end() && link->offset < sound.range.end; ++link) {
            if (sound.kind == zub::scoretiming::Kind::Note ||
                sound.kind == zub::scoretiming::Kind::Melody) {
                // The notes only: a slur's or tie's link would box the arc above the staff.
                if (link->head)
                    notes.append({link->position, sound.copy});
            } else
                texts.append(
                    {link->position,
                     static_cast<int>(QString::fromUtf8(timelineText_.data() + sound.range.begin,
                                                        static_cast<qsizetype>(sound.range.end -
                                                                               sound.range.begin))
                                          .size()),
                     sound.copy});
        }
    }
    scorePreview_->setSoundingNotes(notes, texts);
    // Every 30 ms tick: the editor only when the sounding parts changed (it converts the text).
    if (SongEditor* editor = currentEditor();
        editor && (editor != markedEditor_ || ranges != markedRanges_)) {
        editor->setPlaybackMarks(ranges);
        markedEditor_ = editor;
        markedRanges_ = ranges;
    }
}

void ScoreTabs::soundDrum(int key) {
    if (soundAction_->isChecked() && soundAction_->isEnabled())
        noteSounds_->playDrum(findSoundTools(), key);
}

void ScoreTabs::soundFret(FretboardWidget* fretboard, int string, int fret) {
    if (!soundAction_->isChecked() || !soundAction_->isEnabled())
        return;
    const SoundTools tools = findSoundTools();
    const bool banjo = fretboard->tuning().shortString != 0;
    const bool bass = fretboard->tuning().isBass();
    // Frets count from the capo, like the tablature: the note sounds as with the capo on. A bass
    // has none.
    int capo = 0;
    if (song_ && !bass)
        if (const auto meta = zub::parseSong(song_->content()))
            capo = zub::score::songCapo(meta->value("cap"));
    // The chosen instrument; "automatic" is the banjo or the bass for their fretboards, else the
    // steel guitar.
    int program = banjo  ? zub::midi::programBanjo
                  : bass ? zub::midi::findInstrument("bass")->program
                         : zub::midi::programSteelGuitar;
    bool amp = false;
    // The staff the cursor is in (else the first tab staff, else the first): its choice, else the
    // instrument the file sets for it.
    if (SongEditor* scoreEditor = currentEditor(); scoreEditor && !onSongTab()) {
        const auto staves = zub::score::staves(scoreEditor->editorText());
        std::size_t at = staves.size();
        const std::size_t cursor = scoreEditor->cursorByteOffset();
        for (std::size_t i = 0; i < staves.size() && at == staves.size(); ++i)
            if (staves[i].begin <= cursor && cursor < staves[i].end)
                at = i;
        for (std::size_t i = 0; i < staves.size() && at == staves.size(); ++i)
            if (staves[i].type == "TabStaff")
                at = i;
        if (at == staves.size() && !staves.empty())
            at = 0;
        if (at < staves.size()) {
            const QStringList choices = scorePreview_->staffChoices();
            const auto* chosen =
                at < static_cast<std::size_t>(choices.size())
                    ? zub::midi::findInstrument(toStdString(choices[static_cast<qsizetype>(at)]))
                    : nullptr;
            if (!chosen)
                chosen = staves[at].twelveString
                             ? zub::midi::findInstrument("twelve")
                             : zub::midi::findInstrumentByName(staves[at].instrument);
            if (chosen) {
                program = chosen->program;
                amp = chosen->amp;
            }
        }
    }
    noteSounds_->play(tools, program, fretboard->midiAt(string, fret) + capo, amp);
}

void ScoreTabs::showScoreResult(const ScoreResult& result) {
    // Only the score that is shown: the user may have moved on while it was built.
    if (onSongTab() || !currentEditor())
        return;
    if (scoreTabs_[static_cast<std::size_t>(tabs_->currentIndex() - 1)].name != result.inputName)
        return;
    scorePreview_->showResult(result);
    scoreMidi_ = result.midi;
    scoreAmp_ = result.amp; // of the build the MIDI file belongs to
    scoreAmpMidi_ = result.ampMidi;
    updateSoundAvailability();
    scoreLinksFresh_ = result.success && !scorePreviewTimer_->isActive();
    buildTimeline(result);
    indexScoreEvents();
    updateScoreHighlights();
    updateKeyActions(); // Previous/Next Bar need this timeline
}

// The music events of the score text the preview was built from, and which links of the preview
// belong to which event. Only links into music events are selectable: chord names, lyrics, marks
// and the definition of a variable (every use of it links there) are not.
void ScoreTabs::indexScoreEvents() {
    scoreEvents_.clear();
    linkEvent_.clear();
    eventLink_.clear();
    linkOffsets_.clear();
    scoreAnchor_.reset();
    SongEditor* editor = currentEditor();
    QList<QPoint> selectable;
    if (scoreLinksFresh_ && editor && !onSongTab()) {
        const std::string text = editor->editorText();
        scoreEvents_ = zub::scoreregion::musicEvents(text);
        std::set<std::size_t> headLinked; // events whose link in eventLink_ is a note's
        for (const QPoint& position : scorePreview_->notePositions()) {
            const auto offset = zub::scoreregion::offsetOf(text, position.y(), position.x());
            // A note's own link starts with its pitch (or `r`, `q`, a chord's `<`); a slur's `(`,
            // a tie's `~` or a `\glissando` written after it link there too.
            const bool head =
                offset && *offset < text.size() &&
                (std::isalpha(static_cast<unsigned char>(text[*offset])) || text[*offset] == '<');
            if (offset)
                linkOffsets_.push_back({*offset, position, head});
            const auto event =
                offset ? zub::scoreregion::eventAt(scoreEvents_, *offset) : std::nullopt;
            if (!event)
                continue;
            linkEvent_[{position.y(), position.x()}] = *event;
            // The caret stands at the note, not at a slur that the SVG may draw first.
            if (head && headLinked.insert(*event).second)
                eventLink_.insert_or_assign(*event, position);
            else
                eventLink_.try_emplace(*event, position);
            selectable.append(position);
        }
    }
    scorePreview_->setSelectableNotes(selectable);
    std::ranges::sort(linkOffsets_, {}, &LinkOffset::offset);
    // Which of these texts are printed several times (the timeline is of the same build).
    QList<ScorePreviewPane::PrintedCopies> copies;
    if (!linkOffsets_.empty())
        for (const auto& printed : timeline_.copies) {
            auto link = std::ranges::lower_bound(linkOffsets_, printed.range.begin, {},
                                                 &LinkOffset::offset);
            for (; link != linkOffsets_.end() && link->offset < printed.range.end; ++link)
                copies.append({link->position, printed.count});
        }
    scorePreview_->setCopies(
        copies,
        copies.isEmpty() ? 0 : static_cast<int>(zub::score::staves(editor->editorText()).size()));
}

void ScoreTabs::updateRegionActions() {
    SongEditor* editor = currentEditor();
    const auto selection = editor && !onSongTab() && !editor->textEdit()->isReadOnly()
                               ? editor->selectedByteRange()
                               : std::nullopt;
    // Only what means something for the selected notes: a drum has no slur, slide or strum.
    const std::string text = selection ? editor->editorText() : std::string();
    const bool drums = selection && zub::drums::drumsAt(text, selection->first);
    for (QAction* action : regionActions_) {
        action->setEnabled(selection.has_value());
        if (action->objectName() == QStringLiteral("SplitVoices") ||
            action->objectName() == QStringLiteral("GhostNote") ||
            action->objectName() == QStringLiteral("Flam"))
            action->setVisible(drums);
        else if (action->objectName() == QStringLiteral("JoinVoices"))
            action->setVisible(
                drums && zub::drums::touchesTwoVoices(text, {selection->first, selection->second}));
        else if (action->objectName() != QStringLiteral("Repeat"))
            action->setVisible(!drums);
    }
    for (const ScoreTab& tab : scoreTabs_) {
        if (tab.regionBar)
            tab.regionBar->setCurrentIndex(regionHasSelection() ? 1 : 0);
    }
}

void ScoreTabs::toggleDrumMark(bool flam) {
    SongEditor* editor = currentEditor();
    if (!editor || onSongTab())
        return;
    const auto selection = editor->selectedByteRange();
    if (!selection)
        return;
    const std::string text = editor->editorText();
    const zub::scoreregion::Range range{selection->first, selection->second};
    const auto result =
        flam ? zub::drums::toggleFlams(text, range) : zub::drums::toggleGhosts(text, range);
    if (result)
        editor->replaceScoreText(result->text, result->selection.begin, result->selection.end);
    else
        emit statusMessage(tr("Select a snare, a tom or a single drum note first."), 6000);
    updateRegionActions();
}

void ScoreTabs::joinDrumVoices() {
    SongEditor* editor = currentEditor();
    if (!editor || onSongTab())
        return;
    const auto selection = editor->selectedByteRange();
    if (!selection)
        return;
    const auto result =
        zub::drums::joinVoices(editor->editorText(), {selection->first, selection->second});
    if (result.bars > 0)
        editor->replaceScoreText(result.text, result.selection.begin, result.selection.end);
    if (result.skipped > 0)
        emit statusMessage(tr("%n passage(s) not joined: both voices must fill the same bars with "
                              "plain drum notes.",
                              nullptr, result.skipped),
                           8000);
    updateRegionActions();
}

void ScoreTabs::tidyScore() {
    SongEditor* editor = currentEditor();
    if (!editor || onSongTab() || editor->textEdit()->isReadOnly())
        return;
    const std::string text = editor->editorText();
    const std::size_t cursor = editor->cursorByteOffset();
    auto [begin, end] = editor->selectedByteRange().value_or(std::pair{cursor, cursor});
    // The full score is also brought into its template: every part of the song for every
    // instrument, in the order of the song.
    std::string arranged = text;
    QString note = tr("Tidied: only spaces and line breaks changed. Save to keep it.");
    QString problem;
    const auto index = static_cast<std::size_t>(tabs_->currentIndex() - 1);
    if (index < scoreTabs_.size() && zub::score::isFullScore(scoreTabs_[index].name)) {
        const auto sections = zub::fullscore::sections(song_->editorText());
        const auto result = zub::fullscore::arrange(text, sections, begin);
        if (result) {
            const auto behind = zub::fullscore::arrange(text, sections, end);
            begin = result->cursor;
            end = behind ? std::max(begin, behind->cursor) : begin;
            arranged = result->text;
            note = result->added.empty() ? tr("Tidied. Save to keep it.")
                                         : tr("Tidied, %n missing part(s) added. Save to keep it.",
                                              nullptr, static_cast<int>(result->added.size()));
            if (!result->filled.empty()) {
                QStringList names;
                for (const std::string& name : result->filled)
                    names << toQString(name);
                note += QLatin1Char(' ') + tr("Too short, filled up with rests: %1.")
                                               .arg(names.join(QStringLiteral(", ")));
            }
        } else {
            problem = tr("The parts were not put in order: %1.").arg(toQString(result.error()));
        }
    }
    const auto tidy = zub::score::format(arranged);
    if (!tidy) {
        emit statusMessage(tr("Not tidied: the score could not be read. Do its { } and << >> "
                              "match?"),
                           8000);
        return;
    }
    if (*tidy == text) {
        emit statusMessage(problem.isEmpty() ? tr("The score is tidy already.") : problem, 8000);
        return;
    }
    // The cursor and the selection stay at their notes.
    const std::size_t newBegin = zub::score::formattedPosition(arranged, *tidy, begin);
    const std::size_t newEnd =
        begin == end ? newBegin : zub::score::formattedPosition(arranged, *tidy, end, true);
    if (editor->replaceScoreText(*tidy, newBegin, newEnd))
        emit statusMessage(problem.isEmpty() ? note : problem, 8000);
}

void ScoreTabs::splitDrumVoices() {
    SongEditor* editor = currentEditor();
    if (!editor || onSongTab())
        return;
    const auto selection = editor->selectedByteRange();
    if (!selection)
        return;
    const std::string text = editor->editorText();
    const auto result =
        zub::drums::splitVoices(text, {selection->first, selection->second}, drumVoiceRule());
    if (result.text != text)
        editor->replaceScoreText(result.text, result.selection.begin, result.selection.end);
    if (result.skipped > 0)
        emit statusMessage(tr("%n passage(s) not split: only whole bars of plain drum notes can "
                              "be, without slurs or tuplets.",
                              nullptr, result.skipped),
                           8000);
    else if (result.bars == 0)
        emit statusMessage(tr("Nothing to split: the drums in each bar belong to one voice."),
                           6000);
    updateRegionActions();
}

bool ScoreTabs::regionHasSelection() const {
    // Any of them: a hidden action counts as disabled.
    return std::ranges::any_of(regionActions_, &QAction::isEnabled);
}

// The window's actions for the shown score tab: Insert/Clear Staged Notes while something is
// staged, Play / Stop while the pane's Play button would work, Rebuild.
void ScoreTabs::updateKeyActions() {
    const int index = tabs_->currentIndex();
    const bool onScore = !onSongTab() && index >= 1 && index <= static_cast<int>(scoreTabs_.size());
    bool staged = false;
    if (onScore) {
        const ScoreTab& tab = scoreTabs_[static_cast<std::size_t>(index - 1)];
        staged = tab.editor && fretboardAction_->isChecked() &&
                 !(tab.fretboard->staged().empty() && tab.drumKit->staged().empty());
    }
    insertStagedAction_->setEnabled(staged);
    clearStagedAction_->setEnabled(staged);
    const bool canPlay = onScore && scorePreview_->playEnabled();
    playAction_->setEnabled(canPlay);
    playFromStartAction_->setEnabled(canPlay);
    repeatAction_->setEnabled(canPlay);
    // Bars need the timeline of the text as it is (an edit since the build: none).
    const bool bars = canPlay && scoreLinksFresh_ && !timeline_.bars.empty();
    previousBarAction_->setEnabled(bars);
    nextBarAction_->setEnabled(bars);
    rebuildAction_->setEnabled(onScore);
}

// The notes of the preview whose events the editor's selection touches get a highlight box; with
// no selection the score cursor stands where the text cursor is: behind the event that ends
// there, else before the event the cursor is in or before, else (past the last event) behind it.
void ScoreTabs::updateScoreHighlights() {
    highlightTimer_->stop();
    SongEditor* editor = currentEditor();
    if (!editor || onSongTab() || !scoreLinksFresh_) {
        scorePreview_->setHighlightedNotes({});
        scorePreview_->setCaretNote({});
        return;
    }
    const auto range = editor->selectedByteRange();
    QList<QPoint> inside;
    QPoint caret;
    int copy = 0;
    bool after = false;
    if (range) {
        std::vector<bool> touched(scoreEvents_.size());
        for (std::size_t i = 0; i < scoreEvents_.size(); ++i)
            touched[i] =
                scoreEvents_[i].begin < range->second && range->first < scoreEvents_[i].end;
        for (const auto& [key, event] : linkEvent_) {
            if (touched[event])
                inside.append(QPoint(key.second, key.first));
        }
    } else if (!scoreEvents_.empty()) {
        const std::size_t offset = editor->cursorByteOffset();
        copy = copyAt(offset);
        std::optional<std::size_t> event;
        const auto ending =
            std::ranges::find_if(scoreEvents_, [offset](const auto& e) { return e.end == offset; });
        if (ending != scoreEvents_.end()) {
            event = static_cast<std::size_t>(ending - scoreEvents_.begin());
            after = true;
        } else if (event = zub::scoreregion::eventAt(scoreEvents_, offset); !event) {
            const auto next = std::ranges::find_if(
                scoreEvents_, [offset](const auto& e) { return e.begin >= offset; });
            if (next != scoreEvents_.end()) {
                event = static_cast<std::size_t>(next - scoreEvents_.begin());
            } else { // past the last event
                event = scoreEvents_.size() - 1;
                after = true;
            }
        }
        if (const auto link = event ? eventLink_.find(*event) : eventLink_.end();
            link != eventLink_.end())
            caret = link->second;
    }
    scorePreview_->setHighlightedNotes(inside);
    scorePreview_->setCaretNote(caret, after, copy);
}

// The text position of a click on the note at `position`: its event's begin, or its end when the
// click was right of the note.
std::optional<std::size_t> ScoreTabs::caretOffsetOf(const QPoint& position, bool after) const {
    const auto found = linkEvent_.find({position.y(), position.x()});
    if (found == linkEvent_.end())
        return std::nullopt;
    const auto& event = scoreEvents_[found->second];
    return after ? event.end : event.begin;
}

// A click on a note of the rendered score: the text cursor goes before it (or behind it when the
// click was right of the note; the score cursor follows), with Shift the selection extends from
// where it started.
void ScoreTabs::clickScoreNote(const QPoint& position, int copy, bool after, bool extend) {
    SongEditor* editor = currentEditor();
    if (!editor || onSongTab() || !scoreLinksFresh_)
        return;
    const auto offset = caretOffsetOf(position, after);
    if (!offset)
        return;
    if (extend) {
        const std::size_t anchor = scoreAnchor_.value_or(editor->cursorByteOffset());
        selectScoreOffsets(anchor, *offset, *offset < anchor ? copy : copyAt(anchor));
        return;
    }
    barCaret_.reset(); // this copy, not the bar the caret may already stand at
    if (copy != copyAt(*offset))
        endedAt_.reset();
    caretCopy_ = std::pair(*offset, copy);
    scoreAnchor_ = *offset;
    scoreStops_.reset();
    editor->setCursorByteOffset(*offset, false); // the preview keeps the keyboard
    updateScoreHighlights();
}

// Keys of the preview, like a text cursor over the music events of the score text (not over the
// links of the preview, which are stale after an edit): Left/Right move by one event, Shift
// selects, Home/End go to the start/end of the staff (Ctrl: of the score), Backspace/Delete
// delete the selected events or the one before/after the cursor, Ctrl+Z / Ctrl+Shift+Z undo.
void ScoreTabs::inputKey(const QString& text) {
    if (onSongTab() || tabs_->currentIndex() < 1)
        return;
    const auto index = static_cast<std::size_t>(tabs_->currentIndex() - 1);
    if (index < scoreTabs_.size() && scoreTabs_[index].inputBar)
        scoreTabs_[index].inputBar->handleKey(text);
}

void ScoreTabs::scoreKey(ScorePreviewPane::KeyCommand command, bool extend, bool wholeScore) {
    using Key = ScorePreviewPane::KeyCommand;
    SongEditor* editor = currentEditor();
    if (!editor || onSongTab())
        return;
    if (command == Key::Undo || command == Key::Redo) {
        scoreStops_.reset(); // the text changes under the keys' stops
        scoreAnchor_.reset();
        if (command == Key::Undo)
            editor->textEdit()->undo();
        else
            editor->textEdit()->redo();
        return;
    }
    const std::string text = editor->editorText();
    const auto events = zub::scoreregion::musicEvents(text);
    if (events.empty())
        return;
    const std::size_t count = events.size();
    const std::size_t cursor = editor->cursorByteOffset();
    const auto selection = editor->selectedByteRange();
    const std::size_t low = selection ? selection->first : cursor;
    const std::size_t high = selection ? selection->second : cursor;

    if (command == Key::Backspace || command == Key::Delete) {
        std::optional<std::pair<std::size_t, std::size_t>> range = selection;
        if (!range && command == Key::Backspace) { // the event that ends at or before the cursor
            const std::size_t stop = zub::scoreregion::caretStop(events, cursor);
            if (stop > 0)
                range = std::make_pair(events[stop - 1].begin, events[stop - 1].end);
        } else if (!range) { // the event that ends after the cursor
            const auto next =
                std::ranges::find_if(events, [cursor](const auto& e) { return e.end > cursor; });
            if (next != events.end())
                range = std::make_pair(next->begin, next->end);
        }
        if (!range)
            return;
        zub::scoreregion::RemoveRefusal why = zub::scoreregion::RemoveRefusal::NothingToRemove;
        if (!editor->deleteScoreEvents(*range, &why) &&
            why == zub::scoreregion::RemoveRefusal::UnclosedChord)
            emit statusMessage(tr("A chord is not closed (a > is missing): nothing was deleted."),
                               6000);
        scoreStops_.reset();
        scoreAnchor_ = editor->cursorByteOffset();
        updateScoreHighlights();
        return;
    }

    // The stops the selection stands between: the keys' own when the selection is still theirs
    // (stops kept from an older text with more events give no span).
    std::size_t anchorStop = zub::scoreregion::caretStop(events, low);
    std::size_t activeStop = zub::scoreregion::caretStop(events, high);
    const auto kept =
        scoreStops_ ? zub::scoreregion::stopSpan(events, scoreStops_->first, scoreStops_->second)
                    : std::nullopt;
    if (kept && kept->begin == low && kept->end == high) {
        anchorStop = scoreStops_->first;
        activeStop = scoreStops_->second;
    } else if (!selection) {
        anchorStop = activeStop = zub::scoreregion::caretStop(events, cursor);
    }

    int copy = copyAt(low); // the keys stay in the printed copy the caret is at
    // Where the move goes: a stop, or (Home/End on a staff) an event's begin or end.
    std::size_t targetStop = activeStop;
    std::optional<std::size_t> targetOffset;
    if (command == Key::Left || command == Key::Right) {
        if (!extend && selection) { // like a text: collapse to the selection's side
            targetOffset = command == Key::Left ? low : high;
            targetStop = zub::scoreregion::caretStop(events, *targetOffset);
        } else {
            targetStop = command == Key::Left ? (activeStop > 0 ? activeStop - 1 : 0)
                                              : std::min(activeStop + 1, count);
        }
    } else {
        const bool end = command == Key::End;
        std::optional<std::size_t> event;
        if (!wholeScore) {
            if (const auto edge = scorePreview_->staffEdgeNote(end)) {
                if (const auto found = linkEvent_.find({edge->first.y(), edge->first.x()});
                    found != linkEvent_.end() && found->second < count) {
                    event = found->second;
                    copy = edge->second;
                }
            }
        }
        if (!event)
            event = end ? count - 1 : 0;
        targetOffset = end ? events[*event].end : events[*event].begin;
        targetStop = end ? *event + 1 : *event;
    }

    if (extend) {
        const auto span = zub::scoreregion::stopSpan(events, anchorStop, targetStop);
        if (!span)
            return;
        scoreStops_ = std::make_pair(anchorStop, targetStop);
        scoreAnchor_ = zub::scoreregion::stopOffset(events, anchorStop);
        caretCopy_ = std::pair(span->begin, copy);
        if (span->begin < span->end)
            editor->selectByteRange(span->begin, span->end, false);
        else
            editor->setCursorByteOffset(span->begin, false);
    } else {
        const std::size_t offset =
            targetOffset.value_or(zub::scoreregion::stopOffset(events, targetStop));
        scoreStops_.reset();
        scoreAnchor_ = offset;
        caretCopy_ = std::pair(offset, copy);
        editor->setCursorByteOffset(offset, false);
    }
    updateScoreHighlights();
}

// A drag over the preview: the notes between where it started and the position of the mouse.
void ScoreTabs::selectScoreNotes(const QPoint& anchor, int anchorCopy, bool anchorAfter,
                                 const QPoint& current, int currentCopy, bool currentAfter) {
    if (!scoreLinksFresh_)
        return;
    const auto a = caretOffsetOf(anchor, anchorAfter);
    const auto b = caretOffsetOf(current, currentAfter);
    if (a && b)
        selectScoreOffsets(*a, *b, *b < *a ? currentCopy : anchorCopy);
}

// Like a word in a text: a double-click selects exactly that event.
void ScoreTabs::doubleClickScoreNote(const QPoint& position, int copy) {
    SongEditor* editor = currentEditor();
    const auto found = linkEvent_.find({position.y(), position.x()});
    if (!editor || onSongTab() || !scoreLinksFresh_ || found == linkEvent_.end())
        return;
    const auto& event = scoreEvents_[found->second];
    scoreAnchor_ = event.begin;
    caretCopy_ = std::pair(event.begin, copy);
    scoreStops_.reset();
    editor->selectByteRange(event.begin, event.end, false);
    updateScoreHighlights();
}

int ScoreTabs::copyAt(std::size_t offset) const {
    return caretCopy_ && caretCopy_->first == offset ? std::max(0, caretCopy_->second) : 0;
}

// The editor selects the events that lie between the two text positions (either order): whole
// notes and chords, in text order. The anchor stays where the selection started. Between two
// events, or at one position, only the text cursor goes there.
void ScoreTabs::selectScoreOffsets(std::size_t anchor, std::size_t current, int lowCopy) {
    SongEditor* editor = currentEditor();
    if (!editor || onSongTab())
        return;
    scoreAnchor_ = anchor;
    const auto [low, high] = std::minmax(anchor, current);
    std::optional<std::size_t> first, last;
    for (std::size_t i = 0; i < scoreEvents_.size(); ++i) {
        if (scoreEvents_[i].begin >= low && scoreEvents_[i].end <= high) {
            if (!first)
                first = i;
            last = i;
        }
    }
    scoreStops_.reset();
    caretCopy_ = std::pair(first ? scoreEvents_[*first].begin : current, lowCopy);
    if (first)
        editor->selectByteRange(scoreEvents_[*first].begin, scoreEvents_[*last].end, false);
    else
        editor->setCursorByteOffset(current, false);
    updateScoreHighlights();
}

void ScoreTabs::newScore() {
    if (!onSongTab() || song_->textEdit()->isReadOnly() || songbookRoot_.empty())
        return;
    const std::string inputName = hooks_.inputNameOf(song_);
    const auto slash = inputName.rfind('/');
    if (slash == std::string::npos) {
        emit statusMessage(tr("The song is not in an artist folder."), 5000);
        return;
    }
    const std::string folder = inputName.substr(0, slash + 1); // "Artist/"
    const std::string stem = toStdString(toQString(song_->path().stem()));
    const auto taken = [&](const std::string& file) {
        const std::string name = folder + file;
        return scoreTabIndex(name) >= 0 || !scorePath(name).empty();
    };
    // The file is <Song><Part>.ly (the songbook's naming): only the part name is asked for.
    QDialog dialog(tabs_->window());
    dialog.setWindowTitle(tr("New Score"));
    auto* partChoice = new QRadioButton(tr("A part of the song"));
    partChoice->setToolTip(tr("Printed in the song's chord sheet: a riff, an intro, a solo"));
    partChoice->setChecked(true);
    auto* fullChoice = new QRadioButton(tr("Full score"));
    fullChoice->setObjectName(QStringLiteral("newScoreFull"));
    const std::string fullFile = zub::score::scoreFileName(stem, zub::score::fullScorePart);
    fullChoice->setEnabled(!taken(fullFile));
    fullChoice->setToolTip(fullChoice->isEnabled()
                               ? tr("All instruments of the whole song; not printed in its chord "
                                    "sheet")
                               : tr("%1 already exists.").arg(toQString(folder + fullFile)));
    auto* part = new QLineEdit;
    part->setPlaceholderText(tr("e.g. Intro, Solo, Verse"));
    part->setToolTip(tr("The score's file is the song's file name followed by the part name. "
                        "Leave it empty for the song's only score."));
    auto* instrument = new QComboBox;
    instrument->setObjectName(QStringLiteral("newScoreInstrument"));
    instrument->addItem(tr("Guitar (tablature)"));
    instrument->addItem(tr("Bass (tablature)"));
    instrument->addItem(tr("Drums"));
    auto* fileLabel = new QLabel;
    fileLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto* layout = new QFormLayout(&dialog);
    layout->addRow(partChoice);
    layout->addRow(tr("Part name:"), part);
    layout->addRow(fullChoice);
    layout->addRow(tr("Instrument:"), instrument);
    layout->addRow(fileLabel);
    layout->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    std::string file;
    const auto check = [&] {
        // Accents go (NFD, then the combining marks dropped): "kytarové intro" -> KytaroveIntro.
        QString typed = part->text().normalized(QString::NormalizationForm_D);
        typed.removeIf([](QChar c) { return c.category() == QChar::Mark_NonSpacing; });
        const auto name = zub::score::partName(toStdString(typed));
        file.clear();
        QString message;
        part->setEnabled(partChoice->isChecked());
        if (fullChoice->isChecked()) {
            file = fullFile;
        } else if (!name) {
            message = tr("Use only letters, digits and spaces.");
        } else if (zub::score::isReservedPart(*name)) {
            message = tr("This name is the full score's: choose \"Full score\" instead.");
        } else {
            file = zub::score::scoreFileName(stem, *name);
            if (!validScoreName(folder + file))
                message = tr("\"%1\" is not a valid name for a score file.")
                              .arg(toQString(folder + file));
            else if (taken(file))
                message = tr("%1 already exists.").arg(toQString(folder + file));
        }
        const bool ok = message.isEmpty();
        fileLabel->setText(ok ? tr("File: %1").arg(toQString(folder + file)) : message);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(ok);
        if (!ok)
            file.clear();
    };
    connect(part, &QLineEdit::textChanged, &dialog, check);
    connect(fullChoice, &QRadioButton::toggled, &dialog, check);
    if (taken(zub::score::scoreFileName(stem, "")))
        part->setText(QStringLiteral("Intro"));
    check();
    dialog.resize(std::max(dialog.sizeHint().width(), 420), dialog.sizeHint().height());
    if (dialog.exec() != QDialog::Accepted || file.empty())
        return;
    const std::string name = folder + file;

    auto* score = new SongEditor(newScorePath(name), repository_, nullptr, SongEditor::Kind::Score);
    const auto open = [score](const auto& skeleton) {
        score->openNew(skeleton.text);
        score->setCursorByteOffset(skeleton.cursor);
    };
    const int chosen = instrument->currentIndex();
    if (zub::score::isFullScore(name))
        open(zub::fullscore::newText(zub::fullscore::sections(song_->editorText()),
                                     chosen == 2   ? zub::score::StaffKind::Drums
                                     : chosen == 1 ? zub::score::StaffKind::Bass
                                                   : zub::score::StaffKind::Guitar));
    else
        open(zub::score::newScore(chosen == 2   ? zub::score::NewScoreKind::Drums
                                  : chosen == 1 ? zub::score::NewScoreKind::Bass
                                                : zub::score::NewScoreKind::Guitar));

    // The reference goes on a new line at the cursor, as one undo step of the song. The full score
    // is no part of the chord sheet.
    if (!zub::score::isFullScore(name)) {
        QPlainTextEdit* edit = song_->textEdit();
        QTextCursor cursor = edit->textCursor();
        const QString reference =
            QStringLiteral("\\lilypondfile{") + toQString(name) + QLatin1Char('}');
        cursor.beginEditBlock();
        if (cursor.block().text().trimmed().isEmpty()) {
            cursor.movePosition(QTextCursor::StartOfBlock);
            cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
            cursor.insertText(reference);
        } else {
            cursor.movePosition(QTextCursor::EndOfBlock);
            cursor.insertText(QLatin1Char('\n') + reference);
        }
        cursor.endEditBlock();
        edit->setTextCursor(cursor);
    }

    addScoreTab(name, score);
    tabs_->setCurrentIndex(scoreTabIndex(name));
    score->textEdit()->setFocus();
    emit statusMessage(
        tr("New score %1. Save it with Ctrl+S to create the file.").arg(toQString(name)), 8000);
}
