#pragma once

#include <QString>
#include <filesystem>
#include <string>
#include <vector>

// Whether the app may run git in a song library. git runs the repository's own hooks and the
// programs its .git/config names (core.fsmonitor even on `git status`): a library copied as a
// folder could bring them. One that brings nothing (zub::git::repositoryRisks is empty: every
// clone, every git init) is trusted as it is; any other only after the user trusted it with
// exactly those things (remembered per folder; new ones ask again).
namespace gittrust {

std::vector<std::string> risks(const std::filesystem::path& root);
bool isTrusted(const std::filesystem::path& root);
void trust(const std::filesystem::path& root); // with the risks it has now

} // namespace gittrust
