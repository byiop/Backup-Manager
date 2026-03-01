#ifndef SETTINGSMANAGER_H
#define SETTINGSMANAGER_H

#include <QObject>
#include <QStringList>

class SettingsManager : public QObject
{
    Q_OBJECT
public:
    explicit SettingsManager(QObject *parent = nullptr);

    QStringList getSources() const;
    QString getDestination() const;

    void setSources(const QStringList &sources);
    void setDestination(const QString &destination);

private:
    static constexpr const char* KEY_SOURCES = "backup/sources";
    static constexpr const char* KEY_DEST    = "backup/destination";
};

#endif
