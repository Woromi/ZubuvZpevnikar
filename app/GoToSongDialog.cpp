#include "GoToSongDialog.hpp"

#include "SongTableModel.hpp"

#include <QCollator>
#include <QEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

namespace {
// Whether `text` has `part` at the start of a word after the first ("(Ne)věrná", "Rock-and-roll").
bool startsAWord(const QString& text, const QString& part) {
    for (qsizetype at = text.indexOf(part, 1); at > 0; at = text.indexOf(part, at + 1))
        if (!text.at(at - 1).isLetterOrNumber())
            return true;
    return false;
}
} // namespace

std::vector<int> goToSongMatches(const std::vector<GoToSongEntry>& songs, const QString& query,
                                 const std::vector<std::filesystem::path>& recent) {
    const QString folded = SongTableModel::foldForSearch(query).simplified();
    const QStringList words = folded.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const auto recentRank = [&recent](const std::filesystem::path& path) {
        const auto found = std::ranges::find(recent, path);
        return found == recent.end() ? recent.size()
                                     : static_cast<std::size_t>(found - recent.begin());
    };
    struct Match {
        int index;
        int group;          // 0 the title starts with the query, 1 a title word does, 2 the rest
        std::size_t recent; // the place among the recent songs, recent.size() for none
        QString title;
    };
    std::vector<Match> matches;
    for (int i = 0; i < static_cast<int>(songs.size()); ++i) {
        const GoToSongEntry& song = songs[static_cast<std::size_t>(i)];
        const QString title = SongTableModel::foldForSearch(song.title);
        const QString haystack =
            title + QLatin1Char(' ') + SongTableModel::foldForSearch(song.artist);
        if (!std::ranges::all_of(words, [&](const QString& w) { return haystack.contains(w); }))
            continue;
        int group = 2;
        if (!folded.isEmpty()) {
            if (title.startsWith(folded))
                group = 0;
            else if (startsAWord(title, folded))
                group = 1;
        }
        matches.push_back({i, group, recentRank(song.path), song.title});
    }
    QCollator collator;
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::ranges::stable_sort(matches, [&collator](const Match& a, const Match& b) {
        if (a.group != b.group)
            return a.group < b.group;
        if (a.recent != b.recent)
            return a.recent < b.recent;
        return collator.compare(a.title, b.title) < 0;
    });
    std::vector<int> indexes;
    indexes.reserve(matches.size());
    for (const Match& match : matches)
        indexes.push_back(match.index);
    return indexes;
}

GoToSongDialog::GoToSongDialog(std::vector<GoToSongEntry> songs,
                               std::vector<std::filesystem::path> recent, QWidget* parent)
    : QDialog(parent), songs_(std::move(songs)), recent_(std::move(recent)) {
    setWindowTitle(tr("Go to Song"));
    resize(520, 420);
    auto* layout = new QVBoxLayout(this);
    search_ = new QLineEdit(this);
    search_->setObjectName(QStringLiteral("goToSongSearch"));
    search_->setPlaceholderText(tr("Title or artist"));
    search_->setClearButtonEnabled(true);
    search_->installEventFilter(this);
    list_ = new QListWidget(this);
    list_->setObjectName(QStringLiteral("goToSongList"));
    list_->setUniformItemSizes(true);
    layout->addWidget(search_);
    layout->addWidget(list_, 1);
    connect(search_, &QLineEdit::textChanged, this, &GoToSongDialog::refill);
    connect(search_, &QLineEdit::returnPressed, this, &GoToSongDialog::acceptCurrent);
    connect(list_, &QListWidget::itemActivated, this, &GoToSongDialog::acceptCurrent);
    refill();
}

void GoToSongDialog::refill() {
    shown_ = goToSongMatches(songs_, search_->text(), recent_);
    list_->clear();
    for (const int index : shown_) {
        const GoToSongEntry& song = songs_[static_cast<std::size_t>(index)];
        list_->addItem(song.artist.isEmpty()
                           ? song.title
                           : tr("%1 — %2", "song title — artist").arg(song.title, song.artist));
    }
    if (list_->count() > 0)
        list_->setCurrentRow(0);
}

void GoToSongDialog::acceptCurrent() {
    const int row = list_->currentRow();
    if (row < 0 || row >= static_cast<int>(shown_.size()))
        return;
    chosen_ = songs_[static_cast<std::size_t>(shown_[static_cast<std::size_t>(row)])].path;
    accept();
}

bool GoToSongDialog::eventFilter(QObject* watched, QEvent* event) {
    // The keys that move in the list work while typing.
    if (watched == search_ && event->type() == QEvent::KeyPress) {
        switch (static_cast<QKeyEvent*>(event)->key()) {
        case Qt::Key_Up:
        case Qt::Key_Down:
        case Qt::Key_PageUp:
        case Qt::Key_PageDown:
            QCoreApplication::sendEvent(list_, event);
            return true;
        default:
            break;
        }
    }
    return QDialog::eventFilter(watched, event);
}
