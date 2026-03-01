#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QStringList>

class BackupManager;
class SettingsManager;

namespace Ui {
class MainWindow;
}

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void onAddSourceClicked();        // Что копируем
    void onSetDestinationClicked();   // Куда копируем
    void onRestoreClicked();          // Восстановить из настроек

    void onStartBackupClicked();
    void onPauseResumeClicked();
    void onCancelClicked();

    void onBackupProgress(int percent);
    void onLogMessage(const QString &message);
    void onBackupFinished(bool success, const QStringList &errors, bool canceled);

private:
    void setUiBusy(bool busy);
    QStringList currentSources() const;
    bool validatePaths(const QStringList &sources, const QString &destination, QString *errorText) const;

private:
    Ui::MainWindow *ui = nullptr;
    BackupManager *backupManager = nullptr;
    SettingsManager *settingsManager = nullptr;
    bool paused = false;
};

#endif // MAINWINDOW_H
