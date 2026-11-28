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
            player_->play();
        }
    });
    // A jump: the output stays muted until the player plays from the new place (else a moment of
    // what was buffered before it is heard).
    muteGuard_ = new QTimer(this);
    muteGuard_->setSingleShot(true);
    muteGuard_->setInterval(300);
    connect(muteGuard_, &QTimer::timeout, this, &ScorePlayer::unmute);
    connect(player_, &QMediaPlayer::positionChanged, this, [this](qint64 position) {
        if (mutedUntil_ >= 0 && position >= mutedUntil_ - 20 && position <= mutedUntil_ + 250)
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
        muteUntilAt(std::max<qint64>(0, startMs));
        player_->setPosition(std::max<qint64>(0, startMs));
        return;
    }
    player_->stop();
    pendingStartMs_ = startMs > 0 && !loaded ? startMs : -1;
    player_->setSource(url);
    if (startMs > 0 && loaded)
        player_->setPosition(startMs);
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
    return player_ && pendingStartMs_ < 0 ? player_->position() : -1;
}

bool ScorePlayer::isPlaying() const {
    return player_ && player_->playbackState() == QMediaPlayer::PlayingState;
}
