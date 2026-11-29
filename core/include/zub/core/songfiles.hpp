#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// A song's files and what names them: for deleting a song and for moving it to another artist
// folder. Pure text and path work; the app moves the files (to the trash, or renames them) and
// writes the songbooks (zub::bookfile, byte-exact).
namespace zub::songfiles {

// The scores that are the song's own: the targets of its \lilypondfile / \narrowlilypondfile
// (songbook::resolveScoreReference) that exist in the song's own folder
// (songs/<collection>/<Artist>/) and are named after it (<SongFileName><PartName>.ly). A score
// of another folder, or of another song of the folder, is not its own. In the order the song
// references them.
std::vector<std::filesystem::path> ownScores(const std::filesystem::path& songbookRoot,
                                             const std::filesystem::path& songPath,
                                             std::string_view songText);

// `bookText` with every `\input{oldName}` (spaces inside the braces allowed) renamed to
// `\input{newName}`, commented-out ones too (`% \input{X}` keeps a taken-out song's place);
// everything else byte-identical. `renamed` (when given) gets how many were renamed.
std::string renameInput(std::string_view bookText, std::string_view oldName,
                        std::string_view newName, int* renamed = nullptr);

// `songText` with the \lilypondfile / \narrowlilypondfile targets in `oldFolder`
// ("OldFolder/X.ly", "OldFolder/X") pointing into `newFolder` instead, written as they were. A
// target spelled otherwise ("./OldFolder/X.ly") stays: it is no in-tree score, and ownScores
// does not move its file. Everything else byte-identical (spaces inside the braces kept).
std::string retargetScores(std::string_view songText, std::string_view oldFolder,
                           std::string_view newFolder);

struct Rename {
    std::filesystem::path from, to;
};

// Moving a song into another artist folder of its collection.
struct MovePlan {
    std::string oldName, newName; // input names, "Artist/Title"
    std::vector<Rename> files;    // the song first, then its own scores
    std::string songText;         // the song's text with its score references retargeted
};

// The plan to move the song at `songPath` (text `songText`) into the artist folder `folder` of
// its collection (songs/<collection>/<folder>/, created when missing). Errors: the song is not
// in a collection's artist folder, `folder` is not a plain folder name (letters, digits, '-', '_',
// '.' not first; the converter's names are such), it is the song's folder already, or a file to
// be written exists there.
std::expected<MovePlan, std::string> planMove(const std::filesystem::path& songbookRoot,
                                              const std::filesystem::path& songPath,
                                              std::string_view songText, std::string_view folder);

} // namespace zub::songfiles
