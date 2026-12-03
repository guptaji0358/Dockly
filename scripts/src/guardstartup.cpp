#include "guardstartup.h"

#include "rustflow.h"

// Which card an entry belongs to, and the order of disable, restore and recovery, are decided in
// native/src/flow_startup.rs. This file matches paths, touches the store and the backend, and words
// the results. Startup values never cross into Rust.
namespace Guard {

namespace {
int32_t readState(StartupBackend *be, StartupSource s, const QString &name, StartupEntry *out)
{
    if (!be->read(s, name, out))
        return DN_READ_FAILED;
    return out->present ? DN_READ_PRESENT : DN_READ_ABSENT;
}
}

StartupAttr attributeStartup(const StartupEntry &e, const QVector<ProcInspect::CardRef> &cards)
{
    QByteArray signals_(cards.size(), '\0'); // bit 0: the card's executable, bit 1: its install folder
    const QString exe = e.exeHint.isEmpty() ? QString() : normPath(e.exeHint);
    if (!exe.isEmpty()) {
        for (qsizetype i = 0; i < cards.size(); ++i) {
            const ProcInspect::CardRef &c = cards[i];
            if (!c.exePath.isEmpty() && normPath(c.exePath) == exe)
                signals_[i] = char(signals_[i] | 1);
            // installDir is already empty for shared locations
            if (!c.installDir.isEmpty() && exe.startsWith(normPath(c.installDir) + QLatin1Char('\\')))
                signals_[i] = char(signals_[i] | 2);
        }
    }

    StartupAttr a;
    a.kind = Attribution::Unattributed;
    uint32_t first = 0;
    switch (dn_startup_attribute(uint32_t(e.source), !e.exeHint.isEmpty(),
                                 reinterpret_cast<const uint8_t *>(signals_.constData()), uint32_t(signals_.size()),
                                 &first)) {
    case DN_ATTR_UNSUPPORTED_SOURCE: a.why = QStringLiteral("Unsupported source."); break;
    case DN_ATTR_NO_PROGRAM:
        a.why = QStringLiteral("The program this entry starts cannot be determined reliably.");
        break;
    case DN_ATTR_NO_CARD: a.why = QStringLiteral("Matches no Software card."); break;
    case DN_ATTR_SEVERAL_CARDS: {
        QStringList names;
        for (qsizetype i = 0; i < cards.size(); ++i)
            if (signals_[i])
                names << cards[i].name;
        a.kind = Attribution::Ambiguous;
        a.why = QStringLiteral("Matches several cards (%1): left untouched.").arg(names.join(QStringLiteral(", ")));
        break;
    }
    case DN_ATTR_ONE_CARD:
        a.kind = Attribution::Attributed;
        a.cardId = cards[first].id;
        a.cardName = cards[first].name;
        a.why = QStringLiteral("Its executable belongs to this card.");
        break;
    default: a.why = QStringLiteral("Native guard engine unavailable."); break;
    }
    return a;
}

QVector<StartupRow> StartupManager::rows(const QVector<ProcInspect::CardRef> &cards)
{
    QSet<QString> managed;
    for (const auto &le : m_store->entries({}, QStringLiteral("applied")))
        managed.insert(sourceKey(le.source) + QLatin1Char('|') + le.name);
    QVector<StartupRow> out;
    for (const StartupEntry &e : m_be->list()) {
        StartupRow r;
        r.source = e.source; r.name = e.name; r.location = e.location;
        const StartupAttr a = attributeStartup(e, cards);
        r.cardId = a.cardId; r.cardName = a.cardName; r.why = a.why;
        r.status = a.kind == Attribution::Attributed ? QStringLiteral("available")
                 : a.kind == Attribution::Ambiguous ? QStringLiteral("ambiguous") : QStringLiteral("unattributed");
        out << r; // note: the value is intentionally not copied
    }
    // applied (removed) entries are no longer live; the caller lists them via the ledger
    return out;
}

StartupResult StartupManager::disable(StartupSource s, const QString &name,
                                      const QVector<ProcInspect::CardRef> &cards, bool consent)
{
    uint32_t flags = uint32_t(s) << DN_STARTUP_SOURCE_SHIFT;
    if (consent)
        flags |= DN_STARTUP_CONSENT;

    StartupEntry cur;
    StartupAttr a;
    qint64 id = 0;
    QString err;
    const dn_flow_step end = Rust::runFlow(DN_FLOW_DISABLE, flags, 0, [&](const dn_flow_step &step) -> int32_t {
        switch (step.command) {
        case DN_CMD_READ: return readState(m_be, s, name, &cur);
        case DN_CMD_ATTRIBUTE:
            a = attributeStartup(cur, cards);
            return a.kind == Attribution::Attributed ? DN_ATTR_ONE_CARD : DN_ATTR_NO_CARD;
        case DN_CMD_RECORD: { // record first (protected), state=planned
            LedgerEntry e;
            e.cardId = a.cardId; e.source = s; e.location = cur.location; e.name = name;
            e.originalValue = cur.value; e.originalHash = hashOf(cur.value); e.appliedRemoved = true;
            id = m_store->addPlanned(e, cur.meta);
            return id != 0;
        }
        case DN_CMD_REMOVE: return m_be->remove(s, name, &err);
        case DN_CMD_READ_AFTER: {
            StartupEntry after;
            m_be->read(s, name, &after);
            return after.present;
        }
        case DN_CMD_MARK_REMOVE_FAILED:
            m_store->setState(id, QStringLiteral("abandoned"), QStringLiteral("remove-failed"), err);
            return 0;
        case DN_CMD_MARK_VERIFY_FAILED:
            m_store->setState(id, QStringLiteral("abandoned"), QStringLiteral("verify-failed"));
            return 0;
        case DN_CMD_MARK_APPLIED:
            m_store->setState(id, QStringLiteral("applied"), QStringLiteral("applied"));
            return 0;
        }
        return -1;
    });

    StartupResult r;
    r.ok = end.outcome == DN_STARTUP_OK;
    switch (end.reason) {
    case DN_WHY_NO_CONSENT: r.message = QStringLiteral("Startup management is not enabled."); break;
    case DN_WHY_SOURCE: r.message = planStartup({s, {}, name, true, {}, {}, {}}).reason; break;
    case DN_WHY_ABSENT: r.message = QStringLiteral("The entry is not present."); break;
    case DN_WHY_NOT_ATTRIBUTED: r.message = QStringLiteral("Not modified: ") + a.why; break;
    case DN_WHY_NOT_RECORDED:
        r.message = QStringLiteral("Could not record the original safely, nothing was changed: ") + m_store->lastError();
        break;
    case DN_WHY_REMOVE_FAILED:
        r.message = QStringLiteral("Could not disable the entry (%1). Nothing was changed.").arg(err);
        break;
    case DN_WHY_STILL_PRESENT:
        r.message = QStringLiteral("The entry is still present after removal; not recorded as disabled.");
        break;
    case DN_WHY_DISABLED:
        r.message = QStringLiteral("Startup entry disabled for \"%1\". You can restore it at any time.").arg(a.cardName);
        break;
    default: r.message = QStringLiteral("Native guard engine unavailable: nothing further was done."); break;
    }
    return r;
}

StartupResult StartupManager::restore(qint64 id)
{
    StartupResult r;
    LedgerEntry le;
    StartupEntry cur;
    QString value, meta, err;
    const dn_flow_step end = Rust::runFlow(DN_FLOW_RESTORE, 0, 0, [&](const dn_flow_step &step) -> int32_t {
        switch (step.command) {
        case DN_CMD_FIND: {
            bool found = false;
            for (const auto &x : m_store->entries()) if (x.id == id) { le = x; found = true; }
            return found;
        }
        case DN_CMD_READ: return readState(m_be, le.source, le.name, &cur);
        case DN_CMD_VERDICT:
            r.verdict = evaluateRestore(le, cur);
            return int32_t(r.verdict);
        case DN_CMD_LOAD: return m_store->entryOriginal(id, &value, &meta);
        case DN_CMD_WRITE: return m_be->write(le.source, le.name, value, meta, &err);
        case DN_CMD_VERIFY: {
            StartupEntry after;
            m_be->read(le.source, le.name, &after);
            return after.present && hashOf(after.value) == le.originalHash;
        }
        case DN_CMD_MARK_ALREADY_RESTORED:
            m_store->setState(id, QStringLiteral("restored"), QStringLiteral("already-restored"));
            return 0;
        case DN_CMD_MARK_RESTORED:
            m_store->setState(id, QStringLiteral("restored"), QStringLiteral("restored"));
            return 0;
        case DN_CMD_EVENT_RESTORE_UNVERIFIED:
            m_store->event(id, QStringLiteral("restore-verify-failed"));
            return 0;
        case DN_CMD_EVENT_CONFLICT:
            m_store->event(id, QStringLiteral("conflict"), verdictLabel(r.verdict));
            return 0;
        }
        return -1;
    });

    r.ok = end.outcome == DN_STARTUP_OK;
    r.conflict = end.outcome == DN_STARTUP_CONFLICT;
    switch (end.reason) {
    case DN_WHY_NO_ENTRY: r.message = QStringLiteral("No such recovery entry."); break;
    case DN_WHY_UNREADABLE: r.message = QStringLiteral("The current state could not be read."); break;
    case DN_WHY_ALREADY_RESTORED: r.message = QStringLiteral("Already in its original state."); break;
    case DN_WHY_ORIGINAL_UNREADABLE:
        r.message = QStringLiteral("The protected original cannot be read (different Windows user or damaged). Nothing was changed.");
        break;
    case DN_WHY_WRITE_FAILED: r.message = QStringLiteral("Restore failed: ") + err; break;
    case DN_WHY_UNVERIFIED: r.message = QStringLiteral("Restore could not be verified."); break;
    case DN_WHY_RESTORED: r.message = QStringLiteral("Restored."); break;
    case DN_WHY_KEPT_NEWER:
        r.message = QStringLiteral("Not restored: %1. Your newer state was kept.").arg(verdictLabel(r.verdict));
        break;
    default: r.message = QStringLiteral("Native guard engine unavailable: nothing further was done."); break;
    }
    return r;
}

QVector<StartupResult> StartupManager::restoreAll()
{
    QVector<StartupResult> out;
    for (const auto &e : m_store->entries({}, QStringLiteral("applied")))
        out << restore(e.id);
    return out;
}

QStringList StartupManager::recover()
{
    QStringList log;
    for (const auto &le : m_store->entries({}, QStringLiteral("planned"))) {
        const dn_flow_step end = Rust::runFlow(DN_FLOW_RECOVER, 0, 0, [&](const dn_flow_step &step) -> int32_t {
            switch (step.command) {
            case DN_CMD_READ: {
                StartupEntry cur;
                return readState(m_be, le.source, le.name, &cur);
            }
            case DN_CMD_MARK_RECOVERED_APPLIED:
                m_store->setState(le.id, QStringLiteral("applied"), QStringLiteral("recovered-applied"));
                return 0;
            case DN_CMD_MARK_RECOVERED_ABANDONED:
                m_store->setState(le.id, QStringLiteral("abandoned"), QStringLiteral("recovered-abandoned"));
                return 0;
            }
            return -1;
        });
        switch (end.reason) {
        case DN_WHY_RECOVERED_APPLIED:
            log << QStringLiteral("%1: interrupted disable completed in the ledger").arg(le.name);
            break;
        case DN_WHY_RECOVERED_ABANDONED:
            log << QStringLiteral("%1: entry still present, interrupted disable abandoned").arg(le.name);
            break;
        default: log << QStringLiteral("%1: state unreadable, left planned").arg(le.name); break;
        }
    }
    return log;
}

QStringList StartupManager::checkConsistency()
{
    QStringList problems;
    for (const auto &e : m_store->entries({}, QStringLiteral("applied"))) {
        if (!m_store->entryOriginal(e.id, nullptr, nullptr))
            problems << QStringLiteral("Entry \"%1\": protected original unreadable or does not match its hash").arg(e.name);
        StartupEntry cur;
        if (m_be->read(e.source, e.name, &cur) && cur.present && hashOf(cur.value) != e.originalHash)
            problems << QStringLiteral("Entry \"%1\": changed since Dockly disabled it (restore would be a conflict)").arg(e.name);
    }
    return problems;
}

}
