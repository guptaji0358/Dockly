#include "webcleanup.h"

#include "appcore.h"
#include "pyhelper.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QTimer>
#include <QUrl>

namespace {
constexpr int kProtocol = 1;
constexpr int kProcessTimeoutMs = 300000; // the engine stops itself after 240 s
constexpr qint64 kMaxReply = 8 * 1024 * 1024;
constexpr int kCacheKeepDays = 2;

// Only these states may be cleaned. Everything else is reported and left alone.
bool cleanable(const QString &state) { return state == QLatin1String("CONFIRMED_BROKEN"); }

// Only answers the engine may reuse from the cache. BROKEN is never reused: it is always revalidated.
bool cacheable(const QString &state)
{
    return state == QLatin1String("VERIFIED_WORKING") || state == QLatin1String("REDIRECTED_TO_VALID_RESOURCE")
        || state == QLatin1String("INVALID_URL");
}

QString checkerScript()
{
    const QString helper = PyHelper::script(); // dockly_import.py sits in the same folder
    if (helper.isEmpty())
        return {};
    const QString path = QFileInfo(helper).dir().filePath(QStringLiteral("dockly_linkcheck.py"));
    return QFile::exists(path) ? path : QString();
}

// Fresh check of the given cards with the cache disabled, run right before removal.
// Returns id -> result. An empty map means the recheck could not run: nothing may be removed then.
QHash<QString, QVariantMap> recheck(const QVariantList &urls)
{
    const QString python = PyHelper::interpreter();
    const QString script = checkerScript();
    if (python.isEmpty() || script.isEmpty() || urls.isEmpty())
        return {};
    QJsonObject request{{"v", kProtocol}, {"urls", QJsonArray::fromVariantList(urls)}, {"cache", QJsonObject()}};
    QProcess p;
    p.start(python, {"-I", "-B", script});
    if (!p.waitForStarted(10000))
        return {};
    p.write(QJsonDocument(request).toJson(QJsonDocument::Compact));
    p.closeWriteChannel();
    if (!p.waitForFinished(kProcessTimeoutMs)) {
        p.kill();
        return {};
    }
    const QByteArray raw = p.readAllStandardOutput();
    const QJsonObject root = raw.size() > kMaxReply ? QJsonObject() : QJsonDocument::fromJson(raw).object();
    if (root.value("v").toInt() != kProtocol || !root.value("ok").toBool())
        return {};
    QHash<QString, QVariantMap> fresh;
    for (const QJsonValue &rv : root.value("results").toArray()) {
        const QVariantMap r = rv.toObject().toVariantMap();
        fresh.insert(r.value("id").toString(), r);
    }
    return fresh;
}

} // namespace

WebCleanup::WebCleanup(AppCore *core, const QString &dataDir) : QObject(core), m_core(core), m_dataDir(dataDir) {}

QVariantMap WebCleanup::loadCache() const
{
    QFile f(m_dataDir + QStringLiteral("/linkcheck-cache.json"));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object().toVariantMap();
}

void WebCleanup::saveCache(const QVariantList &results)
{
    // Keeps one definitive answer per address; entries older than kCacheKeepDays are dropped.
    QVariantMap cache = loadCache();
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    for (const QVariant &v : results) {
        const QVariantMap r = v.toMap();
        const QString url = r.value("url").toString();
        if (url.isEmpty() || r.value("cached").toBool() || !cacheable(r.value("state").toString()))
            continue;
        cache.insert(url, QVariantMap{{"state", r.value("state")}, {"status", r.value("status")}, {"at", r.value("at")}});
    }
    QVariantMap kept;
    for (auto it = cache.constBegin(); it != cache.constEnd(); ++it) {
        const qint64 at = it.value().toMap().value("at").toLongLong();
        if (now - at <= qint64(kCacheKeepDays) * 86400)
            kept.insert(it.key(), it.value());
    }
    QSaveFile f(m_dataDir + QStringLiteral("/linkcheck-cache.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(QJsonObject::fromVariantMap(kept)).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

void WebCleanup::audit(const QVariantMap &entry) const
{
    QFile f(m_dataDir + QStringLiteral("/web-cleanup.log"));
    if (!f.open(QIODevice::Append | QIODevice::Text))
        return;
    QVariantMap line = entry;
    line.insert("time", QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    f.write(QJsonDocument(QJsonObject::fromVariantMap(line)).toJson(QJsonDocument::Compact) + "\n");
}

bool WebCleanup::scan()
{
    if (m_busy)
        return false;
    const QString python = PyHelper::interpreter();
    const QString script = checkerScript();
    if (python.isEmpty() || script.isEmpty()) {
        emit scanFinished({{"ok", false}, {"error", QStringLiteral("Dockly's Python folder is missing, so links can't be checked.")}});
        return false;
    }

    const QVariantList links = m_core->webLinksForCheck();
    QVariantList urls;
    QHash<QString, QVariantMap> byId;
    for (const QVariant &v : links) {
        const QVariantMap l = v.toMap();
        urls.append(QVariantMap{{"id", l.value("id")}, {"url", l.value("url")}});
        byId.insert(l.value("id").toString(), l);
    }
    m_busy = true;
    emit busyChanged();
    ++m_scanId;

    QJsonObject request{{"v", kProtocol}, {"urls", QJsonArray::fromVariantList(urls)},
                        {"cache", QJsonObject::fromVariantMap(loadCache())}};

    auto *process = new QProcess(this);
    auto finish = [this, process](const QVariantMap &report) {
        process->deleteLater();
        m_busy = false;
        emit busyChanged();
        finishScan(report);
    };
    connect(process, &QProcess::finished, this, [this, process, byId, finish](int code, QProcess::ExitStatus status) {
        Q_UNUSED(code);
        QVariantMap fail{{"ok", false}, {"error", QStringLiteral("The link check stopped unexpectedly.")}};
        if (status != QProcess::NormalExit) {
            finish(fail);
            return;
        }
        const QByteArray raw = process->readAllStandardOutput();
        const QJsonObject root = raw.size() > kMaxReply ? QJsonObject() : QJsonDocument::fromJson(raw).object();
        if (root.value("v").toInt() != kProtocol || !root.value("ok").toBool()) {
            const QString err = root.value("error").toString();
            finish({{"ok", false}, {"error", err.isEmpty() ? QStringLiteral("The link check sent an answer Dockly couldn't read.") : err}});
            return;
        }
        // Keep only answers for ids we asked about; the URL must match what we sent.
        QVariantList results;
        for (const QJsonValue &rv : root.value("results").toArray()) {
            const QVariantMap r = rv.toObject().toVariantMap();
            const QString id = r.value("id").toString();
            if (!byId.contains(id) || byId.value(id).value("url").toString() != r.value("url").toString())
                continue;
            results.append(r);
        }
        QVariantMap counts;
        for (const QString &k : {"VERIFIED_WORKING", "REDIRECTED_TO_VALID_RESOURCE", "AUTHENTICATION_REQUIRED",
                                 "ACCESS_RESTRICTED", "TEMPORARY_FAILURE", "POSSIBLY_MOVED", "UNVERIFIED",
                                 "CONFIRMED_BROKEN", "INVALID_URL", "SKIPPED"})
            counts.insert(k, 0);
        QVariantList problems;
        int cleanableCount = 0;
        for (const QVariant &rv : results) {
            const QVariantMap r = rv.toMap();
            const QString state = r.value("state").toString();
            counts.insert(state, counts.value(state).toInt() + 1);
            if (r.value("cached").toBool())
                counts.insert("cached", counts.value("cached").toInt() + 1);
            if (state == QLatin1String("VERIFIED_WORKING") || state == QLatin1String("REDIRECTED_TO_VALID_RESOURCE"))
                continue; // reachable: never reported as a problem
            const QVariantMap l = byId.value(r.value("id").toString());
            QVariantMap p = r;
            p.insert("name", l.value("name"));
            p.insert("collections", l.value("collections"));
            p.insert("favorite", l.value("favorite"));
            p.insert("cleanable", cleanable(state));
            if (cleanable(state))
                ++cleanableCount;
            problems.append(p);
        }
        saveCache(results);
        finish({{"ok", true}, {"scanned", results.size()}, {"counts", counts}, {"items", problems},
                {"cleanable", cleanableCount}, {"checkedAt", QDateTime::currentDateTime().toString(Qt::ISODate)}});
    });
    QTimer::singleShot(kProcessTimeoutMs, process, [process] { process->kill(); });
    process->setStandardErrorFile(QProcess::nullDevice());
    process->start(python, {"-I", "-B", script});
    process->write(QJsonDocument(request).toJson(QJsonDocument::Compact));
    process->closeWriteChannel();
    return true;
}

void WebCleanup::finishScan(const QVariantMap &report)
{
    if (report.value("ok").toBool()) {
        m_report = report;
        m_report.insert("scanId", m_scanId);
    } else {
        m_report = {};
    }
    emit scanFinished(report.value("ok").toBool() ? m_report : report);
}

bool WebCleanup::cleanup(const QStringList &ids)
{
    QVariantList cleaned, skipped, failed, remaining;
    QVariantMap summary{{"ok", true}};

    // Approved ids must come from the last report and be cleanable there.
    QHash<QString, QVariantMap> approved;
    for (const QVariant &v : m_report.value("items").toList()) {
        const QVariantMap p = v.toMap();
        if (p.value("cleanable").toBool())
            approved.insert(p.value("id").toString(), p);
    }
    QStringList toDo;
    for (const QString &id : ids) {
        if (approved.contains(id))
            toDo.append(id);
        else
            skipped.append(QVariantMap{{"id", id}, {"reason", QStringLiteral("not in the approved report")}});
    }
    if (toDo.isEmpty()) {
        summary.insert("cleaned", cleaned);
        summary.insert("skipped", skipped);
        summary.insert("failed", failed);
        summary.insert("remaining", remaining);
        emit cleanupFinished(summary);
        return true;
    }

    // Revalidate right before removal: only cards that are still BROKEN on a fresh check go on.
    QVariantList toRecheck;
    for (const QString &id : toDo)
        toRecheck.append(QVariantMap{{"id", id}, {"url", approved.value(id).value("url")}});
    const QHash<QString, QVariantMap> fresh = recheck(toRecheck);
    if (fresh.isEmpty()) {
        summary.insert("ok", false);
        summary.insert("error", QStringLiteral("No changes made: the links could not be rechecked."));
        emit cleanupFinished(summary);
        return false;
    }
    QStringList stillBroken;
    for (const QString &id : toDo) {
        const QVariantMap f = fresh.value(id);
        if (f.value("state").toString() == QLatin1String("CONFIRMED_BROKEN") && f.value("url").toString() == approved.value(id).value("url").toString())
            stillBroken.append(id);
        else
            skipped.append(QVariantMap{{"id", id}, {"name", approved.value(id).value("name")},
                                       {"reason", QStringLiteral("no longer confirmed broken on recheck")}});
    }
    toDo = stillBroken;
    if (toDo.isEmpty()) {
        summary.insert("cleaned", cleaned);
        summary.insert("skipped", skipped);
        summary.insert("failed", failed);
        summary.insert("remaining", remaining);
        emit cleanupFinished(summary);
        return true;
    }

    // Rollback point: the normal backup file. If it fails, nothing is removed.
    const QString backup = m_core->defaultBackupPath();
    if (!m_core->backupTo(backup)) {
        summary.insert("ok", false);
        summary.insert("error", QStringLiteral("No changes made: the backup could not be written."));
        emit cleanupFinished(summary);
        return false;
    }
    summary.insert("backup", backup);

    for (const QString &id : toDo) {
        const QVariantMap p = approved.value(id);
        QString target;
        if (!m_core->webLinkTarget(id, &target)) {
            skipped.append(QVariantMap{{"id", id}, {"name", p.value("name")}, {"reason", QStringLiteral("already removed")}});
            continue;
        }
        if (target != p.value("url").toString()) {
            skipped.append(QVariantMap{{"id", id}, {"name", p.value("name")}, {"reason", QStringLiteral("address changed since the check")}});
            continue;
        }
        m_core->removeItem(id);
        if (m_core->webLinkTarget(id, nullptr)) {
            failed.append(QVariantMap{{"id", id}, {"name", p.value("name")}, {"reason", QStringLiteral("still present after removal")}});
            continue;
        }
        cleaned.append(QVariantMap{{"id", id}, {"name", p.value("name")}, {"url", target}, {"state", p.value("state")}});
        audit(QVariantMap{{"action", "removed"}, {"id", id}, {"name", p.value("name")}, {"url", target},
                          {"state", p.value("state")}, {"status", p.value("status")}, {"backup", backup}});
    }

    // Problems the user did not approve are still there: report them as remaining.
    for (const QVariant &v : m_report.value("items").toList()) {
        const QVariantMap p = v.toMap();
        if (m_core->webLinkTarget(p.value("id").toString(), nullptr))
            remaining.append(p);
    }

    summary.insert("cleaned", cleaned);
    summary.insert("skipped", skipped);
    summary.insert("failed", failed);
    summary.insert("remaining", remaining);
    m_report = {}; // a second cleanup needs a fresh check: idempotent for ids already handled
    emit cleanupFinished(summary);
    return failed.isEmpty();
}
