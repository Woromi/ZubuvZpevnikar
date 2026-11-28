#include "ScorePlayer.hpp"

#include "convert.hpp"

#include <QAudioOutput>
#include <QMediaPlayer>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <utility>

ScorePlayer::ScorePlayer(QObject* parent) : QObject(parent) {}

// The player and its audio output are made on the first play, so starting the app does not
// connect to the sound server (PipeWire): a crash in its client thread was seen at start-up.
void ScorePlayer::ensurePlayer() {
    if (player_)
        return;
    player_ = new QMediaPlayer(this);
    output_ = new QAudioOutput(this);
    player_->setAudioOutput(output_);
    connect(player_, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus s) {
        if (s == QMediaPlayer::EndOfMedia)
            emit finished();
        else if ((s == QMediaPlayer::LoadedMedia || s == QMediaPlayer::BufferedMedia) &&
                 pendingStartMs_ >= 0) {
            // Seek before the first sound, not after it.
            const qint64 start = std::exchange(pendingStartMs_, -1);
            player_->setPosition(start);
            muteUntilAt(start);
            player_->play();
        }
    });
    // A jump (or a start past 0): the player first plays a moment from before the new place
    // (heard, and reported as its position). The output stays muted and positionMs() says
    // nothing until it reports a position at or past the target. Not the target itself: that is
    // what setPosition announces at once, before the player has moved.
    muteGuard_ = new QTimer(this);
    muteGuard_->setSingleShot(true);
    muteGuard_->setInterval(600);
    connect(muteGuard_, &QTimer::timeout, this, &ScorePlayer::unmute);
    connect(player_, &QMediaPlayer::positionChanged, this, [this](qint64 position) {
        if (mutedUntil_ >= 0 && position != mutedUntil_ && position >= mutedUntil_ - 5 &&
            position <= mutedUntil_ + 400)
            unmute();
    });
    connect(player_, &QMediaPlayer::errorOccurred, this,
            [this](QMediaPlayer::Error, const QString& message) { emit failed(message); });
}

void ScorePlayer::play(const std::filesystem::path& file, qint64 startMs) {
    ensurePlayer();
    const QUrl url = QUrl::fromLocalFile(toQString(file));
    // The same file again: QMediaPlayer keeps it loaded and reports no new status.
    const auto status = player_->mediaStatus();
    const bool loaded = player_->source() == url && (status == QMediaPlayer::LoadedMedia ||
                                                     status == QMediaPlayer::BufferedMedia ||
                                                     status == QMediaPlayer::EndOfMedia);
    // Playing it already (a jump: Previous Bar, a click, Repeat): seek in place, muted until the
    // new place plays; stopping and starting again let a moment of the old place through.
    if (loaded && player_->playbackState() == QMediaPlayer::PlayingState) {
        pendingStartMs_ = -1;
        player_->setPosition(std::max<qint64>(0, startMs));
        muteUntilAt(std::max<qint64>(0, startMs)); // after: setPosition announces the target
        return;
    }
    player_->stop();
    pendingStartMs_ = startMs > 0 && !loaded ? startMs : -1;
    player_->setSource(url);
    if (startMs > 0 && loaded) {
        player_->setPosition(startMs);
        muteUntilAt(startMs);
    }
    if (startMs <= 0 || loaded)
        player_->play();
}

void ScorePlayer::muteUntilAt(qint64 ms) {
    mutedUntil_ = ms;
    output_->setMuted(true);
    muteGuard_->start();
}

void ScorePlayer::unmute() {
    mutedUntil_ = -1;
    muteGuard_->stop();
    output_->setMuted(false);
}

void ScorePlayer::stop() {
    pendingStartMs_ = -1;
    if (mutedUntil_ >= 0)
        unmute();
    if (player_)
        player_->stop();
}

qint64 ScorePlayer::positionMs() const {
    // Not while a start or jump has not arrived yet (see muteUntilAt).
    return player_ && pendingStartMs_ < 0 && mutedUntil_ < 0 ? player_->position() : -1;
}

bool ScorePlayer::isPlaying() const {
    return player_ && player_->playbackState() == QMediaPlayer::PlayingState;
}
