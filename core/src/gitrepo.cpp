#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <fstream>
#include <iterator>
#include <functional>
#include <zub/core/gitrepo.hpp>

namespace zub::git {

namespace {
std::string utf8(const std::filesystem::path& p) {
    const auto u8 = p.generic_u8string(); // never string(): Windows' ANSI code page throws
    return {u8.begin(), u8.end()};
}

std::filesystem::path pathFromUtf8(std::string_view text) {
    return std::filesystem::path{std::u8string(text.begin(), text.end())};
}

converter::Command gitCommand(const std::filesystem::path& root, std::vector<std::string> rest) {
    converter::Command command{"git",
                               {"-C", utf8(root), "-c", "core.quotePath=false", "-c",
                                "protocol.ext.allow=never", "--literal-pathspecs"}};
    command.arguments.insert(command.arguments.end(), std::make_move_iterator(rest.begin()),
                             std::make_move_iterator(rest.end()));
    return command;
}

void appendPaths(std::vector<std::string>& arguments, const std::vector<std::string>& paths) {
    arguments.emplace_back("--");
    arguments.insert(arguments.end(), paths.begin(), paths.end());
}

// The text after `count` spaces, or nullopt when there are fewer.
std::optional<std::string_view> afterSpaces(std::string_view text, int count) {
    for (int i = 0; i < count; ++i) {
        const auto space = text.find(' ');
        if (space == std::string_view::npos)
            return std::nullopt;
        text.remove_prefix(space + 1);
    }
    return text;
}

bool hasSuffix(std::string_view text, std::string_view suffix) {
    return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix;
}

bool startsWith(std::string_view text, std::string_view prefix) {
    return text.substr(0, prefix.size()) == prefix;
}

std::string_view fileName(std::string_view path) {
    const auto slash = path.rfind('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

std::vector<std::string_view> split(std::string_view text, char separator) {
    std::vector<std::string_view> parts;
    while (true) {
        const auto at = text.find(separator);
        parts.push_back(text.substr(0, at));
        if (at == std::string_view::npos)
            break;
        text.remove_prefix(at + 1);
    }
    return parts;
}

bool containsAny(std::string_view text, std::initializer_list<std::string_view> needles) {
    return std::ranges::any_of(needles,
                               [&](std::string_view n) { return text.find(n) != text.npos; });
}

std::optional<int> parseInt(std::string_view text) {
    int value = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || ptr != text.data() + text.size())
        return std::nullopt;
    return value;
}

Change::Kind kindOf(std::string_view xy) {
    if (xy.find('A') != std::string_view::npos)
        return Change::Kind::Added;
    if (xy.find('D') != std::string_view::npos)
        return Change::Kind::Deleted;
    return Change::Kind::Modified;
}
} // namespace

converter::Command statusCommand(const std::filesystem::path& root) {
    return gitCommand(root, {"--no-optional-locks", "status", "--porcelain=v2", "-z", "--branch",
                             "--untracked-files=all", "--ignore-submodules=dirty"});
}

converter::Command addCommand(const std::filesystem::path& root,
                              const std::vector<std::string>& paths) {
    std::vector<std::string> rest{"add", "-A"};
    appendPaths(rest, paths);
    return gitCommand(root, std::move(rest));
}

converter::Command commitCommand(const std::filesystem::path& root, const std::string& message,
                                 const std::vector<std::string>& paths) {
    std::vector<std::string> rest{"commit", "-m", message};
    appendPaths(rest, paths);
    return gitCommand(root, std::move(rest));
}

converter::Command pushCommand(const std::filesystem::path& root, bool hasUpstream) {
    if (hasUpstream)
        return gitCommand(root, {"push"});
    return gitCommand(root, {"push", "-u", "origin", "HEAD"});
}

converter::Command fetchCommand(const std::filesystem::path& root) {
    return gitCommand(root, {"fetch", "--quiet"});
}

converter::Command mergeFastForwardCommand(const std::filesystem::path& root) {
    return gitCommand(root, {"merge", "--ff-only", "@{u}"});
}

converter::Command pullCommand(const std::filesystem::path& root) {
    return gitCommand(root, {"pull", "--ff-only", "--no-rebase"});
}

converter::Command showCommand(const std::filesystem::path& root, const std::string& path) {
    return showAtCommand(root, "HEAD", path);
}

converter::Command showAtCommand(const std::filesystem::path& root, const std::string& revision,
                                 const std::string& path) {
    // A revision starting with '-' would be an option: never one of ours (hashes, HEAD), refused.
    const std::string safe = revision.empty() || revision.front() == '-' ? "HEAD" : revision;
    return gitCommand(root, {"show", safe + ":" + path});
}

namespace {
bool isHash(std::string_view text) {
    return text.size() >= 7 && text.size() <= 64 &&
           std::ranges::all_of(text, [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}
} // namespace

converter::Command submoduleHeadCommand(const std::filesystem::path& root,
                                        const std::string& path) {
    return gitCommand(root / pathFromUtf8(path), {"rev-parse", "HEAD"});
}

converter::Command submoduleLogCommand(const std::filesystem::path& root, const std::string& path,
                                       const std::string& from, const std::string& to) {
    // Not hashes: an empty range (HEAD..HEAD), never an option or a revision expression.
    const std::string range = isHash(from) && isHash(to) ? from + ".." + to : "HEAD..HEAD";
    return gitCommand(root / pathFromUtf8(path),
                      {"log", "--no-decorate", "--format=%h %s", range, "--"});
}

converter::Command logCommand(const std::filesystem::path& root, int count) {
    return gitCommand(root, {"log", "-n", std::to_string(count), "--no-renames", "--name-only",
                             "--format=%x1e%h%x1f%an%x1f%at%x1f%s"});
}

converter::Command initCommand(const std::filesystem::path& root) {
    return gitCommand(root, {"init", "--quiet"});
}

converter::Command addRemoteCommand(const std::filesystem::path& root, const std::string& url) {
    return gitCommand(root, {"remote", "add", "origin", "--", url});
}

converter::Command configGetCommand(const std::filesystem::path& root, const std::string& key) {
    return gitCommand(root, {"config", "--get", key});
}

converter::Command configSetCommand(const std::filesystem::path& root, const std::string& key,
                                    const std::string& value) {
    return gitCommand(root, {"config", key, value});
}

bool Status::hasConflicts() const {
    return std::ranges::any_of(changes,
                               [](const Change& c) { return c.kind == Change::Kind::Conflict; });
}

namespace {
Change makeChange(std::string path, Change::Kind kind, std::string oldPath = {}) {
    Change change;
    change.path = std::move(path);
    change.oldPath = std::move(oldPath);
    change.kind = kind;
    return change;
}
} // namespace

Status parseStatus(std::string_view text) {
    Status status;
    const auto records = split(text, '\0');
    for (std::size_t i = 0; i < records.size(); ++i) {
        const std::string_view record = records[i];
        if (record.size() < 2)
            continue;
        if (startsWith(record, "# ")) {
            if (const auto v = record.substr(2); startsWith(v, "branch.oid ")) {
                status.initial = v.substr(11) == "(initial)";
            } else if (startsWith(v, "branch.head ")) {
                const auto name = v.substr(12);
                if (name == "(detached)")
                    status.detached = true;
                else
                    status.branch = std::string(name);
            } else if (startsWith(v, "branch.upstream ")) {
                status.upstream = std::string(v.substr(16));
            } else if (startsWith(v, "branch.ab ")) {
                const auto parts = split(v.substr(10), ' ');
                if (parts.size() == 2 && parts[0].starts_with('+') && parts[1].starts_with('-')) {
                    status.ahead = parseInt(parts[0].substr(1)).value_or(0);
                    status.behind = parseInt(parts[1].substr(1)).value_or(0);
                }
            }
            continue;
        }
        if (record.size() < 4 || record[1] != ' ')
            continue;
        switch (record[0]) {
        case '1': {
            const auto path = afterSpaces(record, 8);
            if (path && !path->empty()) {
                Change change = makeChange(std::string(*path), kindOf(record.substr(2, 2)));
                // "1 XY S<c><m><u> mH mI mW hH hI path": a submodule; hH is the pinned commit.
                const auto fields = split(record, ' ');
                if (fields.size() > 7 && fields[2].starts_with('S')) {
                    change.submodule = true;
                    change.pinned = std::string(fields[6]);
                }
                status.changes.push_back(std::move(change));
            }
            break;
        }
        case '2': {
            const auto path = afterSpaces(record, 9);
            if (i + 1 >= records.size()) // the old path is missing: skip
                break;
            const auto oldPath = records[++i];
            if (path && !path->empty() && !oldPath.empty())
                status.changes.push_back(makeChange(std::string(*path), Change::Kind::Renamed,
                                                    std::string(oldPath)));
            break;
        }
        case 'u': {
            const auto path = afterSpaces(record, 10);
            if (path && !path->empty())
                status.changes.push_back(makeChange(std::string(*path), Change::Kind::Conflict));
            break;
        }
        case '?':
            status.changes.push_back(
                makeChange(std::string(record.substr(2)), Change::Kind::Untracked));
            break;
        default: // "!" ignored, anything else unknown
            break;
        }
    }
    return status;
}

Item classify(std::string_view path) {
    if (path == "wishes.txt")
        return {Group::Songs, "wishes.txt", true, true};
    const auto parts = split(path, '/');
    if (parts.size() >= 2 && parts[0] == "songs") {
        if (hasSuffix(path, ".ly") && !fileName(path).empty())
            return {Group::Songs, std::string(fileName(path).substr(0, fileName(path).size() - 3)),
                    true};
        if (parts.size() >= 4 && hasSuffix(path, ".tex")) {
            const auto title = parts.back();
            return {Group::Songs,
                    std::string(parts[parts.size() - 2]) + "/" +
                        std::string(title.substr(0, title.size() - 4)),
                    true};
        }
    }
    if (parts.size() >= 2 && (parts[0] == "songbooks" || parts[0] == "projects")) {
        if (hasSuffix(path, ".tex")) {
            const auto name = fileName(path);
            return {Group::Songbooks, std::string(name.substr(0, name.size() - 4)), true};
        }
        return {Group::Songbooks, std::string(path.substr(parts[0].size() + 1)), true};
    }
    return {Group::Other, std::string(path), false};
}

std::string suggestMessage(const std::vector<Change>& selected,
                           const std::function<std::string(std::string_view path)>& songTitle) {
    std::vector<std::string> songs; // titles, no duplicates
    std::vector<std::string> books;
    bool wishes = false;
    bool other = false;
    const auto push = [](std::vector<std::string>& to, const std::string& name) {
        if (std::ranges::find(to, name) == to.end())
            to.push_back(name);
    };
    std::vector<std::string> submodules;
    for (const Change& change : selected) {
        if (change.submodule) {
            push(submodules, change.path + " submodule");
            continue;
        }
        const Item item = classify(change.path);
        if (item.isWishList)
            wishes = true;
        else if (item.group == Group::Songs) {
            std::string title = songTitle && change.path.ends_with(".tex")
                                    ? songTitle(change.path)
                                    : std::string();
            push(songs, title.empty() ? std::string(fileName(item.name)) : std::move(title));
        }
        else if (item.group == Group::Songbooks)
            push(books, item.name);
        else
            other = true;
    }
    std::vector<std::string> parts;
    if (songs.size() > 5)
        parts.push_back(std::to_string(songs.size()) + " songs");
    else
        parts.insert(parts.end(), songs.begin(), songs.end());
    parts.insert(parts.end(), books.begin(), books.end());
    if (wishes)
        parts.emplace_back("wishlist");
    parts.insert(parts.end(), submodules.begin(), submodules.end());
    if (other && parts.empty())
        parts.emplace_back("other files");
    std::string result;
    for (const auto& part : parts)
        result += (result.empty() ? "" : ", ") + part;
    return result;
}

std::vector<Commit> parseLog(std::string_view log) {
    std::vector<Commit> commits;
    const auto records = split(log, '\x1e');
    for (std::size_t r = 1; r < records.size(); ++r) { // [0] is what precedes the first record
        std::string_view record = records[r];
        const auto eol = record.find('\n');
        const auto header = split(record.substr(0, eol), '\x1f');
        if (header.size() < 4)
            continue;
        long long seconds = 0;
        const auto [ptr, ec] =
            std::from_chars(header[2].data(), header[2].data() + header[2].size(), seconds);
        if (ec != std::errc{} || ptr != header[2].data() + header[2].size())
            continue;
        Commit commit;
        commit.hash = std::string(header[0]);
        commit.author = std::string(header[1]);
        commit.time = std::chrono::sys_seconds{std::chrono::seconds{seconds}};
        for (std::size_t i = 3; i < header.size(); ++i) // a subject never has \x1f; keep it anyway
            commit.subject += (i > 3 ? "\x1f" : "") + std::string(header[i]);
        if (eol != std::string_view::npos) {
            for (std::string_view line : split(record.substr(eol + 1), '\n')) {
                if (!line.empty() && line.back() == '\r')
                    line.remove_suffix(1);
                if (!line.empty())
                    commit.files.emplace_back(line);
            }
        }
        commits.push_back(std::move(commit));
    }
    return commits;
}

namespace {
constexpr std::initializer_list<std::string_view> kLoginTexts{
    "Permission denied",
    "Authentication failed",
    "could not read Username",
    "terminal prompts disabled",
    "Repository not found",
    "Could not read from remote repository",
    "Host key verification failed"};
constexpr std::initializer_list<std::string_view> kUnreachableTexts{
    "Could not resolve host", "Connection timed out", "Connection refused", "unable to access"};
}

PushProblem pushProblem(std::string_view text) {
    if (text.empty())
        return PushProblem::None;
    if (containsAny(text, {"[rejected]", "non-fast-forward", "fetch first"}))
        return PushProblem::Rejected;
    if (containsAny(text, kLoginTexts))
        return PushProblem::Login;
    if (containsAny(text, kUnreachableTexts))
        return PushProblem::Unreachable;
    return PushProblem::Other;
}

PullProblem pullProblem(std::string_view text) {
    if (text.empty())
        return PullProblem::None;
    if (containsAny(text, {"Not possible to fast-forward", "Diverging branches can't be",
                           "fatal: Need to specify how to reconcile"}))
        return PullProblem::Diverged;
    if (containsAny(text,
                    {"would be overwritten by merge", "Please commit your changes or stash them"}))
        return PullProblem::LocalChanges;
    if (containsAny(text, kLoginTexts))
        return PullProblem::Login;
    if (containsAny(text, kUnreachableTexts))
        return PullProblem::Unreachable;
    return PullProblem::Other;
}

bool isRepository(const std::filesystem::path& root, std::error_code& ec) {
    return std::filesystem::exists(root / ".git", ec) && !ec;
}

bool operationInProgress(const std::filesystem::path& root) {
    std::error_code ec;
    const auto git = root / ".git";
    if (!std::filesystem::is_directory(git, ec) || ec)
        return false;
    for (const char* name :
         {"MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD", "rebase-merge", "rebase-apply"}) {
        ec.clear();
        if (std::filesystem::exists(git / name, ec) && !ec)
            return true;
    }
    return false;
}

std::optional<std::filesystem::file_time_type> lastFetch(const std::filesystem::path& root) {
    std::error_code ec;
    const auto time = std::filesystem::last_write_time(root / ".git" / "FETCH_HEAD", ec);
    if (ec)
        return std::nullopt;
    return time;
}

bool isRepository(const std::filesystem::path& root) {
    std::error_code ec;
    return isRepository(root, ec);
}

namespace {

std::string lower(std::string_view text) {
    std::string out(text);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::string_view trim(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t'))
        text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r'))
        text.remove_suffix(1);
    return text;
}

// A config value without quotes, escapes and a trailing comment.
std::string configValue(std::string_view raw) {
    std::string value;
    bool quoted = false;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        const char c = raw[i];
        if (c == '"') {
            quoted = !quoted;
        } else if (c == '\\' && i + 1 < raw.size()) {
            value += raw[++i];
        } else if (!quoted && (c == '#' || c == ';')) {
            break;
        } else {
            value += c;
        }
    }
    return std::string(trim(value));
}

bool isBoolean(std::string_view value) {
    const std::string v = lower(value);
    return v.empty() || v == "true" || v == "false" || v == "yes" || v == "no" || v == "on" ||
           v == "off" || v == "1" || v == "0";
}

bool risky(const std::string& section, bool hasSub, const std::string& key,
           const std::string& value) {
    if (section == "core" && !hasSub) {
        if (key == "fsmonitor")
            return !isBoolean(value);
        return key == "hookspath" || key == "sshcommand" || key == "askpass" ||
               key == "gitproxy" || key == "worktree" || key == "alternaterefscommand";
    }
    if (section == "credential")
        return key == "helper";
    if (section == "filter")
        return hasSub && (key == "clean" || key == "smudge" || key == "process");
    if (section == "diff")
        return hasSub ? key == "textconv" || key == "command" : key == "external";
    if (section == "merge")
        return hasSub && key == "driver";
    if (section == "gpg")
        return key == "program";
    if (section == "remote")
        return hasSub && (key == "uploadpack" || key == "receivepack");
    if (section == "include")
        return !hasSub && key == "path";
    if (section == "includeif")
        return hasSub && key == "path";
    if (section == "submodule")
        return hasSub && key == "update" && value.starts_with('!');
    return false;
}

} // namespace

std::vector<std::string> configRisks(std::string_view config) {
    std::vector<std::string> risks;
    std::string section;
    std::string sub;
    bool hasSub = false;
    std::vector<std::string_view> lines = split(config, '\n');
    for (std::size_t n = 0; n < lines.size(); ++n) {
        std::string_view line = trim(lines[n]);
        if (!line.empty() && line.front() == '[') {
            const auto close = line.find(']');
            if (close == std::string_view::npos)
                continue;
            std::string_view header = trim(line.substr(1, close - 1));
            line = trim(line.substr(close + 1)); // a key may follow on the same line
            hasSub = false;
            sub.clear();
            if (const auto quote = header.find('"'); quote != std::string_view::npos) {
                section = lower(trim(header.substr(0, quote)));
                std::string_view rest = header.substr(quote + 1);
                if (!rest.empty() && rest.back() == '"')
                    rest.remove_suffix(1);
                sub = configValue(std::string("\"") + std::string(rest) + "\"");
                hasSub = true;
            } else if (const auto dot = header.find('.'); dot != std::string_view::npos) {
                section = lower(header.substr(0, dot)); // [section.sub]: the old spelling
                sub = lower(header.substr(dot + 1));
                hasSub = true;
            } else {
                section = lower(header);
            }
        }
        if (line.empty() || line.front() == '#' || line.front() == ';' || section.empty())
            continue;
        const auto equals = line.find('=');
        const std::string key = lower(trim(line.substr(0, equals)));
        if (key.empty() || !std::isalpha(static_cast<unsigned char>(key.front())))
            continue;
        std::string raw =
            equals == std::string_view::npos ? std::string() : std::string(line.substr(equals + 1));
        // A value continued on the next line ("...\" at the end).
        while (!raw.empty() && raw.back() == '\\' && n + 1 < lines.size()) {
            raw.pop_back();
            raw += std::string(trim(lines[++n]));
        }
        if (!risky(section, hasSub, key, configValue(raw)))
            continue;
        std::string name = section + (hasSub ? "." + sub : std::string()) + "." + key;
        if (std::ranges::find(risks, name) == risks.end())
            risks.push_back(std::move(name));
    }
    return risks;
}

std::vector<std::string> repositoryRisks(const std::filesystem::path& root) {
    std::vector<std::string> risks;
    std::error_code ec;
    const auto git = root / ".git";
    if (!std::filesystem::exists(git, ec) || ec)
        return risks;
    if (!std::filesystem::is_directory(git, ec) || ec) {
        risks.emplace_back(".git is a link to another folder");
        return risks;
    }
    if (std::ifstream file(git / "config", std::ios::binary); file) {
        const std::string text((std::istreambuf_iterator<char>(file)),
                               std::istreambuf_iterator<char>());
        risks = configRisks(text);
    } else if (std::filesystem::exists(git / "config", ec)) {
        risks.emplace_back("config unreadable");
    }
    // The submodules' repositories (nested ones too): git reads their config when it looks
    // into them (the moved pin's commits).
    std::vector<std::string> modules;
    const auto modulesDir = git / "modules";
    for (std::filesystem::recursive_directory_iterator it(modulesDir, ec), end; !ec && it != end;
         it.increment(ec)) {
        if (it->path().filename() != "config" || it.depth() == 0)
            continue;
        std::error_code typeError;
        if (!it->is_regular_file(typeError))
            continue;
        std::ifstream file(it->path(), std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(file)),
                               std::istreambuf_iterator<char>());
        const auto name = it->path().parent_path().lexically_relative(modulesDir).generic_u8string();
        for (const auto& risk : configRisks(text)) {
            // git writes core.worktree into every submodule's config itself; the app only reads
            // there (rev-parse, log), where the work tree's place does not matter.
            if (risk != "core.worktree")
                modules.push_back("submodule " + std::string(name.begin(), name.end()) + ": " +
                                  risk);
        }
    }
    std::ranges::sort(modules);
    risks.insert(risks.end(), modules.begin(), modules.end());
    std::vector<std::string> hooks;
    for (std::filesystem::directory_iterator it(git / "hooks", ec), end; !ec && it != end;
         it.increment(ec)) {
        const auto name = it->path().filename().u8string();
        const std::string text(name.begin(), name.end());
        std::error_code typeError;
        if (!text.ends_with(".sample") && !it->is_directory(typeError))
            hooks.push_back("hook " + text);
    }
    std::ranges::sort(hooks);
    risks.insert(risks.end(), hooks.begin(), hooks.end());
    return risks;
}

} // namespace zub::git
