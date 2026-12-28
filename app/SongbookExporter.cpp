#include "SongbookExporter.hpp"

#include "ExternalTools.hpp"
#include "ProcessTree.hpp"

#include "convert.hpp"

#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProcessEnvironment>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QStringDecoder>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QCoreApplication>
#include <algorithm>
#include <set>
#include <zub/core/bookfile.hpp>
#include <zub/core/library.hpp>
#include <zub/core/safety.hpp>
#include <zub/core/song.hpp>
#include <zub/core/textfile.hpp>

namespace {
const QString exportDirKey = QStringLiteral("songbooks/exportDir");

// Stops the build and what it started (lualatex, lilypond): the build leads its own process
// group on Unix; SIGTERM to the group, up to 500 ms, then SIGKILL to what is left of it. Waits for the process to exit.
void killTree(QProcess* process) {
    if (process->state() == QProcess::NotRunning) {
        processtree::kill(process); // bash has exited; what it started may not have
        return;
    }
    processtree::terminate(process);
    const bool exited = process->waitForFinished(500);
    // The rest of the tree (lilypond, gs) must not outlive bash: the work dir may be deleted as
    // soon as it has exited (Settings → Build files).
    processtree::kill(process);
    if (!exited)
        process->waitForFinished(2000);
}

bool writeFile(const QString& path, const std::string& content, QString* error) {
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        *error = QObject::tr("Cannot create the folder of %1").arg(path);
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) ||
        file.write(content.data(), static_cast<qint64>(content.size())) !=
            static_cast<qint64>(content.size()) ||
        !file.commit()) {
        *error = QObject::tr("Cannot write %1: %2").arg(path, file.errorString());
        return false;
    }
    return true;
}


QString lastExportDir() {
    const QString dir = QSettings{}.value(exportDirKey).toString();
    return dir.isEmpty() || !QDir(dir).exists() ? QDir::homePath() : dir;
}

} // namespace

SongbookExporter::SongbookExporter(QWidget* parentWindow) : QObject(parentWindow), window_(parentWindow) {}

QString SongbookExporter::noPackageText() const {
    return tr("There is no package to build the songbook with: this app has no copy of the "
              "zubuvzpevnik package (external/zubuvzpevnik-package: git submodule update --init).");
}

bool SongbookExporter::confirmSafety(const zub::songbook::Resolution& resolution,
                                     const std::filesystem::path& bookDir,
                                     const QStringList& extra,
                                     const std::map<std::string, std::string>& copies) {
    QStringList lines = extra;
    int unsafeSongs = static_cast<int>(extra.size());
    for (const auto& song : resolution.songs) {
        if (song.path.empty())
            continue;
        QString what;
        const auto copy = copies.find(song.inputName);
        const auto text = copy != copies.end()
                              ? std::expected<std::string, std::string>(copy->second)
                              : zub::readTextFile(song.path);
        if (!text) {
            what = tr("cannot read the file");
        } else {
            // The song's own commands, and what its scores would run through LilyPond.
            auto unknown = zub::safety::unknownConstructs(*text);
            for (std::string& risk : zub::songbook::scoreRisks(root_, song.path, *text, bookDir))
                unknown.push_back(std::move(risk));
            if (unknown.empty())
                continue;
            QStringList commands;
            for (const std::string& command : unknown)
                commands << toQString(command);
            what = commands.join(QStringLiteral(", "));
        }
        ++unsafeSongs;
        if (lines.size() < 20)
            lines << toQString(song.inputName) + QStringLiteral(": ") + what;
    }
    if (unsafeSongs == 0)
        return true;
    if (unsafeSongs > lines.size())
        lines << tr("… and %n more", nullptr, unsafeSongs - static_cast<int>(lines.size()));
    QMessageBox box(QMessageBox::Warning, tr("Unknown commands in songs"),
                    tr("Some songs use commands outside the song format or cannot be read:\n\n%1"
                       "\n\nBuild anyway? These commands run with your rights "
                       "(lualatex -shell-escape).")
                        .arg(lines.join(QLatin1Char('\n'))),
                    QMessageBox::NoButton, window_);
    QPushButton* build = box.addButton(tr("Build"), QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    return box.clickedButton() == build;
}

std::optional<zub::songbook::BuildCommand>
SongbookExporter::prepareRepoBuild(const std::filesystem::path& bookFile, const std::string& text,
                                   const std::map<std::string, std::string>& songs,
                                   const std::map<std::string, std::string>& scores) {
    if (package_.empty()) {
        QMessageBox::warning(window_, tr("Export PDF"), noPackageText());
        return std::nullopt;
    }
    // The package's build.sh is a bash script (Windows: Git for Windows' bash).
    const QString bash = externaltools::bash();
    if (bash.isEmpty()) {
        QMessageBox::warning(window_, tr("Export PDF"),
                             tr("Building a songbook needs bash, which comes with Git for Windows "
                                "(https://git-scm.com). Install it, then try again."));
        return std::nullopt;
    }
    const auto parsed = zub::bookfile::parse(text);
    if (!parsed) {
        QMessageBox::warning(window_, tr("Export PDF"), toQString(parsed.error()));
        return std::nullopt;
    }
    // The book file is LaTeX that runs too, and so is the chord chart a Tabor class inputs.
    const std::filesystem::path bookDir = bookFile.parent_path();
    QStringList bookRisks;
    const auto addRisks = [&](const QString& name, const std::string& content) {
        const auto unknown = zub::safety::unknownBookConstructs(content);
        if (unknown.empty())
            return;
        QStringList commands;
        for (const std::string& command : unknown)
            commands << toQString(command);
        bookRisks << name + QStringLiteral(": ") + commands.join(QStringLiteral(", "));
    };
    addRisks(toQString(bookFile.filename()), text);
    // Files in the library's folders the build could load by name instead of TeX's or the book's.
    for (const std::string& shadow : zub::songbook::texinputsShadows(root_, bookDir))
        bookRisks << toQString(shadow);
    std::vector<std::string> inputs = zub::bookfile::inputs(text);
    // Every akordy.tex the build could find, not only the book's: one in a song folder comes
    // first on TEXINPUTS, one in the repo root stands in when the book has none.
    for (const auto& chart : zub::bookfile::chordChartFiles(root_, bookDir)) {
        const auto relative = chart.lexically_relative(root_);
        const QString label = toQString(relative.empty() ? chart : relative);
        const auto akordy = zub::readTextFile(chart);
        if (!akordy) {
            bookRisks << label + QStringLiteral(": ") + toQString(akordy.error());
            continue;
        }
        addRisks(label, *akordy);
        for (std::string& name : zub::bookfile::inputs(*akordy))
            if (std::ranges::find(inputs, name) == inputs.end())
                inputs.push_back(std::move(name));
    }
    // Every \input of the book, wherever it is, must be a song of the songbook (the build finds
    // the song folders first): those are what the song check below reads.
    zub::songbook::Songbook all;
    all.sections.push_back({});
    const auto songCollections = zub::collections(root_);
    for (const std::string& name : inputs) {
        const auto inCollection = [&](const std::string& collection) {
            return std::filesystem::is_regular_file(root_ / "songs" / toPath(toQString(collection)) /
                                                    toPath(toQString(name + ".tex")));
        };
        const bool song = !name.empty() && !zub::invalidInputName(name) &&
                          std::ranges::any_of(songCollections, inCollection);
        if (song)
            all.sections.front().songs.push_back(name);
        else
            bookRisks << tr("\\input{%1}: not a song of the song library").arg(toQString(name));
    }
    // An index file lying in a song folder, the book's folder or the repo root (all on the
    // build's TEXINPUTS) would be read by the first run.
    std::vector<std::filesystem::path> indexDirs;
    for (const std::string& collection : zub::collections(root_))
        indexDirs.push_back(root_ / "songs" / toPath(toQString(collection)));
    indexDirs.push_back(bookDir);
    indexDirs.push_back(root_);
    for (const auto& dir : indexDirs) {
        const QDir folder(toQString(dir));
        for (const QString& name :
             folder.entryList({QStringLiteral("*.sbx"), QStringLiteral("*.sxd")}, QDir::Files))
            bookRisks << tr("%1: an index file the build would read").arg(folder.filePath(name));
    }
    // A copy stands in only for a song of this book (whose name was checked above): anything
    // else is refused, not asked about (its name becomes a path in the work dir).
    for (const auto& [name, songText] : songs)
        if (std::ranges::find(all.sections.front().songs, name) ==
            all.sections.front().songs.end()) {
            QMessageBox::warning(window_, tr("Export PDF"),
                                 tr("%1: a song copy for a song the book does not have")
                                     .arg(toQString(name)));
            return std::nullopt;
        }
    for (const auto& [name, scoreText] : scores) {
        if (!name.ends_with(".ly") || zub::invalidInputName(name.substr(0, name.size() - 3))) {
            QMessageBox::warning(window_, tr("Export PDF"),
                                 tr("%1: not a name of a score").arg(toQString(name)));
            return std::nullopt;
        }
        QStringList risks;
        for (const std::string& risk : zub::safety::lilypondRisks(scoreText))
            risks << toQString(risk);
        if (!risks.isEmpty())
            bookRisks << toQString(name) + QStringLiteral(": ") + risks.join(QStringLiteral(", "));
    }
    const auto resolution = zub::songbook::resolveSongs(all, root_);
    if (!confirmSafety(resolution, bookDir, bookRisks, songs))
        return std::nullopt;

    // One work dir per book file: LilyPond's cache stays between builds (unless Settings →
    // Build files says otherwise: BookPreview deletes the dir after the build).
    const QString hash = QString::fromLatin1(
        QCryptographicHash::hash(toQString(bookFile).toUtf8(), QCryptographicHash::Sha1)
            .toHex()
            .left(12));
    const QString workDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) +
                            QStringLiteral("/songbooks/repo-") + hash;
    if (!QDir().mkpath(workDir)) {
        QMessageBox::warning(window_, tr("Build"), tr("Cannot create %1").arg(workDir));
        return std::nullopt;
    }
    // A stale index from an earlier song list would be used by the build.
    const QDir work(workDir);
    for (const QString& name :
         work.entryList({QStringLiteral("*.sbx"), QStringLiteral("*.sxd"), QStringLiteral("book.*")},
                        QDir::Files))
        QFile::remove(work.filePath(name));
    // The song copies of the last build go (files one by one, then the folders left empty).
    const QString overrideDir = workDir + QStringLiteral("/override");
    {
        QDirIterator files(overrideDir, {QStringLiteral("*.tex"), QStringLiteral("*.ly")},
                           QDir::Files, QDirIterator::Subdirectories);
        while (files.hasNext())
            QFile::remove(files.next());
        QDirIterator dirs(overrideDir, QDir::Dirs | QDir::NoDotAndDotDot);
        while (dirs.hasNext())
            QDir().rmdir(dirs.next());
    }
    QString error;
    if (!writeFile(workDir + QStringLiteral("/book.tex"), text, &error)) {
        QMessageBox::warning(window_, tr("Build"), error);
        return std::nullopt;
    }
    std::map<std::string, std::string> copies = scores; // by file name
    for (const auto& [name, songText] : songs)
        copies[name + ".tex"] = songText;
    for (const auto& [name, copy] : copies) {
        const QString path = overrideDir + QLatin1Char('/') + toQString(name);
        if (!QDir().mkpath(QFileInfo(path).path()) || !writeFile(path, copy, &error)) {
            QMessageBox::warning(window_, tr("Build"),
                                 error.isEmpty() ? tr("Cannot create %1").arg(path) : error);
            return std::nullopt;
        }
    }
    auto command = zub::bookfile::buildCommand(root_, package_, toPath(workDir), bookDir, "book",
                                               zub::bookfile::indexFiles(*parsed),
                                               copies.empty() ? std::filesystem::path()
                                                             : toPath(overrideDir));
    command.program = toStdString(bash);
    return command;
}

QProcess* SongbookExporter::createBuildProcess(const zub::songbook::BuildCommand& command,
                                               QObject* parent) {
    auto* process = new QProcess(parent);
    process->setProcessChannelMode(QProcess::MergedChannels);
    process->setWorkingDirectory(toQString(command.workingDirectory));
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    for (const auto& [name, value] : command.environment)
        environment.insert(toQString(name), toQString(value));
    process->setProcessEnvironment(environment);
    // Its own process group: Cancel stops lualatex and lilypond with it.
    processtree::prepare(process);
    // The build must not outlive the app.
    QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, process,
                     [process] { killTree(process); });
    return process;
}

void SongbookExporter::startBuild(QProcess* process, const zub::songbook::BuildCommand& command) {
    QStringList arguments;
    for (const std::string& argument : command.arguments)
        arguments << toQString(argument);
    process->start(toQString(command.program), arguments);
}

void SongbookExporter::stopBuild(QProcess* process) {
    killTree(process);
}

QString SongbookExporter::buildReport(const QByteArray& output,
                                      const std::filesystem::path& log) {
    QString report;
    static const QRegularExpression pages(QStringLiteral(R"(Finished: .*\((\d+) pages?\))"));
    if (const auto match = pages.match(QString::fromUtf8(output)); match.hasMatch())
        report = tr("%n page(s)", nullptr, match.captured(1).toInt());
    QFile logFile(toQString(log));
    if (logFile.open(QIODevice::ReadOnly)) {
        const QByteArray bytes = logFile.readAll();
        const int warnings = zub::songbook::paperWarnings(
            std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
        if (warnings > 0)
            report += (report.isEmpty() ? QString() : QStringLiteral(", ")) +
                      tr("%n song(s) not marked as fitting this paper", nullptr, warnings);
    }
    return report;
}

void SongbookExporter::savePdf(const QByteArray& pdf, const QString& stem, const QString& report) {
    const QString target = QFileDialog::getSaveFileName(
        window_, tr("Export PDF"), QDir(lastExportDir()).filePath(stem + QStringLiteral(".pdf")),
        tr("PDF (*.pdf)"));
    if (target.isEmpty())
        return;
    QSettings{}.setValue(exportDirKey, QFileInfo(target).absolutePath());
    QSaveFile file(target);
    if (!file.open(QIODevice::WriteOnly) || file.write(pdf) != pdf.size() || !file.commit()) {
        QMessageBox::warning(window_, tr("Export PDF"),
                             tr("Cannot write %1: %2").arg(target, file.errorString()));
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(target));
    emit finished(report.isEmpty() ? tr("Exported %1").arg(target)
                                   : tr("Exported %1 (%2)").arg(target, report));
}
