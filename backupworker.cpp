#include "backupworker.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>

QString BackupWorker::strategyToString(BackupManager::CopyStrategy s)
{
    switch (s) {
    case BackupManager::CopyStrategy::Overwrite:       return "Overwrite";
    case BackupManager::CopyStrategy::SkipExisting:    return "SkipExisting";
    case BackupManager::CopyStrategy::CompareAndSkip:  return "CompareAndSkip";
    }
    return "Unknown";
}

void BackupWorker::cancel()
{
    m_cancelled.storeRelaxed(true);
    setPaused(false);
}

void BackupWorker::setPaused(bool paused)
{
    m_paused.storeRelaxed(paused);
    if (!paused) {
        QMutexLocker locker(&m_pauseMutex);
        m_pauseCv.wakeAll();
    }
}

bool BackupWorker::checkPauseCancel()
{
    if (m_cancelled.loadRelaxed())
        return false;

    if (m_paused.loadRelaxed()) {
        QMutexLocker locker(&m_pauseMutex);
        while (m_paused.loadRelaxed() && !m_cancelled.loadRelaxed())
            m_pauseCv.wait(&m_pauseMutex, 200);

        if (m_cancelled.loadRelaxed())
            return false;
    }
    return true;
}

bool BackupWorker::validateDestinationNotInsideSources(const QStringList &sources,
                                                       const QString &destination,
                                                       QStringList &errors)
{
    QFileInfo dstInfo(destination);
    const QString dstCanon = dstInfo.exists()
                                 ? dstInfo.canonicalFilePath()
                                 : QDir(destination).absolutePath();

    for (const QString &src : sources) {
        QFileInfo srcInfo(src);
        if (!srcInfo.exists())
            continue;

        if (!srcInfo.isDir())
            continue;

        const QString srcCanon = srcInfo.canonicalFilePath();
        if (srcCanon.isEmpty() || dstCanon.isEmpty())
            continue;

        if (dstCanon == srcCanon) {
            errors << QString("Destination equals source (forbidden): '%1'").arg(dstCanon);
            return false;
        }

        if (dstCanon.startsWith(srcCanon + QDir::separator())) {
            errors << QString("Destination is inside source (forbidden): '%1' ⊂ '%2'")
                          .arg(dstCanon, srcCanon);
            return false;
        }
    }
    return true;
}

bool BackupWorker::buildPlan(const QStringList &sources,
                             const QString &destination,
                             QList<FileJob> &jobs,
                             qint64 &totalBytes,
                             QStringList &errors)
{
    totalBytes = 0;
    jobs.clear();

    if (!validateDestinationNotInsideSources(sources, destination, errors))
        return false;

    QDir dstDir(destination);
    if (!dstDir.exists() && !QDir().mkpath(destination)) {
        errors << QString("Failed to create destination directory: %1").arg(destination);
        return false;
    }

    for (const QString &srcPath : sources) {
        if (!checkPauseCancel())
            return false;

        QFileInfo srcInfo(srcPath);
        if (!srcInfo.exists()) {
            errors << QString("Source does not exist: %1").arg(srcPath);
            continue;
        }

        // 1
        if (srcInfo.isFile() || srcInfo.isSymLink()) {
            FileJob job;
            job.srcRoot = srcPath;
            job.dstBase = destination;
            job.isSymlink = srcInfo.isSymLink();

            job.srcFile = srcInfo.filePath();
            job.relPath = srcInfo.fileName();                 // имя файла
            job.dstFile = QDir(destination).filePath(job.relPath);

            job.size = job.isSymlink ? 0 : srcInfo.size();

            jobs.push_back(job);
            totalBytes += job.size;
            continue;
        }

        // 2 - история
        if (srcInfo.isDir()) {
            const QString srcRoot = srcInfo.filePath();
            const QString rootName = QDir(srcRoot).dirName();
            const QString dstBase = QDir(destination).filePath(rootName);

            QDirIterator it(srcRoot,
                            QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden,
                            QDirIterator::Subdirectories);

            while (it.hasNext()) {
                if (!checkPauseCancel())
                    return false;

                it.next();
                QFileInfo fi = it.fileInfo();

                FileJob job;
                job.srcRoot = srcRoot;
                job.dstBase = dstBase;

                job.isSymlink = fi.isSymLink();
                job.srcFile = fi.filePath();

                const QString rel = QDir(srcRoot).relativeFilePath(fi.filePath());
                job.relPath = rel;
                job.dstFile = QDir(dstBase).filePath(rel);

                job.size = job.isSymlink ? 0 : fi.size();

                jobs.push_back(job);
                totalBytes += job.size;
            }
            continue;
        }

        errors << QString("Unsupported source type: %1").arg(srcPath);
    }

    if (jobs.isEmpty()) {
        errors << "No files found to copy.";
        return false;
    }

    return true;
}

bool BackupWorker::ensureParentDir(const QString &dstFile, QStringList &errors) const
{
    const QString parent = QFileInfo(dstFile).absolutePath();
    if (QDir(parent).exists())
        return true;

    if (!QDir().mkpath(parent)) {
        errors << QString("Failed to create directory: %1").arg(parent);
        return false;
    }
    return true;
}

bool BackupWorker::shouldSkipByCompare(const QString &srcFile, const QString &dstFile) const
{
    QFileInfo s(srcFile), d(dstFile);
    if (!d.exists()) return false;

    return s.size() == d.size() && s.lastModified() == d.lastModified();
}

void BackupWorker::emitProgress(qint64 copiedBytes, qint64 totalBytes)
{
    if (totalBytes <= 0) {
        emit progressUpdated(0);
        return;
    }
    const int percent = qBound(0, int((copiedBytes * 100) / totalBytes), 100);
    emit progressUpdated(percent);
}

bool BackupWorker::copyFileStreamed(const FileJob &job,
                                    BackupManager::CopyStrategy strategy,
                                    qint64 totalBytes,
                                    qint64 &copiedBytes,
                                    QStringList &errors)
{
    if (!checkPauseCancel())
        return false;

    const QString pretty = QString("[%1] %2 -> %3").arg(job.relPath, job.srcFile, job.dstFile);

    if (job.isSymlink) {
        const QString msg = QString("Symlink skipped (to avoid cycles): %1").arg(job.srcFile);
        errors << msg;
        emit logMessage(QString("⚠ SYMLINK SKIP:  %1").arg(pretty));
        return true;
    }

    if (!ensureParentDir(job.dstFile, errors)) {
        emit logMessage(QString("❌ MKDIR FAIL:    %1").arg(pretty));
        return false;
    }

    QFileInfo dstInfo(job.dstFile);
    if (dstInfo.exists()) {
        if (strategy == BackupManager::CopyStrategy::SkipExisting) {
            copiedBytes += job.size;
            emit logMessage(QString("↷ SKIP (exists): %1").arg(pretty));
            emitProgress(copiedBytes, totalBytes);
            return true;
        }

        if (strategy == BackupManager::CopyStrategy::CompareAndSkip
            && shouldSkipByCompare(job.srcFile, job.dstFile)) {
            copiedBytes += job.size;
            emit logMessage(QString("↷ SKIP (same):   %1").arg(pretty));
            emitProgress(copiedBytes, totalBytes);
            return true;
        }

        if (!QFile::remove(job.dstFile)) {
            const QString msg = QString("Failed to remove existing file: %1").arg(job.dstFile);
            errors << msg;
            emit logMessage(QString("❌ OVERWRITE:     %1").arg(pretty));
            return false;
        } else {
            emit logMessage(QString("🗑 OVERWRITE:     %1").arg(pretty));
        }
    }

    QFile in(job.srcFile);
    if (!in.open(QIODevice::ReadOnly)) {
        errors << QString("Cannot open for reading: %1").arg(job.srcFile);
        emit logMessage(QString("❌ READ OPEN:     %1").arg(pretty));
        return false;
    }

    QFile out(job.dstFile);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        errors << QString("Cannot open for writing: %1").arg(job.dstFile);
        emit logMessage(QString("❌ WRITE OPEN:    %1").arg(pretty));
        return false;
    }

    constexpr qint64 BUF = 1 << 20;
    QByteArray buf;
    buf.resize(int(BUF));

    qint64 localCopied = 0;

    while (!in.atEnd()) {
        if (!checkPauseCancel())
            return false;

        const qint64 n = in.read(buf.data(), buf.size());
        if (n < 0) {
            errors << QString("Read error: %1").arg(job.srcFile);
            emit logMessage(QString("❌ READ FAIL:     %1").arg(pretty));
            return false;
        }

        if (out.write(buf.constData(), n) != n) {
            errors << QString("Write error: %1").arg(job.dstFile);
            emit logMessage(QString("❌ WRITE FAIL:    %1").arg(pretty));
            return false;
        }

        localCopied += n;
        copiedBytes += n;
        emitProgress(copiedBytes, totalBytes);
    }

    out.flush();
    out.close();
    in.close();

    QFileInfo srcInfo(job.srcFile);
    QFile dst(job.dstFile);
    dst.setPermissions(srcInfo.permissions());

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    dst.setFileTime(srcInfo.fileTime(QFileDevice::FileModificationTime),
                    QFileDevice::FileModificationTime);
#endif

    emit logMessage(QString("✅ COPIED:        %1  (%2 bytes)")
                        .arg(pretty)
                        .arg(localCopied));
    return true;
}

void BackupWorker::startBackup(QStringList sources,
                               QString destination,
                               BackupManager::CopyStrategy strategy)
{
    m_cancelled.storeRelaxed(false);
    m_paused.storeRelaxed(false);

    QStringList errors;
    QList<FileJob> jobs;
    qint64 totalBytes = 0;
    qint64 copiedBytes = 0;

    emit logMessage("========================================");
    emit logMessage("Backup started");
    emit logMessage("Strategy:    " + strategyToString(strategy));
    emit logMessage("Destination: " + destination);
    for (const QString &s : sources)
        emit logMessage("Source:      " + s);
    emit logMessage("========================================");

    emit logMessage("Scanning files...");
    if (!buildPlan(sources, destination, jobs, totalBytes, errors)) {
        const bool canceled = m_cancelled.loadRelaxed();
        emit logMessage("❌ Failed to build plan.");
        emit backupFinished(false, errors, canceled);
        return;
    }

    emit logMessage("=== PLAN ===");
    emit logMessage(QString("Files:      %1").arg(jobs.size()));
    emit logMessage(QString("TotalBytes: %1").arg(totalBytes));
    emit logMessage("============");

    if (totalBytes == 0) {
        emit logMessage("Nothing to copy (totalBytes=0).");
        emit progressUpdated(100);
        emit backupFinished(errors.isEmpty(), errors, false);
        return;
    }

    emit progressUpdated(0);

    bool ok = true;

    for (const FileJob &job : jobs) {
        if (!checkPauseCancel()) {
            ok = false;
            break;
        }

        if (!copyFileStreamed(job, strategy, totalBytes, copiedBytes, errors)) {
            ok = false;
        }
    }

    const bool canceled = m_cancelled.loadRelaxed();
    const bool success = ok && errors.isEmpty() && !canceled;

    if (canceled) {
        emit logMessage("⛔ Backup canceled by user.");
    } else if (success) {
        emit logMessage("🎉 Backup finished successfully.");
        emit progressUpdated(100);
    } else {
        emit logMessage("⚠ Backup finished with errors.");
    }

    emit logMessage("========================================");
    emit logMessage("Backup finished");
    emit logMessage(QString("Success: %1 | Canceled: %2 | Errors: %3")
                        .arg(success ? "true" : "false")
                        .arg(canceled ? "true" : "false")
                        .arg(errors.size()));
    emit logMessage("========================================");

    emit backupFinished(success, errors, canceled);
}
