#pragma once

#include <QDialog>
#include <QString>
#include <filesystem>
#include <vector>

class QLineEdit;
class QListWidget;

// One song as Go to Song lists it.
struct GoToSongEntry {
    QString title;
    QString artist;
    std::filesystem::path path;
};

// Go to Song's list for `query`: indexes into `songs`, best first. Every word of the query must
// be in the song's title or artist (case and accents ignored). Titles that start with the query
// come first, then titles with a word that starts with it, then the rest; within each, the songs
// in `recent` (newest first) lead, then the titles in alphabetical order. An empty query lists the
// recent songs, then every other song by title.
std::vector<int> goToSongMatches(const std::vector<GoToSongEntry>& songs, const QString& query,
                                 const std::vector<std::filesystem::path>& recent);

// Ctrl+O: a search field over every song of the library; Enter opens the chosen one.
class GoToSongDialog : public QDialog {
    Q_OBJECT
    friend struct AppTestAccess;

public:
    GoToSongDialog(std::vector<GoToSongEntry> songs, std::vector<std::filesystem::path> recent,
                   QWidget* parent = nullptr);

    // The song chosen when the dialog was accepted.
    std::filesystem::path chosen() const { return chosen_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void refill();
    void acceptCurrent();

    std::vector<GoToSongEntry> songs_;
    std::vector<std::filesystem::path> recent_;
    std::vector<int> shown_; // the list's rows, as indexes into songs_
    std::filesystem::path chosen_;
    QLineEdit* search_ = nullptr;
    QListWidget* list_ = nullptr;
};
