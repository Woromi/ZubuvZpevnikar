#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <zub/core/gitrepo.hpp>

#include "Unique.hpp"

using namespace std::literals;
namespace g = zub::git;
using Kind = g::Change::Kind;

namespace {
std::string data(const char* name) {
    std::ifstream in(std::filesystem::path(ZUB_TEST_DATA_DIR) / "git" / name, std::ios::binary);
    REQUIRE(in);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

g::Change change(std::string path, Kind kind) {
    g::Change c;
    c.path = std::move(path);
    c.kind = kind;
    return c;
}
} // namespace

TEST_CASE("git status: branch headers", "[git]") {
    auto s = g::parseStatus(data("status-clean.bin"));
    CHECK(s.branch == "main");
    CHECK(s.upstream == "origin/main");
    CHECK(s.ahead == 0);
    CHECK(s.behind == 0);
    CHECK(s.changes.empty());
    CHECK_FALSE(s.initial);
    CHECK_FALSE(s.detached);

    s = g::parseStatus(data("status-ahead.bin"));
    CHECK(s.ahead == 2);
    CHECK(s.behind == 0);
    s = g::parseStatus(data("status-behind.bin"));
    CHECK(s.ahead == 0);
    CHECK(s.behind == 1);
    s = g::parseStatus(data("status-diverged.bin"));
    CHECK(s.ahead == 2);
    CHECK(s.behind == 1);

    s = g::parseStatus(data("status-noupstream.bin"));
    CHECK(s.branch == "main");
    CHECK_FALSE(s.upstream);
    s = g::parseStatus(data("status-initial.bin"));
    CHECK(s.initial);
    CHECK(s.branch == "main");
    s = g::parseStatus(data("status-detached.bin"));
    CHECK(s.detached);
    CHECK(s.branch.empty());
}

TEST_CASE("git status: changes", "[git]") {
    auto s = g::parseStatus(data("status-untracked.bin"));
    REQUIRE(s.changes.size() == 3);
    CHECK(s.changes[0].path == "name with spaces.txt");
    CHECK(s.changes[1].path == "songs/chords/Jolene/New Song.tex");
    CHECK(s.changes[2].path == "songs/chords/Žák/Píseň č. 1.tex");
    for (const auto& c : s.changes)
        CHECK(c.kind == Kind::Untracked);

    s = g::parseStatus(data("status-deleted.bin"));
    REQUIRE(s.changes.size() == 4);
    CHECK(s.changes[0].path == "songs/chords/Jolene/Two Words.tex");
    CHECK(s.changes[0].kind == Kind::Deleted);

    s = g::parseStatus(data("status-rename.bin"));
    REQUIRE(s.changes.size() == 1);
    CHECK(s.changes[0].kind == Kind::Renamed);
    CHECK(s.changes[0].path == "songs/chords/Jolene/Renamed Song.tex");
    CHECK(s.changes[0].oldPath == "songs/chords/Jolene/Two Words.tex");

    s = g::parseStatus(data("status-added.bin"));
    REQUIRE(s.changes.size() == 4);
    CHECK(s.changes[0].kind == Kind::Added);
    CHECK(s.changes[1].kind == Kind::Modified);
    CHECK(s.changes[3].path == "songs/chords/Žák/Píseň č. 1.tex");

    s = g::parseStatus(data("status-conflict.bin"));
    REQUIRE(s.changes.size() == 1);
    CHECK(s.changes[0].kind == Kind::Conflict);
    CHECK(s.changes[0].path == "f.txt");
    CHECK(s.hasConflicts());
    CHECK_FALSE(g::parseStatus(data("status-untracked.bin")).hasConflicts());
}

TEST_CASE("git status: ignored files and malformed input", "[git]") {
    const auto s = g::parseStatus("# branch.head main\0! ignored.txt\0? a b.tex\0"sv);
    REQUIRE(s.changes.size() == 1);
    CHECK(s.changes[0].path == "a b.tex");

    CHECK(g::parseStatus("").changes.empty());
    CHECK(g::parseStatus("\0\0\0"sv).changes.empty());
    CHECK(g::parseStatus("1 M.\0"sv).changes.empty());
    CHECK(g::parseStatus("2 R. N... 1 1 1 a b R100 new\0"sv).changes.empty()); // old path missing
    CHECK(g::parseStatus("u UU\0? \0# branch.ab +x -y\0# branch.ab\0#\0x"sv).changes.size() == 0);
    CHECK(g::parseStatus("# branch.ab +x -y\0"sv).ahead == 0);
}

TEST_CASE("git classify", "[git]") {
    auto item = g::classify("songs/chords/Žák/Píseň č. 1.tex");
    CHECK(item.group == g::Group::Songs);
    CHECK(item.name == "Žák/Píseň č. 1");
    CHECK(item.checkedByDefault);

    item = g::classify("songs/tinwhistle/Jolene/Jolene.tex");
    CHECK(item.name == "Jolene/Jolene");
    item = g::classify("songs/chords/Jolene/JoleneIntro.ly");
    CHECK(item.group == g::Group::Songs);
    CHECK(item.name == "JoleneIntro");

    item = g::classify("songbooks/tabory/2025/tabor2025.tex");
    CHECK(item.group == g::Group::Songbooks);
    CHECK(item.name == "tabor2025");
    CHECK(item.checkedByDefault);
    item = g::classify("projects/velky.tex");
    CHECK(item.group == g::Group::Songbooks);
    CHECK(item.name == "velky");
    item = g::classify("songbooks/velky/build.sh");
    CHECK(item.group == g::Group::Songbooks);
    CHECK(item.name == "velky/build.sh");

    item = g::classify("wishes.txt");
    CHECK(item.group == g::Group::Songs);
    CHECK(item.name == "wishes.txt");
    CHECK(item.checkedByDefault);
    CHECK(item.isWishList);
    CHECK_FALSE(g::classify("songs/chords/A/B.tex").isWishList);

    item = g::classify("README.md");
    CHECK(item.group == g::Group::Other);
    CHECK(item.name == "README.md");
    CHECK_FALSE(item.checkedByDefault);
    item = g::classify("songs/chords/notes.txt");
    CHECK(item.group == g::Group::Other);
    CHECK(item.name == "songs/chords/notes.txt");
    CHECK(g::classify("").group == g::Group::Other);
    CHECK(g::classify("songs/").group == g::Group::Other);
}

TEST_CASE("git suggestMessage", "[git]") {
    CHECK(g::suggestMessage({}).empty());
    CHECK(g::suggestMessage({change("songs/chords/A/B.tex", Kind::Untracked)}) == "B");
    CHECK(g::suggestMessage({change("songs/chords/A/B.tex", Kind::Deleted),
                             change("songs/chords/C/D.tex", Kind::Modified)}) == "B, D");
    CHECK(g::suggestMessage({change("songs/chords/Jolene/Jolene.tex", Kind::Modified),
                             change("songs/chords/Jolene/JoleneIntro.ly", Kind::Modified)}) ==
          "Jolene, JoleneIntro");
    CHECK(g::suggestMessage({change("songs/chords/A/B.tex", Kind::Modified),
                             change("songs/tinwhistle/A/B.tex", Kind::Modified)}) == "B");
    std::vector<g::Change> five;
    for (const char* t : {"a", "b", "c", "d", "e"})
        five.push_back(change("songs/chords/X/"s + t + ".tex", Kind::Added));
    CHECK(g::suggestMessage(five) == "a, b, c, d, e");
    five.push_back(change("songs/chords/X/f.tex", Kind::Added));
    five.push_back(change("songs/chords/X/g.tex", Kind::Added));
    five.push_back(change("songbooks/velkyzpevnik.tex", Kind::Modified));
    five.push_back(change("wishes.txt", Kind::Modified));
    CHECK(g::suggestMessage(five) == "7 songs, velkyzpevnik, wishlist");
    CHECK(g::suggestMessage({change("wishes.txt", Kind::Modified),
                             change("songbooks/a.tex", Kind::Modified),
                             change("songs/chords/A/B.tex", Kind::Modified)}) ==
          "B, a, wishlist");
    CHECK(g::suggestMessage({change("README.md", Kind::Modified)}) == "other files");
    CHECK(g::suggestMessage({change("README.md", Kind::Modified),
                             change("wishes.txt", Kind::Modified)}) == "wishlist");
    // Titles from the library when known, the file name otherwise (a deleted song).
    const auto title = [](std::string_view path) {
        return path == "songs/chords/Abba/OurLastSummer.tex" ? std::string("Our Last Summer")
                                                             : std::string();
    };
    CHECK(g::suggestMessage({change("songs/chords/Abba/OurLastSummer.tex", Kind::Modified),
                             change("songs/chords/X/Gone.tex", Kind::Deleted),
                             change("songs/chords/Abba/OurLastSummerIntro.ly", Kind::Modified)},
                            title) == "Our Last Summer, Gone, OurLastSummerIntro");
}

TEST_CASE("git parseLog", "[git]") {
    const auto commits = g::parseLog(data("log.txt"));
    REQUIRE(commits.size() == 4);
    CHECK(commits[0].subject == "two");
    CHECK(commits[0].author == "Tomáš Čech");
    CHECK(commits[0].time.time_since_epoch().count() > 1'700'000'000);
    CHECK(commits[0].hash.size() >= 7);
    REQUIRE(commits[0].files.size() == 1);
    CHECK(commits[0].files[0] == "songs/chords/Jolene/Jolene.tex");
    CHECK(commits[2].subject == "Úpravy, čeština ěščř");
    CHECK(commits[3].subject == "První verze");
    CHECK(commits[3].files ==
          std::vector<std::string>{"songbooks/velky.tex", "songs/chords/Jolene/Jolene.tex"});

    const auto one = g::parseLog("\x1e" "abc\x1f" "Me\x1f" "100\x1f" "Hi: there\n\na b/c.tex\n");
    REQUIRE(one.size() == 1);
    CHECK(one[0].subject == "Hi: there");
    CHECK(one[0].time.time_since_epoch().count() == 100);
    CHECK(one[0].files == std::vector<std::string>{"a b/c.tex"});

    // a commit without files (e.g. empty merge), malformed records
    const auto two = g::parseLog("\x1e" "a\x1f" "b\x1f" "1\x1f" "s\n\x1e" "bad\x1e\x1f\x1f\x1f\n");
    REQUIRE(two.size() == 1);
    CHECK(two[0].files.empty());
    CHECK(g::parseLog("").empty());
    CHECK(g::parseLog("garbage").empty());
}

TEST_CASE("git problems", "[git]") {
    CHECK(g::pushProblem("") == g::PushProblem::None);
    CHECK(g::pushProblem(data("push-rejected.stderr.txt")) == g::PushProblem::Rejected);
    CHECK(g::pushProblem(data("push-noremote.stderr.txt")) == g::PushProblem::Login);
    CHECK(g::pushProblem(data("push-unreachable.stderr.txt")) == g::PushProblem::Unreachable);
    CHECK(g::pushProblem("git@host: Permission denied (publickey).") == g::PushProblem::Login);
    CHECK(g::pushProblem("fatal: could not read Username for 'https://x'") ==
          g::PushProblem::Login);
    CHECK(g::pushProblem("hint: Updates were rejected ... fetch first") ==
          g::PushProblem::Rejected);

    CHECK(g::pullProblem("") == g::PullProblem::None);
    CHECK(g::pullProblem(data("pull-diverged.stderr.txt")) == g::PullProblem::Diverged);
    CHECK(g::pullProblem(data("pull-localchanges.stderr.txt")) == g::PullProblem::LocalChanges);
    CHECK(g::pullProblem(data("push-noremote.stderr.txt")) == g::PullProblem::Login);
    CHECK(g::pullProblem("fatal: Need to specify how to reconcile divergent branches.") ==
          g::PullProblem::Diverged);
    CHECK(g::pullProblem(data("merge-diverged.stderr.txt")) == g::PullProblem::Diverged);
    CHECK(g::pullProblem(data("merge-localchanges.stderr.txt")) ==
          g::PullProblem::LocalChanges);
    CHECK(g::pullProblem(data("fetch-nohost.stderr.txt")) == g::PullProblem::Unreachable);
    CHECK(g::pullProblem(data("fetch-nopath.stderr.txt")) == g::PullProblem::Login);
    CHECK(g::pushProblem(data("fetch-nohost.stderr.txt")) == g::PushProblem::Unreachable);
    CHECK(g::pullProblem("fatal: Connection timed out") == g::PullProblem::Unreachable);
    CHECK(g::pullProblem("something else") == g::PullProblem::Other);
}

TEST_CASE("git commands", "[git]") {
    const std::vector<std::string> prefix{"-C",
                                          "/x/Zpěv ník",
                                          "-c",
                                          "core.quotePath=false",
                                          "-c",
                                          "protocol.ext.allow=never",
                                          "--literal-pathspecs"};
    const std::filesystem::path root = std::filesystem::path(u8"/x/Zpěv ník");
    const auto rest = [&](const zub::converter::Command& c) {
        CHECK(c.program == "git");
        REQUIRE(c.arguments.size() >= prefix.size());
        CHECK(std::equal(prefix.begin(), prefix.end(), c.arguments.begin()));
        CHECK(std::ranges::none_of(c.arguments, [](const std::string& a) {
            return a.find("--force") != std::string::npos || a == "-f";
        }));
        return std::vector<std::string>(c.arguments.begin() + static_cast<long>(prefix.size()),
                                        c.arguments.end());
    };
    using V = std::vector<std::string>;
    CHECK(rest(g::statusCommand(root)) ==
          V{"--no-optional-locks", "status", "--porcelain=v2", "-z", "--branch",
            "--untracked-files=all", "--ignore-submodules=dirty"});
    CHECK(rest(g::addCommand(root, {"a b.tex", "-x"})) == V{"add", "-A", "--", "a b.tex", "-x"});
    CHECK(rest(g::commitCommand(root, "Add X", {"songs/a.tex"})) ==
          V{"commit", "-m", "Add X", "--", "songs/a.tex"});
    CHECK(rest(g::pushCommand(root, true)) == V{"push"});
    CHECK(rest(g::pushCommand(root, false)) == V{"push", "-u", "origin", "HEAD"});
    CHECK(rest(g::fetchCommand(root)) == V{"fetch", "--quiet"});
    CHECK(rest(g::mergeFastForwardCommand(root)) == V{"merge", "--ff-only", "@{u}"});
    CHECK(rest(g::pullCommand(root)) == V{"pull", "--ff-only", "--no-rebase"});
    CHECK(rest(g::showCommand(root, "songs/a b.tex")) == V{"show", "HEAD:songs/a b.tex"});
    CHECK(rest(g::showAtCommand(root, "abc123^", "x.tex")) == V{"show", "abc123^:x.tex"});
    CHECK(rest(g::showAtCommand(root, "--output=x", "x.tex")) == V{"show", "HEAD:x.tex"});
    CHECK(rest(g::logCommand(root, 30)) ==
          V{"log", "-n", "30", "--no-renames", "--name-only",
            "--format=%x1e%h%x1f%an%x1f%at%x1f%s"});
    CHECK(rest(g::initCommand(root)) == V{"init", "--quiet"});
    CHECK(rest(g::addRemoteCommand(root, "-oProxy")) == V{"remote", "add", "origin", "--", "-oProxy"});
    CHECK(rest(g::configGetCommand(root, "user.name")) == V{"config", "--get", "user.name"});
    CHECK(rest(g::configSetCommand(root, "user.name", "Me")) == V{"config", "user.name", "Me"});
}

TEST_CASE("git isRepository", "[git]") {
    namespace fs = std::filesystem;
    const auto dir = fs::temp_directory_path() / "zub-gitrepo-test";
    fs::remove_all(dir);
    fs::create_directories(dir / "plain");
    fs::create_directories(dir / "dir" / ".git");
    fs::create_directories(dir / "file");
    std::ofstream(dir / "file" / ".git") << "gitdir: ../x\n";
    CHECK_FALSE(g::isRepository(dir / "plain"));
    CHECK(g::isRepository(dir / "dir"));
    CHECK(g::isRepository(dir / "file"));
    CHECK_FALSE(g::isRepository(dir / "missing"));
    std::error_code ec;
    CHECK(g::isRepository(dir / "dir", ec));
    CHECK_FALSE(g::operationInProgress(dir / "dir"));
    CHECK_FALSE(g::operationInProgress(dir / "file"));
    CHECK_FALSE(g::operationInProgress(dir / "missing"));
    CHECK_FALSE(g::lastFetch(dir / "dir"));
    std::ofstream(dir / "dir" / ".git" / "FETCH_HEAD") << "x";
    CHECK(g::lastFetch(dir / "dir"));
    fs::create_directories(dir / "dir" / ".git" / "rebase-merge");
    CHECK(g::operationInProgress(dir / "dir"));
    fs::remove_all(dir / "dir" / ".git" / "rebase-merge");
    std::ofstream(dir / "dir" / ".git" / "MERGE_HEAD") << "x";
    CHECK(g::operationInProgress(dir / "dir"));
    fs::remove_all(dir);
}

TEST_CASE("git configRisks", "[git]") {
    using V = std::vector<std::string>;
    // A clone's or git init's config: nothing runs.
    CHECK(g::configRisks("[core]\n\trepositoryformatversion = 0\n\tfilemode = true\n"
                         "[remote \"origin\"]\n\turl = git@github.com:a/b.git\n"
                         "\tfetch = +refs/heads/*:refs/remotes/origin/*\n"
                         "[branch \"main\"]\n\tremote = origin\n\tmerge = refs/heads/main\n"
                         "[submodule \"zubuvzpevnik\"]\n\turl = https://x/y.git\n\tactive = true\n")
              .empty());
    CHECK(g::configRisks("[core]\n\tfsmonitor = true\n").empty()); // git's own daemon
    CHECK(g::configRisks("[core]\n\tfsmonitor = ./run.sh\n") == V{"core.fsmonitor"});
    CHECK(g::configRisks("[CORE]\n\tHooksPath = h\n\tsshCommand = ssh -i k\n") ==
          V{"core.hookspath", "core.sshcommand"});
    CHECK(g::configRisks("[core] askpass = x\n") == V{"core.askpass"}); // a key after the header
    CHECK(g::configRisks("[filter \"lfs\"]\n\tsmudge = git-lfs smudge -- %f\n"
                         "\tclean = git-lfs clean -- %f\n\trequired = true\n") ==
          V{"filter.lfs.smudge", "filter.lfs.clean"});
    CHECK(g::configRisks("[diff]\n\texternal = d\n[diff \"pdf\"]\n\ttextconv = t\n") ==
          V{"diff.external", "diff.pdf.textconv"});
    CHECK(g::configRisks("[credential]\n\thelper = store\n[credential \"https://x\"]\n"
                         "\thelper = !f\n") ==
          V{"credential.helper", "credential.https://x.helper"});
    CHECK(g::configRisks("[include]\n\tpath = ../other\n[includeIf \"gitdir:~/\"]\n\tpath = x\n") ==
          V{"include.path", "includeif.gitdir:~/.path"});
    CHECK(g::configRisks("[submodule \"a\"]\n\tupdate = checkout\n").empty());
    CHECK(g::configRisks("[submodule \"a\"]\n\tupdate = \"!rm -rf x\"\n") ==
          V{"submodule.a.update"});
    CHECK(g::configRisks("[merge \"m\"]\n\tdriver = d\n[gpg]\n\tprogram = p\n"
                         "[remote \"o\"]\n\tuploadpack = u\n") ==
          V{"merge.m.driver", "gpg.program", "remote.o.uploadpack"});
    CHECK(g::configRisks("[core.x]\n\tfoo = 1\n").empty()); // old [section.sub] spelling
    // Comments, a continued value, a value hiding '#' in quotes.
    CHECK(g::configRisks("# [core]\n; fsmonitor = x\n[core]\n\tfsmonitor = \"a#b\" # c\n") ==
          V{"core.fsmonitor"});
    CHECK(g::configRisks("[core]\n\tfsmonitor = fa\\\nlse\n").empty());
    CHECK(g::configRisks("garbage\n[\n= x\n[core\n").empty());
}

TEST_CASE("git repositoryRisks", "[git]") {
    using V = std::vector<std::string>;
    const auto root = std::filesystem::temp_directory_path() / ("zub-git-risks-" + zubtest::uniqueSuffix());
    std::filesystem::create_directories(root / ".git" / "hooks");
    CHECK(g::repositoryRisks(root).empty()); // no config: nothing
    std::ofstream(root / ".git" / "config", std::ios::binary) << "[core]\n\tbare = false\n";
    std::ofstream(root / ".git" / "hooks" / "pre-commit.sample", std::ios::binary) << "#!/bin/sh\n";
    CHECK(g::repositoryRisks(root).empty()); // git init's samples never run
    std::ofstream(root / ".git" / "hooks" / "post-merge", std::ios::binary) << "#!/bin/sh\n";
    std::ofstream(root / ".git" / "hooks" / "pre-commit", std::ios::binary) << "#!/bin/sh\n";
    std::ofstream(root / ".git" / "config", std::ios::binary) << "[core]\n\tfsmonitor = x\n";
    CHECK(g::repositoryRisks(root) == V{"core.fsmonitor", "hook post-merge", "hook pre-commit"});
    // A submodule's own repository: its config is read when git looks into it. git's own
    // core.worktree there is no risk (every submodule has it).
    std::filesystem::create_directories(root / ".git" / "modules" / "zubuvzpevnik");
    std::ofstream(root / ".git" / "modules" / "zubuvzpevnik" / "config", std::ios::binary)
        << "[core]\n\tbare = false\n\tworktree = ../../../zubuvzpevnik\n";
    CHECK(g::repositoryRisks(root) == V{"core.fsmonitor", "hook post-merge", "hook pre-commit"});
    std::ofstream(root / ".git" / "modules" / "zubuvzpevnik" / "config", std::ios::binary)
        << "[core]\n\tworktree = ../../../zubuvzpevnik\n\tfsmonitor = ./x\n";
    CHECK(g::repositoryRisks(root) == V{"core.fsmonitor", "submodule zubuvzpevnik: core.fsmonitor",
                                        "hook post-merge", "hook pre-commit"});
    std::filesystem::remove_all(root / ".git");
    std::ofstream(root / ".git", std::ios::binary) << "gitdir: /elsewhere\n";
    CHECK(g::repositoryRisks(root) == V{".git is a link to another folder"});
    std::filesystem::remove_all(root);
    CHECK(g::repositoryRisks(root).empty());
}

TEST_CASE("git submodules: a moved pin shows, edits inside do not", "[git]") {
    const auto moved = g::parseStatus(data("status-submodule.bin"));
    REQUIRE(moved.changes.size() == 1);
    CHECK(moved.changes[0].path == "zubuvzpevnik");
    CHECK(moved.changes[0].submodule);
    CHECK(moved.changes[0].pinned == "352d33d575b613822222effe4039072261085284");
    CHECK(moved.changes[0].kind == Kind::Modified);
    CHECK(g::parseStatus(data("status-submodule-dirty.bin")).changes.empty());

    CHECK(g::suggestMessage(moved.changes) == "zubuvzpevnik submodule");
    auto both = moved.changes;
    both.push_back(change("songs/chords/A/Song.tex", Kind::Added));
    CHECK(g::suggestMessage(both) == "Song, zubuvzpevnik submodule");
    // Plain files never count as submodules.
    for (const auto& c : g::parseStatus(data("status-untracked.bin")).changes)
        CHECK_FALSE(c.submodule);
}

TEST_CASE("git submodule commands", "[git]") {
    const std::filesystem::path root = "/lib";
    const auto head = g::submoduleHeadCommand(root, "zubuvzpevnik");
    REQUIRE(head.arguments.size() > 2);
    CHECK(head.arguments[1].ends_with("zubuvzpevnik"));
    CHECK(head.arguments.back() == "HEAD");
    const auto log = g::submoduleLogCommand(root, "zubuvzpevnik", "352d33d", "abcdef0123");
    CHECK(std::ranges::find(log.arguments, "352d33d..abcdef0123") != log.arguments.end());
    // Not hashes: never an option or a revision expression, an empty range instead.
    for (const auto* bad : {"--output=x", "HEAD~1", "main", "352d33d;x", ""}) {
        const auto refused = g::submoduleLogCommand(root, "zubuvzpevnik", bad, "abcdef0123");
        CHECK(std::ranges::find(refused.arguments, "HEAD..HEAD") != refused.arguments.end());
    }
}
