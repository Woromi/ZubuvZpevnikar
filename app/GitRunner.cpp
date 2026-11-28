#include "GitRunner.hpp"

#include "GitProcess.hpp"
#include "ProcessTree.hpp"
#include "convert.hpp"

#include <QProcess>
#include <QStringList>
#include <algorithm>

GitRunner::GitRunner(QObject* parent) : QObject(parent) {}

GitRunner::~GitRunner() {
    release();
    // Killed processes still exiting: a QProcess must not be destroyed while it runs.
    for (QProcess* process : findChildren<QProcess*>(Qt::FindDirectChildrenOnly)) {
        if (process->state() != QProcess::NotRunning) {
            processtree::kill(process);
            process->waitForFinished(1000);
        }
    }
}

void GitRunner::release() {
    if (!process_)
        return;
    QProcess* process = process_;
    process_ = nullptr;
    process->disconnect(this);
    if (process->state() != QProcess::NotRunning)
        processtree::kill(process);
    // Deleted once it is gone (a process still starting or exiting must not be destroyed).
    if (process->state() == QProcess::NotRunning) {
        process->deleteLater();
    } else {
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
        connect(process, &QProcess::errorOccurred, process, &QObject::deleteLater);
    }
}

void GitRunner::cancel() {
    ++generation_;
    release();
    operation_.clear();
    steps_.clear();
    out_.clear();
    stepOk_.clear();
}

void GitRunner::run(const QString& operation, std::vector<zub::converter::Command> steps,
                    bool keepGoing) {
    cancel();
    operation_ = operation;
    keepGoing_ = keepGoing;
    steps_ = std::move(steps);
    step_ = 0;
    if (steps_.empty()) {
        postFinish(true, {});
        return;
    }
    startStep();
}

void GitRunner::startStep() {
    const QString git = gitprocess::program();
    if (git.isEmpty()) {
        postFinish(false, QByteArrayLiteral("git is not installed."));
        return;
    }
    auto* process = new QProcess(this);
    process_ = process;
    process->setProcessChannelMode(QProcess::SeparateChannels);
    process->setProcessEnvironment(gitprocess::environment(batchSsh_));
    process->setStandardInputFile(QProcess::nullDevice()); // nothing waits for an answer
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (process == process_ && error == QProcess::FailedToStart)
            finish(false, QByteArrayLiteral("git could not be started."));
    });
    connect(process, &QProcess::finished, this, [this, process] { onFinished(process); });
    QStringList arguments;
    for (const auto& argument : steps_[step_].arguments)
        arguments << toQString(argument);
    processtree::prepare(process);
    process->start(git, arguments);
}

void GitRunner::onFinished(QProcess* process) {
    if (process != process_)
        return;
    const bool ok = process->exitStatus() == QProcess::NormalExit && process->exitCode() == 0;
    out_.push_back(process->readAllStandardOutput());
    stepOk_.push_back(ok);
    const QByteArray error = process->readAllStandardError();
    if (!ok && !keepGoing_) {
        finish(false, error.isEmpty() ? out_.back() : error);
        return;
    }
    if (!ok)
        out_.back().clear();
    release();
    if (++step_ < steps_.size()) {
        startStep();
        return;
    }
    finish(std::ranges::all_of(stepOk_, [](bool stepOk) { return stepOk; }), error);
}

void GitRunner::postFinish(bool ok, const QByteArray& error) {
    // Never from inside run(): the caller is not ready for its result yet.
    QMetaObject::invokeMethod(
        this,
        [this, ok, error, generation = generation_] {
            if (generation == generation_)
                finish(ok, error);
        },
        Qt::QueuedConnection);
}

void GitRunner::finish(bool ok, const QByteArray& error) {
    release();
    Result result;
    result.operation = operation_;
    result.ok = ok;
    const auto failed = std::ranges::find(stepOk_, false);
    result.failedStep = ok                        ? -1
                        : failed != stepOk_.end() ? static_cast<int>(failed - stepOk_.begin())
                                                  : static_cast<int>(step_);
    result.out = std::move(out_);
    result.stepOk = std::move(stepOk_);
    result.error = error;
    operation_.clear();
    steps_.clear();
    out_.clear();
    stepOk_.clear();
    emit finished(result);
}
