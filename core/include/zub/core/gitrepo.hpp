#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>
#include <zub/core/converter.hpp>

// Publishing a song library with git: commit and push, download (pull), history, the committed
// text of a file. The app runs the commands (core starts no processes) with LC_ALL=C and
// GIT_TERMINAL_PROMPT=0, and hands their output to the parsers here. Paths are relative to the
// repository's top level (the library folder must be that), '/' separated, UTF-8.
// Every command starts with `-C <root> -c core.quotePath=false -c protocol.ext.allow=never
// --literal-pathspecs`: names stay unquoted, no external transports, paths are never globs.
// No command forces anything (no --force, no merge or rebase: only fast-forward pulls).
namespace zub::git {

// ---- Commands ----

// `git status` in porcelain v2 with -z and the branch header (input of parseStatus). Submodules
// are ignored; --no-optional-locks: the status never writes the index.
converter::Command statusCommand(const std::filesystem::path& root);
// `git add -A -- <paths>`: stages additions, changes and removals of exactly these paths.
converter::Command addCommand(const std::filesystem::path& root,
                              const std::vector<std::string>& paths);
// `git commit -m <message> -- <paths>`: commits only these paths, whatever else is staged.
converter::Command commitCommand(const std::filesystem::path& root, const std::string& message,
                                 const std::vector<std::string>& paths);
// `git push`, or `git push -u origin HEAD` when the branch has no upstream yet. Never forced.
converter::Command pushCommand(const std::filesystem::path& root, bool hasUpstream);
// `git fetch --quiet`: downloads the remote's commits without touching the files.
converter::Command fetchCommand(const std::filesystem::path& root);
// `git merge --ff-only @{u}`: moves the branch to its upstream (after a fetch) or refuses.
converter::Command mergeFastForwardCommand(const std::filesystem::path& root);
// `git pull --ff-only --no-rebase` (no pull.rebase setting turns it into a rebase): refuses (PullProblem::Diverged) instead of merging.
converter::Command pullCommand(const std::filesystem::path& root);
// `git show HEAD:<path>`: the committed text of a file (stdout, raw bytes).
converter::Command showCommand(const std::filesystem::path& root, const std::string& path);
// `git show <revision>:<path>`: the file as it was in a commit ("<hash>", "<hash>^", "HEAD"; a
// revision starting with '-' is taken as HEAD). Fails when the file is not in that commit.
converter::Command showAtCommand(const std::filesystem::path& root, const std::string& revision,
                                 const std::string& path);
// The newest `count` commits, output for parseLog.
converter::Command logCommand(const std::filesystem::path& root, int count);
// `git init --quiet`.
converter::Command initCommand(const std::filesystem::path& root);
// `git remote add origin -- <url>`: the `--` makes a url starting with '-' an argument, not an
// option.
converter::Command addRemoteCommand(const std::filesystem::path& root, const std::string& url);
// `git config --get <key>` (exit code 1 and no output when unset) and `git config <key> <value>`
// in the repository's own config, never --global.
converter::Command configGetCommand(const std::filesystem::path& root, const std::string& key);
converter::Command configSetCommand(const std::filesystem::path& root, const std::string& key,
                                    const std::string& value);

// ---- Status ----

struct Change {
    enum class Kind { Added, Modified, Deleted, Renamed, Untracked, Conflict };
    std::string path;    // the new path for a rename
    std::string oldPath; // only for a rename
    Kind kind = Kind::Modified;
};

struct Status {
    std::string branch;                // empty when unknown
    bool detached = false;             // HEAD is no branch
    bool initial = false;              // no commit yet
    std::optional<std::string> upstream; // e.g. "origin/main"
    int ahead = 0;                     // commits not pushed (0 without an upstream)
    int behind = 0;                    // commits not downloaded (as of the last fetch)
    std::vector<Change> changes;       // staged and unstaged together, one entry per path

    bool hasConflicts() const;
};

// Output of statusCommand. Ignored files are left out; malformed records are skipped.
Status parseStatus(std::string_view porcelainV2Z);

// ---- What a changed file is, for the list the user ticks ----

enum class Group { Songs, Songbooks, Other };

struct Item {
    Group group = Group::Other;
    std::string name; // "Artist/Title", a score's or a book's name, or the path
    bool checkedByDefault = false;
    bool isWishList = false; // wishes.txt: the app shows its own (translated) name
};

// songs/<collection>/<Artist>/<Title>.tex: Songs, "Artist/Title"; any .ly under songs/: Songs,
// the file name without ".ly"; wishes.txt at the top: Songs, "wishes.txt", checked by default,
// isWishList; a .tex under songbooks/ (or the older projects/): Songbooks, the
// file name without ".tex"; other files there: Songbooks, the path below songbooks/. Everything
// else: Other, the path, not checked.
Item classify(std::string_view path);

// A commit message for the selected changes: just names, comma separated. The songs' titles
// (a score by its name; more than 5 songs: "7 songs"), then the books' names, then "wishlist"
// for wishes.txt, then "other files" only when nothing else is selected. Empty input gives "".
// `songTitle` (optional) gives a song's title from its path ("Our Last Summer" rather than the
// file name "OurLastSummer"); "" falls back to the file name (a deleted song).
std::string suggestMessage(const std::vector<Change>& selected,
                           const std::function<std::string(std::string_view path)>& songTitle = {});

// ---- History ----

struct Commit {
    std::string hash; // abbreviated
    std::string author;
    std::chrono::sys_seconds time;
    std::string subject;
    std::vector<std::string> files;
};

// Output of logCommand, newest first. Records start with \x1e, fields are separated by \x1f,
// then come an empty line and one file name per line. Malformed records are skipped.
std::vector<Commit> parseLog(std::string_view log);

// ---- Why a push or a pull failed (git's stderr under LC_ALL=C) ----

enum class PushProblem { None, Rejected, Login, Unreachable, Other };
enum class PullProblem { None, Diverged, LocalChanges, Login, Unreachable, Other };

// Rejected: the remote has newer commits; Login: no access (keys, password, unknown repository).
// Empty text gives None; any other text Other, so a caller that asks only after a failure and got
// empty stderr should treat None as Other.
PushProblem pushProblem(std::string_view stderrText);
// Unreachable: no connection to the remote (host, network, refused). Also reads the failure of
// `merge --ff-only`.
// Diverged: local and remote both have new commits; LocalChanges: files that the download would
// overwrite are changed here.
PullProblem pullProblem(std::string_view stderrText);

// ---- Repository ----

// Is there a `.git` (folder, or file for a worktree) in root? Never throws.
bool isRepository(const std::filesystem::path& root);
bool isRepository(const std::filesystem::path& root, std::error_code& ec);
// A merge, cherry-pick, revert or rebase is unfinished (.git is a folder with MERGE_HEAD,
// CHERRY_PICK_HEAD, REVERT_HEAD, rebase-merge or rebase-apply). Never throws.
bool operationInProgress(const std::filesystem::path& root);
// When the remote was last asked (modification time of .git/FETCH_HEAD); none if never.
std::optional<std::filesystem::file_time_type> lastFetch(const std::filesystem::path& root);

} // namespace zub::git
