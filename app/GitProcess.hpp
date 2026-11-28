#pragma once

#include <QProcessEnvironment>
#include <QString>

// How the app runs git (the song dates, New Song Library's clone, the Git page): the same program
// and environment everywhere.
namespace gitprocess {

// The git on PATH, "" when there is none.
QString program();

// The system environment for git: no password prompt (GIT_TERMINAL_PROMPT=0), English messages
// (LC_ALL=C: zub::git reads them), and none of the variables that would make git work on another
// repository than -C names (set when the app is started from a git hook). `batchSsh`: plain ssh
// never waits on a terminal nobody sees: with a desktop and an ssh-askpass program it asks for a
// key's passphrase (or a new host key) in that window (SSH_ASKPASS_REQUIRE=force), otherwise it
// fails at once (BatchMode). Nothing is set over the user's own GIT_SSH_COMMAND or GIT_SSH, and
// the caller passes false when core.sshCommand is configured (GIT_SSH_COMMAND would override it).
QProcessEnvironment environment(bool batchSsh = true);

} // namespace gitprocess
