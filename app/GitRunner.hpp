#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <vector>
#include <zub/core/converter.hpp>

class QProcess;

// Runs git commands (zub::git builds them) with QProcess, one operation at a time: an operation
// is a list of commands run in order that stops at the first failure. A new run() or cancel()
// drops the operation in progress (its process tree is killed, its result never emitted).
class GitRunner : public QObject {
    Q_OBJECT

public:
    struct Result {
        QString operation; // the name given to run()
        bool ok = false;
        int failedStep = -1;         // the index of the command that failed, -1 when ok
        std::vector<QByteArray> out; // stdout of each command that ran
        QByteArray error;            // stderr of the failed command (or why git did not start)
        std::vector<bool> stepOk;    // per command that ran: it succeeded
    };

    explicit GitRunner(QObject* parent = nullptr);
    ~GitRunner() override;

    // `keepGoing`: a failing command does not stop the rest (its stdout is empty, stepOk false;
    // `ok` is then whether all succeeded).
    void run(const QString& operation, std::vector<zub::converter::Command> steps,
             bool keepGoing = false);
    void cancel();
    void setBatchSsh(bool batch) { batchSsh_ = batch; } // see gitprocess::environment
    bool isRunning() const { return process_ != nullptr; }
    QString operation() const { return operation_; } // the one running, "" when idle

signals:
    void finished(const GitRunner::Result& result);

private:
    void startStep();
    void onFinished(QProcess* process);
    void finish(bool ok, const QByteArray& error);
    void postFinish(bool ok, const QByteArray& error); // finish() from the event loop
    void release(); // detaches and kills the process

    QProcess* process_ = nullptr;
    QString operation_;
    std::vector<zub::converter::Command> steps_;
    std::size_t step_ = 0;
    std::vector<QByteArray> out_;
    std::vector<bool> stepOk_;
    bool keepGoing_ = false;
    bool batchSsh_ = true;
    int generation_ = 0; // a finish posted for a run that was replaced since is dropped
};
