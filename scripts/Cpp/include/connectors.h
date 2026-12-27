#pragma once

#include <QHash>
#include <QObject>
#include <QTcpServer>
#include <QVariantList>

class AppCore;
class QTcpSocket;

// Connectors link Dockly with other applications:
//  - Browser bridge: a loopback-only HTTP endpoint the Chrome / Edge extension posts to, so a page
//    or link can be added as a web shortcut straight from the browser.
//  - Importers: browser bookmarks, VS Code recent projects, GitHub repositories.
// Every importer returns plain {name, target, sub} entries; the UI lets the user pick which become cards.
class Connectors : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool bridgeEnabled READ bridgeEnabled WRITE setBridgeEnabled NOTIFY bridgeChanged)
    Q_PROPERTY(bool bridgeRunning READ bridgeRunning NOTIFY bridgeChanged)
    Q_PROPERTY(int bridgePort READ bridgePort NOTIFY bridgeChanged)
    Q_PROPERTY(QString pairingCode READ pairingCode NOTIFY bridgeChanged)
    Q_PROPERTY(int received READ received NOTIFY receivedChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool firefoxBusy READ firefoxBusy NOTIFY firefoxBusyChanged)

public:
    explicit Connectors(AppCore *core);

    void start(); // after settings are loaded

    bool bridgeEnabled() const;
    void setBridgeEnabled(bool on);
    bool bridgeRunning() const { return m_server.isListening(); }
    int bridgePort() const { return m_server.isListening() ? m_server.serverPort() : 0; }
    QString pairingCode() const;
    int received() const { return m_received; }
    bool busy() const { return m_busy; }
    bool firefoxBusy() const { return m_firefoxBusy; }

    Q_INVOKABLE void regenerateToken();
    Q_INVOKABLE void copyPairingCode();
    Q_INVOKABLE QString extensionFolder() const;
    Q_INVOKABLE void openExtensionFolder();

    Q_INVOKABLE QStringList installedBrowsers() const;                 // "chrome", "edge", "brave" with a profile
    Q_INVOKABLE bool firefoxInstalled() const;
    // Every importer runs in the Python helper; each answer comes back by signal.
    Q_INVOKABLE void fetchBrowser(const QString &browser);             // async -> browserReady
    Q_INVOKABLE void fetchFirefox();                                   // async -> firefoxReady
    // User plugin <data>/plugins/<name>.py; off unless the "pluginsEnabled" setting is on. Async -> pluginReady.
    // Any error is also shown with AppCore::message.
    Q_INVOKABLE void importPlugin(const QString &name);
    Q_INVOKABLE void fetchVscode();                                    // async -> vscodeReady
    Q_INVOKABLE void fetchGithub(const QString &user);                 // async -> githubReady
    Q_INVOKABLE int addEntries(const QVariantList &entries);           // [{name, target}] as web shortcuts
    Q_INVOKABLE int addEntriesToNewCollection(const QVariantList &entries, const QString &name); // same, grouped in a new collection

signals:
    void bridgeChanged();
    void receivedChanged();
    void busyChanged();
    void githubReady(const QVariantList &entries, const QString &error, int skipped);
    void browserReady(const QString &browser, const QVariantList &entries, const QString &error, int skipped);
    void vscodeReady(const QVariantList &entries, const QString &error, int skipped);
    void firefoxBusyChanged();
    void firefoxReady(const QVariantList &entries, const QString &error, int skipped);
    void pluginReady(const QVariantList &entries, const QString &error, int skipped);

private:
    QString tokenPath() const;
    void loadToken();
    bool listen();
    void onConnection();
    void onReadyRead(QTcpSocket *sock);
    void respond(QTcpSocket *sock, int status, const QByteArray &json, const QByteArray &origin = {});
    void handle(QTcpSocket *sock, quint32 action, const QByteArray &body, const QByteArray &nonce,
                const QByteArray &origin); // action: DN_BRIDGE_*
    // 0 = not a web link, 1 = added (*where = the place it was filed), 2 = already in Dockly (nothing changed)
    int addFromJson(const QVariantMap &o, QString *where = nullptr);
    void reportSkipped(int skipped, const QString &what) const;

    AppCore *m_core;
    QTcpServer m_server;
    QHash<QTcpSocket *, QByteArray> m_buffers;
    QString m_token;
    int m_received = 0;
    bool m_busy = false;
    bool m_firefoxBusy = false;
};
