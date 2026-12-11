#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

class AppCore;

// Web link check and approved cleanup.
//   scan():    checks every web card in the background (dockly_linkcheck.py) and emits scanFinished.
//              Nothing is changed by a scan.
//   cleanup(): removes only cards the user approved from the last report, and only confirmed dead ones
//              (not_found, invalid). A backup is written first; if it fails nothing is removed.
//              Each removal is verified and written to web-cleanup.log.
class WebCleanup : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    WebCleanup(AppCore *core, const QString &dataDir);

    bool busy() const { return m_busy; }

    Q_INVOKABLE bool scan();
    Q_INVOKABLE bool cleanup(const QStringList &ids);
    Q_INVOKABLE QVariantMap lastReport() const { return m_report; }

signals:
    void busyChanged();
    void scanFinished(const QVariantMap &report);
    void cleanupFinished(const QVariantMap &summary);

private:
    void finishScan(const QVariantMap &report);
    void saveCache(const QVariantList &results);
    QVariantMap loadCache() const;
    void audit(const QVariantMap &entry) const;

    AppCore *m_core;
    QString m_dataDir;
    bool m_busy = false;
    int m_scanId = 0;
    QVariantMap m_report;  // last scan report; cleanup only accepts ids from here
};
