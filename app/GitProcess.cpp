#include "GitProcess.hpp"

#include <QFileInfo>
#include <QStandardPaths>

namespace gitprocess {

namespace {

// The desktop's ssh passphrase window (ssh-askpass, ksshaskpass, ...), "" without a desktop or
// without one installed. Windows: "" (Git for Windows brings its own prompts).
QString askpass([[maybe_unused]] const QProcessEnvironment& environment) {
#ifdef Q_OS_WIN
    return {};
#else
    if (environment.value(QStringLiteral("DISPLAY")).isEmpty() &&
        environment.value(QStringLiteral("WAYLAND_DISPLAY")).isEmpty())
        return {};
    if (const QString given = environment.value(QStringLiteral("SSH_ASKPASS")); !given.isEmpty())
        return given;
    // ssh's own default places (Debian/Ubuntu's alternative, Arch, Fedora), then by name.
    for (const char* path : {"/usr/bin/ssh-askpass", "/usr/lib/ssh/ssh-askpass",
                             "/usr/libexec/openssh/ssh-askpass", "/usr/libexec/ssh-askpass"}) {
        if (const QFileInfo file(QString::fromLatin1(path)); file.isFile() && file.isExecutable())
            return file.filePath();
    }
    for (const char* name : {"ksshaskpass", "ssh-askpass", "lxqt-openssh-askpass"}) {
        if (const QString found = QStandardPaths::findExecutable(QString::fromLatin1(name));
            !found.isEmpty())
            return found;
    }
    return {};
#endif
}

} // namespace

QString program() {
    return QStandardPaths::findExecutable(QStringLiteral("git"));
}

QProcessEnvironment environment(bool batchSsh) {
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    for (const char* name :
         {"GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE", "GIT_COMMON_DIR", "GIT_OBJECT_DIRECTORY"})
        environment.remove(QString::fromLatin1(name));
    if (!batchSsh || environment.contains(QStringLiteral("GIT_SSH_COMMAND")) ||
        environment.contains(QStringLiteral("GIT_SSH")))
        return environment; // the user's own ssh setup
    if (const QString window = askpass(environment); !window.isEmpty()) {
        // A key with a passphrase (and a new host key) is asked in a window, never on a terminal
        // nobody watches; Cancel on the page ends the window with git.
        environment.insert(QStringLiteral("SSH_ASKPASS"), window);
        environment.insert(QStringLiteral("SSH_ASKPASS_REQUIRE"), QStringLiteral("force"));
    } else {
        // Nothing can ask: fail at once instead of waiting for an answer nobody gives.
        environment.insert(QStringLiteral("GIT_SSH_COMMAND"),
                           QStringLiteral("ssh -o BatchMode=yes"));
    }
    return environment;
}

} // namespace gitprocess
