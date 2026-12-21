#include "connectors.h"
#include "httpfetch.h"

#include "appcore.h"
#include "dockly_native.h"
#include "pyhelper.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageAuthenticationCode>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>


namespace {
constexpr int kDefaultPort = 47821;
constexpr int kMaxRequest = int(DN_BRIDGE_MAX_REQUEST);
constexpr int kMaxClients = 32;
constexpr int kRequestTimeoutMs = 10000; // a request that has not finished by then is dropped

QVariantMap entry(const QString &name, const QString &target, const QString &sub = {})
{
    return {{"name", name}, {"target", target}, {"sub", sub}};
}

bool isHttpUrl(const QString &s)
{
    const QUrl u(s, QUrl::StrictMode);
    const QString scheme = u.scheme().toLower();
    return u.isValid() && !u.host().isEmpty() && (scheme == "http" || scheme == "https");
}

QString bookmarksFile(const QString &browser)
{
    const QString local = qEnvironmentVariable("LOCALAPPDATA");
    if (local.isEmpty())
        return {};
    QString rel;
    if (browser == "chrome")
        rel = "/Google/Chrome/User Data/Default/Bookmarks";
    else if (browser == "edge")
        rel = "/Microsoft/Edge/User Data/Default/Bookmarks";
    else if (browser == "brave")
        rel = "/BraveSoftware/Brave-Browser/User Data/Default/Bookmarks";
    else
        return {};
    return local + rel;
}

void walkBookmarks(const QJsonObject &node, const QString &folder, QVariantList &out)
{
    if (node.value("type").toString() == "url") {
        const QString url = node.value("url").toString();
        if (isHttpUrl(url))
            out.append(entry(node.value("name").toString(), url, folder));
        return;
    }
    const QString name = node.value("name").toString();
    const QString here = folder.isEmpty() ? name : folder + " / " + name;
    for (const QJsonValue &c : node.value("children").toArray())
        walkBookmarks(c.toObject(), here, out);
}

// "file:///c%3A/Users/me/proj" -> "C:/Users/me/proj"
QString localPathFromUri(const QString &uri)
{
    const QUrl u(uri);
    if (u.scheme() != "file")
        return {};
    return u.toLocalFile();
}
} // namespace

Connectors::Connectors(AppCore *core)
    : QObject(core), m_core(core)
{
    connect(&m_server, &QTcpServer::newConnection, this, &Connectors::onConnection);
}

// ---------------------------------------------------------------------------
// Bridge server
// ---------------------------------------------------------------------------

QString Connectors::tokenPath() const { return m_core->dataFolder() + "/bridge.token"; }

void Connectors::loadToken()
{
    QFile f(tokenPath());
    if (f.open(QIODevice::ReadOnly))
        m_token = QString::fromUtf8(f.readAll()).trimmed();
    if (m_token.size() >= 24)
        return;
    regenerateToken();
}

void Connectors::regenerateToken()
{
    QByteArray raw(16, 0);
    QRandomGenerator::securelySeeded().fillRange(reinterpret_cast<quint32 *>(raw.data()), raw.size() / 4);
    m_token = QString::fromLatin1(raw.toHex());
    QFile f(tokenPath());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(m_token.toUtf8());
    emit bridgeChanged();
}

QString Connectors::pairingCode() const
{
    return m_token.isEmpty() ? QString() : QString::number(bridgePort() ? bridgePort() : m_core->settings()->integer("bridgePort")) + "." + m_token;
}

void Connectors::start()
{
    loadToken();
    if (bridgeEnabled())
        listen();
}

bool Connectors::bridgeEnabled() const { return m_core->settings()->boolean("bridgeEnabled"); }

void Connectors::setBridgeEnabled(bool on)
{
    m_core->settings()->set("bridgeEnabled", on);
    if (on) {
        if (m_token.isEmpty())
            loadToken();
        listen();
    } else {
        m_server.close();
    }
    emit bridgeChanged();
}

bool Connectors::listen()
{
    if (m_server.isListening())
        return true;
    const int wanted = m_core->settings()->integer("bridgePort");
    // loopback only: nothing outside this PC can reach it
    if (!m_server.listen(QHostAddress::LocalHost, quint16(wanted > 0 ? wanted : kDefaultPort)))
        m_server.listen(QHostAddress::LocalHost, 0); // port taken: let the OS pick one
    emit bridgeChanged();
    return m_server.isListening();
}

void Connectors::onConnection()
{
    while (QTcpSocket *sock = m_server.nextPendingConnection()) {
        // any local program can connect without the pairing code: bound what that can cost
        if (m_buffers.size() >= kMaxClients) {
            sock->abort();
            sock->deleteLater();
            continue;
        }
        m_buffers.insert(sock, {});
        sock->setReadBufferSize(kMaxRequest + 1);
        QTimer::singleShot(kRequestTimeoutMs, sock, [sock] { sock->abort(); });
        connect(sock, &QTcpSocket::readyRead, this, [this, sock] { onReadyRead(sock); });
        connect(sock, &QTcpSocket::disconnected, this, [this, sock] {
            m_buffers.remove(sock);
            sock->deleteLater();
        });
    }
}

void Connectors::onReadyRead(QTcpSocket *sock)
{
    QByteArray &buf = m_buffers[sock];
    buf += sock->readAll();
    // Framing and access checks run in Rust (native/src/bridge.rs): any local program can send these bytes.
    const QByteArray token = m_token.toUtf8();
    dn_bridge_request req{};
    req.struct_size = sizeof(req);
    if (dn_bridge_read(reinterpret_cast<const uint8_t *>(buf.constData()), uint32_t(buf.size()),
                       reinterpret_cast<const uint8_t *>(token.constData()), uint32_t(token.size()), &req) != DN_OK) {
        sock->abort(); // fail closed
        return;
    }
    if (req.action == DN_BRIDGE_WAIT)
        return; // head or body still arriving
    if (req.action == DN_BRIDGE_TOO_LARGE) {
        respond(sock, 413, R"({"ok":false,"error":"too large"})");
        return;
    }
    const QByteArray body = buf.mid(req.body_start, req.body_len);
    const QByteArray nonce = buf.mid(req.nonce_start, req.nonce_len);
    const QByteArray origin = buf.mid(req.origin_start, req.origin_len); // empty unless an extension's
    buf.clear();
    handle(sock, req.action, body, nonce, origin);
}

void Connectors::respond(QTcpSocket *sock, int status, const QByteArray &json, const QByteArray &origin)
{
    static const QHash<int, QByteArray> reasons = {{200, "OK"}, {204, "No Content"}, {400, "Bad Request"},
                                                   {401, "Unauthorized"}, {403, "Forbidden"}, {404, "Not Found"},
                                                   {413, "Payload Too Large"}};
    QByteArray out = "HTTP/1.1 " + QByteArray::number(status) + " " + reasons.value(status, "OK") + "\r\n";
    out += "Content-Type: application/json\r\nConnection: close\r\nCache-Control: no-store\r\n";
    // only browser extensions may read answers; ordinary web pages never get CORS access, and the
    // request reader passes on no other origin
    if (!origin.isEmpty()) {
        out += "Access-Control-Allow-Origin: " + origin + "\r\n";
        out += "Access-Control-Allow-Headers: Authorization, Content-Type\r\n";
        out += "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n";
        out += "Access-Control-Allow-Private-Network: true\r\nVary: Origin\r\n";
    }
    out += "Content-Length: " + QByteArray::number(json.size()) + "\r\n\r\n" + json;
    sock->write(out);
    sock->disconnectFromHost();
}

void Connectors::handle(QTcpSocket *sock, quint32 action, const QByteArray &body, const QByteArray &nonce,
                        const QByteArray &origin)
{
    switch (action) {
    case DN_BRIDGE_BAD_LENGTH:
        respond(sock, 400, R"({"ok":false,"error":"bad length"})");
        return;
    case DN_BRIDGE_BAD_HOST:
        respond(sock, 403, R"({"ok":false,"error":"bad host"})");
        return;
    case DN_BRIDGE_PREFLIGHT:
        respond(sock, 204, {}, origin);
        return;
    case DN_BRIDGE_BAD_NONCE:
        respond(sock, 400, R"({"ok":false,"error":"bad nonce"})", origin);
        return;
    case DN_BRIDGE_HELLO: {
        // The extension asks this first, without the token: only the program that holds the same token (and
        // answers on this very port) can sign the extension's random number, so another program that took
        // over the port is never sent the token or any page address.
        const QByteArray proof = QMessageAuthenticationCode::hash(
            nonce + ':' + QByteArray::number(m_server.serverPort()), m_token.toUtf8(), QCryptographicHash::Sha256).toHex();
        respond(sock, 200, "{\"ok\":true,\"app\":\"Dockly\",\"proof\":\"" + proof + "\"}", origin);
        return;
    }
    case DN_BRIDGE_UNAUTHORIZED:
        respond(sock, 401, R"({"ok":false,"error":"not paired - paste the pairing code from Dockly"})", origin);
        return;
    default:
        break;
    }

    if (action == DN_BRIDGE_PING) {
        QJsonArray cols;
        for (const QVariant &v : m_core->collectionsList()) {
            const QVariantMap m = v.toMap();
            cols.append(QJsonObject{{"id", m["id"].toString()}, {"name", m["name"].toString()}});
        }
        const QJsonArray sites = QJsonValue::fromVariant(m_core->sites()->overview()).toArray();
        respond(sock, 200,
                QJsonDocument(QJsonObject{{"ok", true}, {"app", "Dockly"}, {"version", m_core->version()},
                                          {"collections", cols}, {"sites", sites}}).toJson(QJsonDocument::Compact), origin);
        return;
    }
    if (action == DN_BRIDGE_MATCH) {
        // which site/group a link would be filed into, and whether it is already saved
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        QJsonArray results;
        for (const QJsonValue &v : o.value("urls").toArray()) {
            QJsonObject r = QJsonObject::fromVariantMap(m_core->sites()->match(v.toString()));
            r["url"] = v.toString();
            results.append(r);
        }
        respond(sock, 200, QJsonDocument(QJsonObject{{"ok", true}, {"results", results}}).toJson(QJsonDocument::Compact), origin);
        return;
    }
    if (action == DN_BRIDGE_SITE) {
        // create a site rule from the extension, then file the links that already match it
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        // only these fields: an id would overwrite an existing site, an image path would copy a local file
        const QVariantMap asked = o.toVariantMap();
        if (!m_core->sites()->saveSite({{"name", asked.value("name")}, {"hosts", asked.value("hosts")},
                                        {"groupBy", asked.value("groupBy")}})) {
            respond(sock, 400, R"({"ok":false,"error":"a site needs a name and a host that no other site covers"})", origin);
            return;
        }
        const int organized = m_core->sites()->organizeAll();
        respond(sock, 200, QJsonDocument(QJsonObject{{"ok", true}, {"organized", organized}}).toJson(QJsonDocument::Compact), origin);
        return;
    }
    if (action == DN_BRIDGE_ADD) {
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        int added = 0, existing = 0;
        QStringList places;
        auto take = [&](const QVariantMap &m) {
            QString where;
            const int r = addFromJson(m, &where);
            if (r == 1) {
                ++added;
                places << where;
            } else if (r == 2) {
                ++existing;
            }
        };
        if (o.contains("items")) {
            for (const QJsonValue &v : o.value("items").toArray())
                take(v.toObject().toVariantMap());
        } else {
            take(o.toVariantMap());
        }
        if (added == 0 && existing == 0) {
            respond(sock, 400, R"({"ok":false,"error":"only http(s) links can be added"})", origin);
            return;
        }
        m_received += added;
        if (added > 0)
            emit receivedChanged();
        // Say where the link went, and say so when nothing new was stored.
        QString text;
        if (added == 1)
            text = QStringLiteral("Added to %1.").arg(places.first());
        else if (added > 1)
            text = QStringLiteral("Added %1 shortcuts from your browser.").arg(added);
        if (existing > 0) {
            const QString note = existing == 1 ? QStringLiteral("1 link was already in Dockly.")
                                               : QStringLiteral("%1 links were already in Dockly.").arg(existing);
            text = text.isEmpty() ? note : text + ' ' + note;
        }
        m_core->message(text, added > 0 ? LH::SuccessMessage : LH::InfoMessage);
        respond(sock, 200, QJsonDocument(QJsonObject{{"ok", true}, {"added", added}, {"existing", existing},
                                                     {"where", places.isEmpty() ? QString() : places.first()}})
                                .toJson(QJsonDocument::Compact), origin);
        return;
    }
    respond(sock, 404, R"({"ok":false,"error":"not found"})", origin);
}

int Connectors::addFromJson(const QVariantMap &o, QString *where)
{
    const QString url = o.value("url").toString().trimmed();
    if (!isHttpUrl(url))
        return 0;
    // Already saved: leave it alone and tell the caller, instead of reporting a new item.
    if (!m_core->findWeb(url).isEmpty())
        return 2;
    const QString title = o.value("title").toString().trimmed().left(120);
    // "group" files it into that group (created if needed); "noAuto" skips the site rules.
    const QString group = o.value("group").toString().trimmed();
    const bool manual = o.value("noAuto").toBool() || !group.isEmpty();
    const bool prevAuto = m_core->autoFile();
    if (manual)
        m_core->setAutoFile(false);
    const QString id = m_core->addItem(LH::Web, title, url);
    m_core->setAutoFile(prevAuto);
    if (id.isEmpty())
        return 0;
    // Work out where the link ends up, for the message: a named group, a collection, a site group, or loose.
    QString place = QStringLiteral("Web Shortcuts");
    if (!group.isEmpty()) {
        const QString gid = m_core->sites()->findOrCreateGroup(group);
        if (!gid.isEmpty()) {
            m_core->addToCollection(gid, {id});
            place = group;
        }
    } else if (!manual && prevAuto) {
        const QString siteGroup = m_core->sites()->match(url).value("group").toString();
        if (!siteGroup.isEmpty())
            place = siteGroup;
    }
    const QString col = o.value("collection").toString();
    if (!col.isEmpty() && m_core->exists(col)) {
        m_core->addToCollection(col, {id});
        place = m_core->item(col).name;
    }
    if (where)
        *where = place;

    // optional custom icon, sent by the extension as a small PNG data URL
    const QString icon = o.value("icon").toString();
    static const QString prefix = QStringLiteral("data:image/png;base64,");
    if (icon.startsWith(prefix)) {
        const QByteArray png = QByteArray::fromBase64(icon.mid(prefix.size()).toLatin1());
        const QString tmp = QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                            + QStringLiteral("/dockly_ext_icon.png");
        QFile f(tmp);
        if (f.open(QIODevice::WriteOnly)) {
            f.write(png);
            f.close();
            m_core->setItemIcon(id, tmp);
            QFile::remove(tmp);
        }
    }
    return 1;
}

// ---------------------------------------------------------------------------
// Extension helpers
// ---------------------------------------------------------------------------

void Connectors::copyPairingCode()
{
    if (QClipboard *cb = QGuiApplication::clipboard())
        cb->setText(pairingCode());
    m_core->message(QStringLiteral("Pairing code copied."));
}

QString Connectors::extensionFolder() const
{
    const QString app = QCoreApplication::applicationDirPath();
    for (const QString &rel : {"/resources/connectors/browser", "/connectors/browser", "/../connectors/browser", "/../../connectors/browser"}) {
        const QString p = QDir::cleanPath(app + rel);
        if (QFile::exists(p + "/manifest.json"))
            return QDir::toNativeSeparators(p);
    }
    return {};
}

void Connectors::openExtensionFolder()
{
    const QString p = extensionFolder();
    if (p.isEmpty())
        m_core->message(QStringLiteral("The browser extension folder wasn't found next to Dockly."), LH::FailureMessage);
    else
        QDesktopServices::openUrl(QUrl::fromLocalFile(p));
}

// ---------------------------------------------------------------------------
// Importers
// ---------------------------------------------------------------------------

QStringList Connectors::installedBrowsers() const
{
    QStringList out;
    for (const QString &b : {"chrome", "edge", "brave"})
        if (QFile::exists(bookmarksFile(b)))
            out << b;
    return out;
}

QVariantList Connectors::browserBookmarks(const QString &browser) const
{
    return bookmarksFromFile(bookmarksFile(browser));
}

QVariantList Connectors::bookmarksFromFile(const QString &path) const
{
    QVariantList out;
    if (path.isEmpty())
        return out;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return out;
    const QJsonObject roots = QJsonDocument::fromJson(f.readAll()).object().value("roots").toObject();
    for (const QString &key : {"bookmark_bar", "other", "synced"})
        if (roots.contains(key))
            walkBookmarks(roots.value(key).toObject(), {}, out);
    return out;
}

QVariantList Connectors::vscodeRecent() const
{
    QVariantList out;
    const QString db = qEnvironmentVariable("APPDATA") + "/Code/User/globalStorage/state.vscdb";
    if (!QFile::exists(db))
        return out;
    // work on a copy: VS Code may be running and holding the file
    const QString tmp = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/dockly_vscode.vscdb";
    QFile::remove(tmp);
    if (!QFile::copy(db, tmp))
        return out;

    QString json;
    {
        QSqlDatabase conn = QSqlDatabase::addDatabase("QSQLITE", "dockly_vscode");
        conn.setDatabaseName(tmp);
        conn.setConnectOptions("QSQLITE_OPEN_READONLY");
        if (conn.open()) {
            QSqlQuery q(conn);
            q.exec("SELECT value FROM ItemTable WHERE key='history.recentlyOpenedPathsList'");
            if (q.next())
                json = q.value(0).toString();
        }
    }
    QSqlDatabase::removeDatabase("dockly_vscode");
    QFile::remove(tmp);

    for (const QJsonValue &v : QJsonDocument::fromJson(json.toUtf8()).object().value("entries").toArray()) {
        const QJsonObject e = v.toObject();
        QString path = localPathFromUri(e.value("folderUri").toString());
        if (path.isEmpty())
            path = localPathFromUri(e.value("workspace").toObject().value("configPath").toString());
        if (path.isEmpty())
            continue;
        const QFileInfo fi(path);
        const QString name = path.endsWith(".code-workspace") ? fi.completeBaseName() : (fi.fileName().isEmpty() ? path : fi.fileName());
        // vscode://file/<path> opens the folder / workspace in VS Code itself
        out.append(entry(name, "vscode://file/" + path, QDir::toNativeSeparators(path)));
    }
    return out;
}

bool Connectors::firefoxInstalled() const
{
    const QString appData = qEnvironmentVariable("APPDATA");
    return !appData.isEmpty() && QFile::exists(appData + "/Mozilla/Firefox/profiles.ini");
}

void Connectors::fetchFirefox()
{
    if (m_firefoxBusy)
        return;
    m_firefoxBusy = true;
    emit firefoxBusyChanged();
    PyHelper::run(this, QStringLiteral("firefox"), [this](const PyHelper::Result &result) {
        m_firefoxBusy = false;
        emit firefoxBusyChanged();
        const bool none = result.error.isEmpty() && result.entries.isEmpty();
        emit firefoxReady(result.entries, none ? QStringLiteral("No Firefox bookmarks were found.") : result.error);
    });
}

void Connectors::fetchGithub(const QString &userIn)
{
    const QString user = userIn.trimmed();
    static const QRegularExpression valid("^[A-Za-z0-9](?:[A-Za-z0-9-]{0,38})$");
    if (!valid.match(user).hasMatch()) {
        emit githubReady({}, QStringLiteral("That doesn't look like a GitHub username."));
        return;
    }
    m_busy = true;
    emit busyChanged();

    const QUrl url(QStringLiteral("https://api.github.com/users/%1/repos?per_page=100&sort=updated").arg(user));
    httpGet(url, QStringLiteral("Dockly/%1").arg(m_core->version()), this, [this, user](const HttpResult &r) {
        m_busy = false;
        emit busyChanged();
        if (r.status == 404) {
            emit githubReady({}, QStringLiteral("No GitHub user called \"%1\".").arg(user));
            return;
        }
        if (!r.ok() || r.truncated) {
            emit githubReady({}, r.status == 403 ? QStringLiteral("GitHub rate limit reached - try again later.")
                                                 : QStringLiteral("Couldn't reach GitHub."));
            return;
        }
        QVariantList out;
        for (const QJsonValue &v : QJsonDocument::fromJson(r.body).array()) {
            const QJsonObject repo = v.toObject();
            const QString url = repo.value("html_url").toString();
            if (!isHttpUrl(url))
                continue;
            const QString desc = repo.value("description").toString();
            out.append(entry(repo.value("name").toString(), url, desc.isEmpty() ? user + " / " + repo.value("name").toString() : desc));
        }
        emit githubReady(out, out.isEmpty() ? QStringLiteral("\"%1\" has no public repositories.").arg(user) : QString());
    }, "application/vnd.github+json");
}

int Connectors::addEntries(const QVariantList &entries)
{
    QSet<QString> ids;
    QSet<QString> created; // the ids that had no card before this call
    for (const QVariant &v : entries) {
        const QVariantMap m = v.toMap();
        const QString target = m.value("target").toString();
        const bool existed = !m_core->findWeb(target).isEmpty(); // the same key addItem looks up
        const QString id = m_core->addItem(LH::Web, m.value("name").toString(), target);
        if (id.isEmpty())
            continue;
        ids.insert(id);
        if (!existed)
            created.insert(id);
    }
    if (ids.isEmpty())
        return 0;
    const int saved = ids.size() - created.size();
    if (created.isEmpty())
        m_core->message(QStringLiteral("Nothing new: %1 link(s) already in Dockly.").arg(saved), LH::InfoMessage);
    else if (saved > 0)
        m_core->message(QStringLiteral("Added %1 shortcut(s); %2 already saved.").arg(created.size()).arg(saved),
                        LH::SuccessMessage);
    else
        m_core->message(QStringLiteral("Added %1 shortcut(s).").arg(created.size()), LH::SuccessMessage);
    return ids.size();
}

int Connectors::addEntriesToNewCollection(const QVariantList &entries, const QString &name)
{
    QStringList ids;
    QSet<QString> created; // the ids that had no card before this call
    m_core->setAutoFile(false); // the user picked the group, so a site's own grouping stays out of it
    for (const QVariant &v : entries) {
        const QVariantMap m = v.toMap();
        const QString target = m.value("target").toString();
        const bool existed = !m_core->findWeb(target).isEmpty(); // the same key addItem looks up
        const QString id = m_core->addItem(LH::Web, m.value("name").toString(), target);
        if (id.isEmpty())
            continue;
        ids << id;
        if (!existed)
            created.insert(id);
    }
    m_core->setAutoFile(true);
    if (ids.isEmpty())
        return 0;
    // a category with this name already exists: add to it instead of making a twin
    const QString cname = name.trimmed();
    QString col;
    for (const QVariant &cv : m_core->collectionsList()) {
        const QVariantMap c = cv.toMap();
        if (c.value("name").toString().compare(cname, Qt::CaseInsensitive) == 0) {
            col = c.value("id").toString();
            break;
        }
    }
    if (col.isEmpty())
        col = m_core->createCollection(cname);
    if (!col.isEmpty())
        m_core->addToCollection(col, ids);
    const int saved = QSet<QString>(ids.cbegin(), ids.cend()).size() - created.size();
    if (created.isEmpty())
        m_core->message(QStringLiteral("Nothing new: %1 link(s) already saved, now in \"%2\".").arg(saved).arg(cname),
                        LH::InfoMessage);
    else if (saved > 0) // one arg() call: a "%3" typed into the name stays as typed
        m_core->message(QStringLiteral("Added %1 new repo(s) to \"%2\"; %3 already saved, also put there.")
                            .arg(QString::number(created.size()), cname, QString::number(saved)),
                        LH::SuccessMessage);
    else
        m_core->message(QStringLiteral("Added %1 repo(s) to \"%2\".").arg(created.size()).arg(cname),
                        LH::SuccessMessage);
    return ids.size();
}
