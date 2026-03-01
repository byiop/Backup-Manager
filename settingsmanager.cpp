#include "settingsmanager.h"
#include <QSettings>

SettingsManager::SettingsManager(QObject *parent)
    : QObject(parent)
{
}

QStringList SettingsManager::getSources() const
{
    QSettings s;
    return s.value(KEY_SOURCES, QStringList{}).toStringList();
}

QString SettingsManager::getDestination() const
{
    QSettings s;
    return s.value(KEY_DEST, QString{}).toString();
}

void SettingsManager::setSources(const QStringList &sources)
{
    QSettings s;
    s.setValue(KEY_SOURCES, sources);
}

void SettingsManager::setDestination(const QString &destination)
{
    QSettings s;
    s.setValue(KEY_DEST, destination);
}
