#include <algorithm>
#include <zub/core/library.hpp>
#include <zub/core/songbook.hpp>
#include <zub/core/songfiles.hpp>

namespace zub::songfiles {

namespace fs = std::filesystem;

namespace {

fs::path fromUtf8(std::string_view text) {
    return fs::path{std::u8string(text.begin(), text.end())};
}

std::string utf8(const fs::path& path) {
    const auto u8 = path.generic_u8string(); // never string(): Windows' ANSI code page throws
    return {u8.begin(), u8.end()};
}

bool isSpace(char c) {
    return c == ' ' || c == '\t';
}

// Every `\<command>{...}` of `text`: the byte range of the braces' content.
struct Argument {
    std::size_t begin, end;
};
std::vector<Argument> arguments(std::string_view text, std::string_view command) {
    std::vector<Argument> found;
    const std::string opening = "\\" + std::string(command) + "{";
    for (std::size_t at = text.find(opening); at != std::string_view::npos;
         at = text.find(opening, at + 1)) {
        const std::size_t begin = at + opening.size();
        const std::size_t close = text.find('}', begin);
        if (close == std::string_view::npos)
            break;
        // An argument with a brace inside is no song or score name: left alone.
        if (text.substr(begin, close - begin).find('{') != std::string_view::npos)
            continue;
        found.push_back({begin, close});
    }
    return found;
}

// The content's trimmed range inside an argument.
std::pair<std::size_t, std::size_t> trimmed(std::string_view text, Argument argument) {
    std::size_t begin = argument.begin, end = argument.end;
    while (begin < end && isSpace(text[begin]))
        ++begin;
    while (end > begin && isSpace(text[end - 1]))
        --end;
    return {begin, end};
}

bool plainFolderName(std::string_view name) {
    if (name.empty() || name.front() == '.' || name.size() > 120)
        return false;
    return std::ranges::all_of(name, [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
               c == '-' || c == '_' || c == '.';
    });
}

} // namespace

std::vector<fs::path> ownScores(const fs::path& songbookRoot, const fs::path& songPath,
                                std::string_view songText) {
    std::vector<fs::path> scores;
    const auto collection = collectionOf(songbookRoot, songPath);
    if (!collection)
        return scores;
    const fs::path collectionDir = songbookRoot / "songs" / fromUtf8(*collection);
    for (const auto& target : songbook::referencedFiles(songText)) {
        const auto resolved = songbook::resolveScoreReference(target);
        if (!resolved)
            continue;
        const fs::path score = collectionDir / fromUtf8(*resolved);
        // Named after the song (<SongFileName><PartName>.ly): a score another song of the
        // folder shares is not this one's to move or delete.
        const auto name = score.filename().u8string();
        const auto stem = songPath.stem().u8string();
        std::error_code ec;
        if (score.parent_path().lexically_normal() == songPath.parent_path().lexically_normal() &&
            name.starts_with(stem) && fs::is_regular_file(score, ec) &&
            std::ranges::find(scores, score) == scores.end())
            scores.push_back(score);
    }
    return scores;
}

std::string renameInput(std::string_view bookText, std::string_view oldName,
                        std::string_view newName, int* renamed) {
    std::string out;
    std::size_t copied = 0;
    int count = 0;
    for (const Argument& argument : arguments(bookText, "input")) {
        const auto [begin, end] = trimmed(bookText, argument);
        if (bookText.substr(begin, end - begin) != oldName)
            continue;
        out.append(bookText.substr(copied, begin - copied));
        out.append(newName);
        copied = end;
        ++count;
    }
    out.append(bookText.substr(copied));
    if (renamed)
        *renamed = count;
    return out;
}

std::string retargetScores(std::string_view songText, std::string_view oldFolder,
                           std::string_view newFolder) {
    std::vector<Argument> calls = arguments(songText, "lilypondfile");
    const auto narrow = arguments(songText, "narrowlilypondfile");
    calls.insert(calls.end(), narrow.begin(), narrow.end());
    std::ranges::sort(calls, {}, &Argument::begin);
    const std::string prefix = std::string(oldFolder) + "/";
    std::string out;
    std::size_t copied = 0;
    for (const Argument& call : calls) {
        const auto [begin, end] = trimmed(songText, call);
        // Only "Old/..." as written: another spelling ("./Old/X.ly") is no in-tree score
        // (resolveScoreReference refuses it), so ownScores never moves its file either.
        if (!songText.substr(begin, end - begin).starts_with(prefix))
            continue;
        out.append(songText.substr(copied, begin - copied));
        out.append(newFolder);
        copied = begin + oldFolder.size(); // the '/' and the file name stay
    }
    out.append(songText.substr(copied));
    return out;
}

std::expected<MovePlan, std::string> planMove(const fs::path& songbookRoot,
                                              const fs::path& songPath, std::string_view songText,
                                              std::string_view folder) {
    const auto collection = collectionOf(songbookRoot, songPath);
    const fs::path collectionDir =
        collection ? songbookRoot / "songs" / fromUtf8(*collection) : fs::path();
    const fs::path relative = collection ? songPath.lexically_relative(collectionDir) : fs::path();
    // songs/<collection>/<Artist>/<Title>.tex: two parts below the collection.
    if (!collection || std::distance(relative.begin(), relative.end()) != 2)
        return std::unexpected("The song is not in an artist folder of a collection.");
    if (!plainFolderName(folder))
        return std::unexpected("\"" + std::string(folder) +
                               "\" is not a folder name of letters and digits.");
    const std::string oldFolder = utf8(relative.parent_path());
    if (oldFolder == folder)
        return std::unexpected("The song is in " + oldFolder + " already.");

    MovePlan plan;
    const std::string title = utf8(songPath.stem());
    plan.oldName = oldFolder + "/" + title;
    plan.newName = std::string(folder) + "/" + title;
    const fs::path newDir = collectionDir / fromUtf8(folder);
    plan.files.push_back({songPath, newDir / songPath.filename()});
    for (const auto& score : ownScores(songbookRoot, songPath, songText))
        plan.files.push_back({score, newDir / score.filename()});
    for (const Rename& rename : plan.files) {
        std::error_code ec;
        if (fs::exists(rename.to, ec))
            return std::unexpected(utf8(rename.to.lexically_relative(songbookRoot)) +
                                   " exists already.");
    }
    plan.songText = retargetScores(songText, oldFolder, folder);
    return plan;
}

} // namespace zub::songfiles
