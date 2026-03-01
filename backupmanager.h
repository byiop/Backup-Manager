#ifndef BACKUPMANAGER_H
#define BACKUPMANAGER_H

#include <QObject>
#include <QThread>
#include <QStringList>

class BackupWorker;

class BackupManager : public QObject {
    Q_OBJECT
public:
    enum class CopyStrategy {
        Overwrite,
        SkipExisting,
        CompareAndSkip
    };
    Q_ENUM(CopyStrategy)

    explicit BackupManager(QObject *parent = nullptr);
    ~BackupManager() override;

    void startBackup(const QStringList &sources,
                     const QString &destination,
                     CopyStrategy strategy);

    void cancel();
    void setPaused(bool paused);

signals:
    void startBackupSignal(QStringList sources, QString destination, BackupManager::CopyStrategy strategy);
    void cancelRequested();
    void pauseRequested(bool paused);

    void progressUpdated(int percent);
    void logMessage(QString message);
    void backupFinished(bool success, QStringList errors, bool canceled);

private:
    QThread *workerThread = nullptr;
    BackupWorker *worker = nullptr;
};

#endif // BACKUPMANAGER_H
