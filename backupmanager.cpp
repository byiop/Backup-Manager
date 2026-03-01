#include "backupmanager.h"
#include "backupworker.h"

BackupManager::BackupManager(QObject *parent)
    : QObject(parent),
    workerThread(new QThread(this)),
    worker(new BackupWorker())
{
    worker->moveToThread(workerThread);

    connect(this, &BackupManager::startBackupSignal,
            worker, &BackupWorker::startBackup,
            Qt::QueuedConnection);

    connect(this, &BackupManager::cancelRequested,
            worker, &BackupWorker::cancel,
            Qt::QueuedConnection);

    connect(this, &BackupManager::pauseRequested,
            worker, &BackupWorker::setPaused,
            Qt::QueuedConnection);

    connect(worker, &BackupWorker::progressUpdated,
            this, &BackupManager::progressUpdated);

    connect(worker, &BackupWorker::logMessage,
            this, &BackupManager::logMessage);

    connect(worker, &BackupWorker::backupFinished,
            this, &BackupManager::backupFinished);

    connect(worker, &BackupWorker::backupFinished,
            workerThread, &QThread::quit);

    connect(workerThread, &QThread::finished,
            worker, &QObject::deleteLater);

    connect(workerThread, &QThread::finished,
            workerThread, &QObject::deleteLater);
}

BackupManager::~BackupManager()
{
    if (workerThread && workerThread->isRunning()) {
        emit cancelRequested();
        workerThread->quit();
        workerThread->wait();
    }
}

void BackupManager::startBackup(const QStringList &sources,
                                const QString &destination,
                                CopyStrategy strategy)
{
    if (workerThread && !workerThread->isRunning())
        workerThread->start();


    emit startBackupSignal(sources, destination, strategy);
}

void BackupManager::cancel()
{
    emit cancelRequested();
}

void BackupManager::setPaused(bool paused)
{
    emit pauseRequested(paused);
}
