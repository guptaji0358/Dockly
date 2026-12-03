#pragma once

// Bridge request checks, guard executor and startup management as they were before they moved to Rust
// (native/src/bridge.rs, flow_exec.rs, flow_startup.rs). Only the reference for core_test.cpp.
// Needs guard_reference.h (the old identity check) before it.
#include "guardstartup.h"

#include <QHash>
#include <QRegularExpression>

namespace Port11Reference {

using namespace Guard;
using GuardReference::IdState;
using GuardReference::checkIdentity;
using GuardReference::outcomeFor;

// {verdict, body, nonce, origin sent back}
inline QList<QByteArray> readRequest(const QByteArray &buf, const QByteArray &token)
{
    constexpr int kMaxRequest = 256 * 1024;
    if (buf.size() > kMaxRequest)
        return {"large"};
    const int headEnd = buf.indexOf("\r\n\r\n");
    if (headEnd < 0)
        return {"wait"};

    const QList<QByteArray> lines = buf.left(headEnd).split('\n');
    const QList<QByteArray> reqLine = lines.value(0).trimmed().split(' ');
    QHash<QByteArray, QByteArray> headers;
    for (int i = 1; i < lines.size(); ++i) {
        const int c = lines[i].indexOf(':');
        if (c > 0)
            headers.insert(lines[i].left(c).trimmed().toLower(), lines[i].mid(c + 1).trimmed());
    }
    bool lengthOk = true;
    const int length = headers.contains("content-length") ? headers.value("content-length").toInt(&lengthOk) : 0;
    if (!lengthOk || length < 0 || length > kMaxRequest) {
        return {"length"};
    }
    if (buf.size() < headEnd + 4 + length)
        return {"wait"};

    const QByteArray body = buf.mid(headEnd + 4, length);
    const QByteArray method = reqLine.value(0), path = reqLine.value(1);
    QByteArray origin = headers.value("origin");
    if (!origin.startsWith("chrome-extension://") && !origin.startsWith("moz-extension://"))
        origin.clear();

    const QByteArray host = headers.value("host").toLower();
    const int colon = host.indexOf(':');
    const QByteArray hostName = colon < 0 ? host : host.left(colon);
    bool portOk = true;
    if (colon >= 0)
        host.mid(colon + 1).toUShort(&portOk);
    if (!portOk || (hostName != "127.0.0.1" && hostName != "localhost"))
        return {"host"};
    if (method == "OPTIONS")
        return {"preflight", {}, {}, origin};
    if (method == "GET" && path.startsWith("/hello?nonce=")) {
        const QByteArray nonce = path.mid(int(qstrlen("/hello?nonce=")));
        static const QRegularExpression hex(QStringLiteral("^[0-9a-f]{16,64}$"));
        if (!hex.match(QString::fromLatin1(nonce)).hasMatch())
            return {"nonce", {}, {}, origin};
        return {"hello", {}, nonce, origin};
    }
    if (headers.value("authorization") != QByteArray("Bearer ") + token)
        return {"unauthorized", {}, {}, origin};
    if (method == "GET" && path == "/ping") return {"ping", body, {}, origin};
    if (method == "POST" && path == "/match") return {"match", body, {}, origin};
    if (method == "POST" && path == "/site") return {"site", body, {}, origin};
    if (method == "POST" && path == "/add") return {"add", body, {}, origin};
    return {"notfound", {}, {}, origin};
}

inline ActionRecord baseRecord(const ProcInspect::Verdict &v)
{
    ActionRecord r;
    r.cardId = v.cardId; r.processName = v.proc.name; r.pid = v.proc.pid; r.created = v.proc.created;
    r.exePath = v.proc.exePath;
    return r;
}

inline QVector<ActionRecord> enforceClosed(const DryRunReport &rep, const QSet<QString> &closedCards,
                                    const QHash<QString, ClosedPolicy> &perCard, ProcessOps *ops,
                                    const StillClosed &stillClosed, const std::atomic_bool *cancel)
{
    QVector<ActionRecord> out;
    for (const Decision &d : rep.decisions) {
        if (d.action != Action::WouldStop)
            continue;
        ActionRecord r = baseRecord(d.verdict);
        auto done = [&](Outcome o, const QString &why) {
            r.outcome = o; r.acted = outcomeActed(o); r.explanation = why; out << r;
        };
        if (!closedCards.contains(d.verdict.cardId)) {
            done(Outcome::Skipped, QStringLiteral("The program is open: closed-app policy does not apply."));
            continue;
        }
        const ClosedPolicy cp = perCard.value(d.verdict.cardId);
        auto cancelled = [&] { return cancel && cancel->load(); };
        auto reopened = [&] { return stillClosed && !stillClosed(d.verdict.cardId); };
        if (cancelled()) {
            done(Outcome::Skipped, QStringLiteral("Dockly is quitting: nothing was done."));
            continue;
        }
        if (reopened()) {
            done(Outcome::Skipped, QStringLiteral("The program has been opened since the inspection: nothing was done."));
            continue;
        }
        QString why;
        if (const IdState s = checkIdentity(ops, d.verdict.proc, &why); s != IdState::Same) {
            done(outcomeFor(s), QStringLiteral("Not acted on: %1.").arg(why));
            continue;
        }
        const int asked = ops->requestClose(d.verdict.proc.pid, d.verdict.proc.created);
        if (asked > 0) {
            int waited = 0;
            bool gone = false, lost = false;
            while (waited < cp.graceMs && !cancelled()) {
                ops->sleepMs(100); waited += 100;
                const LiveIdentity id = ops->identity(d.verdict.proc.pid);
                if (id.accessDenied || id.unreadable) { lost = true; break; } // state unknown: never call it exited
                if (!id.alive || id.created != d.verdict.proc.created) { gone = true; break; }
            }
            if (lost) {
                done(Outcome::IdentityUnavailable, QStringLiteral("NOT DONE: asked to close, but the process can no longer be inspected; its state is unknown."));
                continue;
            }
            if (gone) { done(Outcome::ClosedGracefully, QStringLiteral("Asked %1 window(s) to close; it exited.").arg(asked)); continue; }
        }
        if (!cp.allowForce) {
            done(asked > 0 ? Outcome::StillRunning : Outcome::NoGracefulPath,
                 asked > 0 ? QStringLiteral("Asked to close; still running after %1 ms. Forced termination is not enabled for this card.").arg(cp.graceMs)
                           : QStringLiteral("It has no window to ask. Forced termination is not enabled for this card, so it was left running."));
            continue;
        }
        if (cancelled() || reopened()) {
            done(asked > 0 ? Outcome::StillRunning : Outcome::Skipped,
                 QStringLiteral("Not force-terminated: the program was opened again or Dockly is quitting."));
            continue;
        }
        if (const IdState s = checkIdentity(ops, d.verdict.proc, &why); s != IdState::Same) { // re-verify before the forced step
            done(s == IdState::Exited ? Outcome::ClosedGracefully : outcomeFor(s),
                 QStringLiteral("Not force-terminated: %1.").arg(why));
            continue;
        }
        QString err;
        if (ops->forceTerminate(d.verdict.proc.pid, d.verdict.proc.created, &err))
            done(Outcome::ForceTerminated, QStringLiteral("Graceful close did not work; terminated under this card's explicit force policy."));
        else
            done(Outcome::Failed, QStringLiteral("Force termination failed: %1").arg(err));
    }
    return out;
}

inline QVector<ActionRecord> applyOpen(const QVector<OpenDecision> &plan, ProcessOps *ops, const StoreRestore &store)
{
    QVector<ActionRecord> out;
    for (const OpenDecision &d : plan) {
        if (d.role != Role::Eligible)
            continue;
        ActionRecord r = baseRecord(d.verdict);
        auto done = [&](Outcome o, const QString &why) {
            r.outcome = o; r.acted = outcomeActed(o); r.explanation = why; out << r;
        };
        QString why, err;
        // The executor validates the acknowledgement itself; a hand-built or stale plan cannot skip it.
        if (d.control == Control::ForceStop && !d.forceAcknowledged) {
            done(Outcome::Skipped, QStringLiteral("Force stop requires the user's acknowledgement; process left untouched."));
            continue;
        }
        if (const IdState s = checkIdentity(ops, d.verdict.proc, &why); s != IdState::Same) {
            done(outcomeFor(s), QStringLiteral("Not acted on: %1.").arg(why));
            continue;
        }
        if (d.control == Control::LowerPriority) {
            const int now = store ? ops->priorityOf(d.verdict.proc.pid, d.verdict.proc.created) : 0;
            if (store && now != 0x40 && now != 0x4000) {
                ActionRecord before = r;
                before.priorClass = now;
                if (now == 0 || !store(before)) {
                    done(Outcome::Skipped, QStringLiteral("Its current priority could not be saved first: left as it was."));
                    continue;
                }
                r.stored = true;
            } else if (store) {
                done(Outcome::Skipped, QStringLiteral("Its priority is already this low: left as it was."));
                continue;
            }
            int prior = 0;
            if (ops->setPriority(d.verdict.proc.pid, d.verdict.proc.created, 0x4000 /*BELOW_NORMAL*/, &prior, &err)) {
                if (prior == 0x40 /*IDLE*/ || prior == 0x4000) {
                    // already this low: "lowering" an Idle process would raise it, and a second restore
                    // record would remember the lowered class as the original one
                    int unused = 0;
                    if (prior == 0x40)
                        ops->setPriority(d.verdict.proc.pid, d.verdict.proc.created, prior, &unused, &err);
                    done(Outcome::Skipped, QStringLiteral("Its priority is already this low: left as it was."));
                } else {
                    r.priorClass = prior;
                    done(Outcome::SoftApplied, QStringLiteral("Priority lowered; restorable."));
                }
            } else {
                done(Outcome::Failed, QStringLiteral("Could not lower priority: %1").arg(err));
            }
        } else if (d.control == Control::ForceStop) {
            if (ops->forceTerminate(d.verdict.proc.pid, d.verdict.proc.created, &err))
                done(Outcome::ForceTerminated, QStringLiteral("Terminated under your explicit force policy."));
            else
                done(Outcome::Failed, QStringLiteral("Force termination failed: %1").arg(err));
        }
    }
    return out;
}

inline StartupPlan planStartup(const StartupEntry &e)
{
    StartupPlan p;
    switch (e.source) {
    case StartupSource::PackagedStartupTask:
        p.managedByWindows = true;
        p.reason = QStringLiteral("Packaged app startup is managed by Windows (Settings > Apps > Startup); Dockly does not touch it.");
        break;
    case StartupSource::RunKeyHklm:
        p.reason = QStringLiteral("Machine-wide entry: changing it needs elevation, which Dockly never requests.");
        break;
    case StartupSource::ScheduledTask:
        p.reason = QStringLiteral("Scheduled tasks are not supported.");
        break;
    case StartupSource::RunKeyHkcu:
        p.actionable = e.present;
        p.reason = e.present ? QStringLiteral("User-writable, restorable.") : QStringLiteral("Entry not present.");
        break;
    case StartupSource::StartupFolder:
        p.actionable = e.present;
        p.reason = e.present ? QStringLiteral("User-writable, restorable.") : QStringLiteral("Entry not present.");
        break;
    }
    return p;
}

inline StartupAttr attributeStartup(const StartupEntry &e, const QVector<ProcInspect::CardRef> &cards)
{
    StartupAttr a;
    a.kind = Attribution::Unattributed;
    if (e.source != StartupSource::RunKeyHkcu && e.source != StartupSource::StartupFolder) {
        a.why = QStringLiteral("Unsupported source."); return a;
    }
    if (e.exeHint.isEmpty()) { a.why = QStringLiteral("The program this entry starts cannot be determined reliably."); return a; }
    const QString exe = normPath(e.exeHint);
    QStringList ids, names;
    for (const auto &c : cards) {
        bool hit = !c.exePath.isEmpty() && normPath(c.exePath) == exe;
        if (!hit && !c.installDir.isEmpty()) { // installDir is already empty for shared locations
            const QString dir = normPath(c.installDir) + QLatin1Char('\\');
            hit = exe.startsWith(dir);
        }
        if (hit) { ids << c.id; names << c.name; }
    }
    if (ids.isEmpty()) { a.why = QStringLiteral("Matches no Software card."); return a; }
    if (ids.size() > 1) {
        a.kind = Attribution::Ambiguous;
        a.why = QStringLiteral("Matches several cards (%1): left untouched.").arg(names.join(QStringLiteral(", ")));
        return a;
    }
    a.kind = Attribution::Attributed; a.cardId = ids[0]; a.cardName = names[0];
    a.why = QStringLiteral("Its executable belongs to this card.");
    return a;
}

class Manager
{
public:
    Manager(GuardStore *store, StartupBackend *backend) : m_store(store), m_be(backend) {}
    StartupResult disable(StartupSource s, const QString &name, const QVector<ProcInspect::CardRef> &cards, bool consent);
    StartupResult restore(qint64 id);
    QStringList recover();
private:
    GuardStore *m_store;
    StartupBackend *m_be;
};

inline StartupResult Manager::disable(StartupSource s, const QString &name,
                                      const QVector<ProcInspect::CardRef> &cards, bool consent)
{
    StartupResult r;
    if (!consent) { r.message = QStringLiteral("Startup management is not enabled."); return r; }
    if (s != StartupSource::RunKeyHkcu && s != StartupSource::StartupFolder) {
        r.message = Port11Reference::planStartup({s, {}, name, true, {}, {}, {}}).reason; return r;
    }
    StartupEntry cur;
    if (!m_be->read(s, name, &cur) || !cur.present) { r.message = QStringLiteral("The entry is not present."); return r; }
    const StartupAttr a = Port11Reference::attributeStartup(cur, cards);
    if (a.kind != Attribution::Attributed) { r.message = QStringLiteral("Not modified: ") + a.why; return r; }

    LedgerEntry e;
    e.cardId = a.cardId; e.source = s; e.location = cur.location; e.name = name;
    e.originalValue = cur.value; e.originalHash = hashOf(cur.value); e.appliedRemoved = true;
    const qint64 id = m_store->addPlanned(e, cur.meta);        // 1) record first (protected), state=planned
    if (!id) { r.message = QStringLiteral("Could not record the original safely, nothing was changed: ") + m_store->lastError(); return r; }
    QString err;
    if (!m_be->remove(s, name, &err)) {                          // 2) change
        m_store->setState(id, QStringLiteral("abandoned"), QStringLiteral("remove-failed"), err);
        r.message = QStringLiteral("Could not disable the entry (%1). Nothing was changed.").arg(err); return r;
    }
    StartupEntry after;
    m_be->read(s, name, &after);
    if (after.present) {                                          // 3) verify
        m_store->setState(id, QStringLiteral("abandoned"), QStringLiteral("verify-failed"));
        r.message = QStringLiteral("The entry is still present after removal; not recorded as disabled."); return r;
    }
    m_store->setState(id, QStringLiteral("applied"), QStringLiteral("applied"));
    r.ok = true; r.message = QStringLiteral("Startup entry disabled for \"%1\". You can restore it at any time.").arg(a.cardName);
    return r;
}

inline StartupResult Manager::restore(qint64 id)
{
    StartupResult r;
    LedgerEntry le;
    bool found = false;
    for (const auto &x : m_store->entries()) if (x.id == id) { le = x; found = true; }
    if (!found) { r.message = QStringLiteral("No such recovery entry."); return r; }
    StartupEntry cur;
    if (!m_be->read(le.source, le.name, &cur)) { r.message = QStringLiteral("The current state could not be read."); return r; }
    r.verdict = evaluateRestore(le, cur);
    switch (r.verdict) {
    case RestoreVerdict::AlreadyRestored:
        m_store->setState(id, QStringLiteral("restored"), QStringLiteral("already-restored"));
        r.ok = true; r.message = QStringLiteral("Already in its original state."); return r;
    case RestoreVerdict::SafeToRestore: {
        QString value, meta, err;
        if (!m_store->entryOriginal(id, &value, &meta)) {
            r.message = QStringLiteral("The protected original cannot be read (different Windows user or damaged). Nothing was changed."); return r;
        }
        if (!m_be->write(le.source, le.name, value, meta, &err)) { r.message = QStringLiteral("Restore failed: ") + err; return r; }
        StartupEntry after;
        m_be->read(le.source, le.name, &after);
        if (!after.present || hashOf(after.value) != le.originalHash) {
            m_store->event(id, QStringLiteral("restore-verify-failed"));
            r.message = QStringLiteral("Restore could not be verified."); return r;
        }
        m_store->setState(id, QStringLiteral("restored"), QStringLiteral("restored"));
        r.ok = true; r.message = QStringLiteral("Restored."); return r;
    }
    default:
        r.conflict = r.verdict == RestoreVerdict::ConflictRecreated || r.verdict == RestoreVerdict::ConflictModified
                  || r.verdict == RestoreVerdict::ConflictMissing;
        if (r.conflict) m_store->event(id, QStringLiteral("conflict"), verdictLabel(r.verdict));
        r.message = QStringLiteral("Not restored: %1. Your newer state was kept.").arg(verdictLabel(r.verdict));
        return r;
    }
}

inline QStringList Manager::recover()
{
    QStringList log;
    for (const auto &le : m_store->entries({}, QStringLiteral("planned"))) {
        StartupEntry cur;
        if (!m_be->read(le.source, le.name, &cur)) { log << QStringLiteral("%1: state unreadable, left planned").arg(le.name); continue; }
        if (!cur.present) { // we (probably) removed it before the interruption; the protected original is safe
            m_store->setState(le.id, QStringLiteral("applied"), QStringLiteral("recovered-applied"));
            log << QStringLiteral("%1: interrupted disable completed in the ledger").arg(le.name);
        } else {
            m_store->setState(le.id, QStringLiteral("abandoned"), QStringLiteral("recovered-abandoned"));
            log << QStringLiteral("%1: entry still present, interrupted disable abandoned").arg(le.name);
        }
    }
    return log;
}

} // namespace Port11Reference
