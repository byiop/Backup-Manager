#include "mainwindow.h"
#include "ui_mainwindow.h"

#include "backupmanager.h"
#include "settingsmanager.h"

#include <QFileDialog>
#include <QMessageBox>
#include <QFileInfo>
#include <QDir>
#include <QAbstractItemView>

static QString canonicalOrAbsolute(const QString &path)
{
    QFileInfo fi(path);
    if (fi.exists())
        return fi.canonicalFilePath();
    return QDir(path).absolutePath();
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent),
    ui(new Ui::MainWindow),
    backupManager(new BackupManager(this)),
    settingsManager(new SettingsManager(this))
{
    ui->setupUi(this);

    // При старте ничего не выбрано
    ui->sourceList->clear();
    ui->destinationEdit->clear();

    // Запрет редактирования/драг-дропа списка (чтобы элементы не "подменялись")
    ui->sourceList->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ui->sourceList->setDragEnabled(false);
    ui->sourceList->setAcceptDrops(false);
    ui->sourceList->setDropIndicatorShown(false);
    ui->sourceList->setDragDropMode(QAbstractItemView::NoDragDrop);

    // destination через кнопку
    ui->destinationEdit->setReadOnly(true);

    // кнопки
    connect(ui->addSourceButton, &QPushButton::clicked, this, &MainWindow::onAddSourceClicked);
    connect(ui->setDestinationButton, &QPushButton::clicked, this, &MainWindow::onSetDestinationClicked);
    connect(ui->restoreButton, &QPushButton::clicked, this, &MainWindow::onRestoreClicked);

    connect(ui->startButton, &QPushButton::clicked, this, &MainWindow::onStartBackupClicked);
    connect(ui->pauseButton, &QPushButton::clicked, this, &MainWindow::onPauseResumeClicked);
    connect(ui->cancelButton, &QPushButton::clicked, this, &MainWindow::onCancelClicked);

    // сигналы
    connect(backupManager, &BackupManager::progressUpdated, this, &MainWindow::onBackupProgress);
    connect(backupManager, &BackupManager::logMessage, this, &MainWindow::onLogMessage);
    connect(backupManager, &BackupManager::backupFinished, this, &MainWindow::onBackupFinished);

    // UI
    ui->progressBar->setValue(0);
    ui->pauseButton->setEnabled(false);
    ui->cancelButton->setEnabled(false);
}

MainWindow::~MainWindow()
{
    delete ui;
}

QStringList MainWindow::currentSources() const
{
    QStringList sources;
    for (int i = 0; i < ui->sourceList->count(); ++i)
        sources << ui->sourceList->item(i)->text();
    return sources;
}

bool MainWindow::validatePaths(const QStringList &sources, const QString &destination, QString *errorText) const
{
    if (sources.isEmpty()) {
        if (errorText) *errorText = "Не выбран объект копирования (папка-источник).";
        return false;
    }

    if (destination.trimmed().isEmpty()) {
        if (errorText) *errorText = "Не выбран путь копирования (папка назначения).";
        return false;
    }

    QFileInfo dstFi(destination);
    if (!dstFi.exists() || !dstFi.isDir()) {
        if (errorText) *errorText = "Путь копирования должен быть существующей папкой назначения.";
        return false;
    }

    const QString dstCanon = canonicalOrAbsolute(destination);

    for (const QString &src : sources) {
        QFileInfo sfi(src);
        if (!sfi.exists() || !sfi.isDir()) {
            if (errorText) *errorText = "Объект копирования должен быть существующей папкой: " + src;
            return false;
        }

        const QString srcCanon = sfi.canonicalFilePath();

        // dest == src
        if (!srcCanon.isEmpty() && !dstCanon.isEmpty() && dstCanon == srcCanon) {
            if (errorText) *errorText = "Путь копирования не может совпадать с объектом копирования:\n" + dstCanon;
            return false;
        }

        // dest внутри src
        if (!srcCanon.isEmpty() && !dstCanon.isEmpty()
            && dstCanon.startsWith(srcCanon + QDir::separator())) {
            if (errorText) *errorText =
                    "Путь копирования находится внутри папки-источника (копирование самого себя запрещено):\n"
                    + dstCanon + "\n⊂\n" + srcCanon;
            return false;
        }
    }

    return true;
}

void MainWindow::setUiBusy(bool busy)
{
    ui->addSourceButton->setEnabled(!busy);
    ui->setDestinationButton->setEnabled(!busy);
    ui->restoreButton->setEnabled(!busy);

    ui->startButton->setEnabled(!busy);
    ui->strategyComboBox->setEnabled(!busy);

    ui->pauseButton->setEnabled(busy);
    ui->cancelButton->setEnabled(busy);

    if (!busy) {
        paused = false;
        ui->pauseButton->setText("Пауза");
    }
}

void MainWindow::onAddSourceClicked()
{
    // убираем выделение, чтобы список не пытался редактироваться
    ui->sourceList->clearSelection();
    ui->destinationEdit->setFocus();

    const QString dir = QFileDialog::getExistingDirectory(this, "Выберите объект копирования (папку-источник)");
    if (dir.isEmpty())
        return;

    // no duplicates
    for (int i = 0; i < ui->sourceList->count(); ++i) {
        if (ui->sourceList->item(i)->text() == dir)
            return;
    }

    ui->sourceList->addItem(dir);

    // сохранение
    settingsManager->setSources(currentSources());

    ui->logEdit->appendPlainText(QString("Объект копирования добавлен: %1").arg(dir));
}

void MainWindow::onSetDestinationClicked()
{
    ui->sourceList->clearSelection();
    ui->destinationEdit->setFocus();

    const QString dir = QFileDialog::getExistingDirectory(this, "Выберите путь копирования (папку назначения)");
    if (dir.isEmpty())
        return;

    ui->destinationEdit->setText(dir);

    // сохранение
    settingsManager->setDestination(dir);

    ui->logEdit->appendPlainText(QString("Путь копирования выбран: %1").arg(dir));
}

void MainWindow::onRestoreClicked()
{
    ui->sourceList->clear();
    ui->destinationEdit->clear();

    const QStringList sources = settingsManager->getSources();
    const QString dest = settingsManager->getDestination();

    if (!sources.isEmpty())
        ui->sourceList->addItems(sources);

    if (!dest.isEmpty())
        ui->destinationEdit->setText(dest);

    ui->logEdit->appendPlainText("Настройки восстановлены.");
}

void MainWindow::onStartBackupClicked()
{
    const QStringList sources = currentSources();
    const QString destination = ui->destinationEdit->text().trimmed();

    QString err;
    if (!validatePaths(sources, destination, &err)) {
        QMessageBox::warning(this, "Ошибка", err);
        return;
    }

    ui->progressBar->setValue(0);
    ui->logEdit->appendPlainText("=== Backup started ===");
    setUiBusy(true);

    BackupManager::CopyStrategy strategy = BackupManager::CopyStrategy::Overwrite;
    switch (ui->strategyComboBox->currentIndex()) {
    case 0: strategy = BackupManager::CopyStrategy::Overwrite; break;
    case 1: strategy = BackupManager::CopyStrategy::SkipExisting; break;
    case 2: strategy = BackupManager::CopyStrategy::CompareAndSkip; break;
    default: break;
    }

    backupManager->startBackup(sources, destination, strategy);
}

void MainWindow::onPauseResumeClicked()
{
    paused = !paused;
    backupManager->setPaused(paused);
    ui->pauseButton->setText(paused ? "Продолжить" : "Пауза");
    ui->logEdit->appendPlainText(paused ? "⏸ Пауза" : "▶ Продолжение");
}

void MainWindow::onCancelClicked()
{
    backupManager->cancel();
    ui->logEdit->appendPlainText("⛔ Отмена запрошена...");
}

void MainWindow::onBackupProgress(int percent)
{
    ui->progressBar->setValue(percent);
}

void MainWindow::onLogMessage(const QString &message)
{
    ui->logEdit->appendPlainText(message);
}

void MainWindow::onBackupFinished(bool success, const QStringList &errors, bool canceled)
{
    setUiBusy(false);

    if (canceled) {
        ui->logEdit->appendPlainText("=== Backup canceled ===");
        QMessageBox::information(this, "Бэкап", "Операция отменена.");
        return;
    }

    if (success) {
        ui->progressBar->setValue(100);
        ui->logEdit->appendPlainText("=== Backup finished successfully ===");
        QMessageBox::information(this, "Бэкап", "Резервное копирование завершено успешно.");
        return;
    }

    ui->logEdit->appendPlainText("=== Backup finished with errors ===");
    for (const QString &e : errors)
        ui->logEdit->appendPlainText("• " + e);

    QMessageBox::warning(this, "Ошибки бэкапа", errors.join("\n"));
}
