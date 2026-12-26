#include "TrackPlayer.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMutex>
#include <QProcess>
#include <QThread>

#ifdef Q_OS_WIN
#include <windows.h>
#undef min
#undef max
#endif

namespace {

// Lives in its own thread: a QProcess belongs to one, and the jobs come from many.
class Helper : public QObject
{
public:
    bool ask(const QString& python, const QString& script, const QStringList& job, const std::atomic<bool>& cancel, QString* why)
    {
        const QByteArray line = QJsonDocument(QJsonArray::fromStringList(job)).toJson(QJsonDocument::Compact) + '\n';
        for (;;) {
            const bool fresh = !process_ || process_->state() != QProcess::Running;
            if (fresh && !start(python, script, why))
                return false;
            process_->write(line);
            QString said;
            for (;;) {
                while (process_->canReadLine()) {
                    const QString text = QString::fromUtf8(process_->readLine()).trimmed();
                    if (text == QStringLiteral("=done"))
                        return true;
                    if (text.startsWith(QStringLiteral("=failed"))) {
                        *why = text.mid(8).right(400);
                        return false;
                    }
                    said = text.isEmpty() ? said : text;
                }
                if (cancel) {
                    stop();
                    return false;
                }
                if (process_->state() != QProcess::Running) {
                    if (!fresh)
                        break;   // it had just ended by itself: once more, with a new one
                    *why = said.isEmpty() ? process_->errorString() : said.right(400);
                    return false;
                }
                process_->waitForReadyRead(50);
            }
        }
    }

    void stop()
    {
        if (process_ && process_->state() != QProcess::NotRunning) {
            process_->kill();
            process_->waitForFinished(3000);
        }
        delete process_;
        process_ = nullptr;
    }

private:
    bool start(const QString& python, const QString& script, QString* why)
    {
        stop();
        process_ = new QProcess(this);
#ifdef Q_OS_WIN
        process_->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* a) { a->flags |= CREATE_NO_WINDOW; });
#endif
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("PYTHONIOENCODING"), QStringLiteral("utf-8"));
        process_->setProcessEnvironment(env);
        process_->setProcessChannelMode(QProcess::MergedChannels);
        process_->start(python, {script, QStringLiteral("serve")});
        if (process_->waitForStarted(10000))
            return true;
        *why = process_->errorString();
        return false;
    }

    QProcess* process_ = nullptr;
};

QMutex lock;
QThread* thread = nullptr;
Helper* helper = nullptr;

void end()   // with the application
{
    QMutexLocker hold(&lock);
    if (!thread)
        return;
    QMetaObject::invokeMethod(helper, [] { helper->stop(); }, Qt::BlockingQueuedConnection);
    thread->quit();
    thread->wait();
    delete helper;
    delete thread;
    helper = nullptr;
    thread = nullptr;
}

}  // namespace

namespace TrackPlayer {

bool ask(const QString& python, const QString& script, const QStringList& job, const std::atomic<bool>& cancel, QString* why)
{
    Helper* to = nullptr;
    {
        QMutexLocker hold(&lock);
        if (!thread) {
            thread = new QThread;
            helper = new Helper;
            helper->moveToThread(thread);
            thread->start();
            qAddPostRoutine(end);
        }
        to = helper;
    }
    bool ok = false;
    QMetaObject::invokeMethod(to, [&] { ok = to->ask(python, script, job, cancel, why); }, Qt::BlockingQueuedConnection);
    return ok;
}

}  // namespace TrackPlayer
