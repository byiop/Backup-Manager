#ifndef BACKUPWORKER_H
#define BACKUPWORKER_H

#include <QObject>
#include <QStringList>
#include <QAtomicInteger>
#include <QMutex>
#include <QWaitCondition>

#include "backupmanager.h"

class BackupWorker : public QObject {
    Q_OBJECT
public slots:
    void startBackup(QStringList sources, QString destination, BackupManager::CopyStrategy strategy);
    void cancel();
    void setPaused(bool paused);

signals:
    void progressUpdated(int percent);
    void logMessage(QString message);
    void backupFinished(bool success, QStringList errors, bool canceled);

private:
    struct FileJob {
        QString srcRoot;
        QString dstBase;
        QString relPath;
        QString srcFile;
        QString dstFile;
        qint64  size = 0;
        bool    isSymlink = false;
    };

    bool validateDestinationNotInsideSources(const QStringList &sources,
                                             const QString &destination,
                                             QStringList &errors);

    bool buildPlan(const QStringList &sources,
                   const QString &destination,
                   QList<FileJob> &jobs,
                   qint64 &totalBytes,
                   QStringList &errors);

    bool copyFileStreamed(const FileJob &job,
                          BackupManager::CopyStrategy strategy,
                          qint64 totalBytes,
                          qint64 &copiedBytes,
                          QStringList &errors);

    bool shouldSkipByCompare(const QString &srcFile, const QString &dstFile) const;
    bool ensureParentDir(const QString &dstFile, QStringList &errors) const;

    void emitProgress(qint64 copiedBytes, qint64 totalBytes);
    bool checkPauseCancel();

    static QString strategyToString(BackupManager::CopyStrategy s);

private:
    QAtomicInteger<bool> m_cancelled{false};
    QAtomicInteger<bool> m_paused{false};
    QMutex m_pauseMutex;
    QWaitCondition m_pauseCv;
};

#endif
