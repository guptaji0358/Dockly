#include "guardengine.h"

#include "dockly_native.h"

#include <QDir>

namespace Guard {

QString actionLabel(Action a)
{
    switch (a) {
    case Action::Keep: return QStringLiteral("Keep");
    case Action::Observe: return QStringLiteral("Observe");
    case Action::WouldStop: return QStringLiteral("Would stop (dry-run)");
    }
    return {};
}

QString normPath(const QString &p)
{
    return QDir::toNativeSeparators(QDir::cleanPath(p)).toLower();
}

namespace {

// Blocker bit -> sentence. The order is the order the gates run in (dn_block_* in dockly_native.h).
QStringList blockerTexts(quint32 bits, int minAgeSeconds)
{
    const struct { quint32 bit; QString text; } rows[] = {
        {DN_BLOCK_MASTER_OFF, QStringLiteral("Master switch is off")},
        {DN_BLOCK_NO_POLICY, QStringLiteral("No explicit policy for this card")},
        {DN_BLOCK_CARD_GUARD_OFF, QStringLiteral("Card guard switch is off")},
        {DN_BLOCK_EXE_NOT_ALLOWED, QStringLiteral("Executable is not on the card's explicit allow-list (Candidate is not authorisation)")},
        {DN_BLOCK_NO_IDENTITY, QStringLiteral("Process identity unverifiable (no creation time)")},
        {DN_BLOCK_NO_FACTS, QStringLiteral("No access facts collected")},
        {DN_BLOCK_QUERY_DENIED, QStringLiteral("Process cannot be queried")},
        {DN_BLOCK_SESSION_UNKNOWN, QStringLiteral("Session unknown")},
        {DN_BLOCK_SESSION_ZERO, QStringLiteral("Session 0 (services): never eligible")},
        {DN_BLOCK_OTHER_SESSION, QStringLiteral("Belongs to another session")},
        {DN_BLOCK_TERMINATE_DENIED, QStringLiteral("Windows denies PROCESS_TERMINATE to this user")},
        {DN_BLOCK_TERMINATE_UNVERIFIED, QStringLiteral("Terminate access not verified")},
        {DN_BLOCK_TOO_YOUNG, QStringLiteral("Younger than the %1 s grace period").arg(minAgeSeconds)},
    };
    QStringList out;
    for (const auto &row : rows)
        if (bits & row.bit)
            out << row.text;
    return out;
}

Action toAction(quint32 action)
{
    switch (action) {
    case DN_GUARD_OBSERVE: return Action::Observe;
    case DN_GUARD_WOULD_STOP: return Action::WouldStop;
    default: return Action::Keep;
    }
}

}

DryRunReport dryRun(const ProcInspect::Inspection &insp, const QHash<quint32, ProcessFacts> &facts,
                    const Policy &policy, quint64 now)
{
    using ProcInspect::Class;
    const auto &verdicts = insp.verdicts;

    // Reduce each verdict to the facts the Rust gate engine decides on. Attribution and text stay here.
    QVector<dn_guard_proc> inputs;
    QVector<int> minAge;
    inputs.reserve(verdicts.size());
    for (const auto &v : verdicts) {
        const auto cp = policy.cards.constFind(v.cardId);
        const bool hasCard = cp != policy.cards.constEnd();
        const bool haveFacts = facts.contains(v.proc.pid);
        const ProcessFacts f = facts.value(v.proc.pid);

        dn_guard_proc p{};
        p.pid = v.proc.pid;
        p.cls = v.cls == Class::CandidateBackground ? 2u : 3u;
        p.created = v.proc.created;
        p.has_card = hasCard ? 1u : 0u;
        p.card_guard_on = hasCard && cp->guardOn ? 1u : 0u;
        p.exe_allowed = hasCard && !v.proc.exePath.isEmpty()
                            && cp->allowedExePaths.contains(normPath(v.proc.exePath)) ? 1u : 0u;
        p.min_age_seconds = hasCard ? cp->minAgeSeconds : 0;
        p.has_facts = haveFacts ? 1u : 0u;
        p.session_id = f.sessionId;
        p.query_denied = f.queryDenied ? 1u : 0u;
        switch (f.terminateAccess) {
        case Tri::Yes: p.terminate_access = DN_TRI_YES; break;
        case Tri::No: p.terminate_access = DN_TRI_NO; break;
        case Tri::Unknown: p.terminate_access = DN_TRI_UNKNOWN; break;
        }
        inputs << p;
        minAge << (hasCard ? cp->minAgeSeconds : 0);
    }

    const dn_guard_policy gp{now, policy.masterOn ? 1u : 0u, policy.currentSessionId};
    QVector<dn_guard_decision> results(inputs.size());
    const bool engineOk = dn_guard_decide(&gp, inputs.constData(), uint32_t(inputs.size()), results.data()) == DN_OK;

    DryRunReport rep;
    for (qsizetype i = 0; i < verdicts.size(); ++i) {
        const auto &v = verdicts.at(i);
        Decision d;
        d.verdict = v;
        d.facts = facts.value(v.proc.pid);
        const bool haveFacts = facts.contains(v.proc.pid);

        if (!engineOk) {
            // fail closed: nothing is ever proposed without the engine's decision
            d.action = Action::Keep;
            d.explanation = QStringLiteral("Native guard engine unavailable: untouched.");
            ++rep.keep;
            rep.decisions << d;
            continue;
        }

        d.action = toAction(results[i].action);
        if (d.action == Action::Keep) {
            switch (v.cls) {
            case Class::Main: d.explanation = QStringLiteral("Main program of its card: protected."); break;
            case Class::Essential: d.explanation = QStringLiteral("Essential ancestor of the card's Main: protected."); break;
            default:
                d.explanation = !v.ambiguousCards.isEmpty()
                    ? QStringLiteral("Ambiguous/shared ownership: protected.")
                    : QStringLiteral("Unknown or unattributed: untouched. %1").arg(v.reason);
            }
            if (!haveFacts || d.facts.queryDenied)
                d.explanation += QStringLiteral(" (not inspectable)");
            ++rep.keep;
            rep.decisions << d;
            continue;
        }

        d.blockers = blockerTexts(results[i].blockers, minAge[i]);
        if (d.action == Action::WouldStop) {
            d.explanation = QStringLiteral("DRY-RUN: all gates pass; would propose stopping it. Nothing is executed.");
            ++rep.wouldStop;
        } else {
            d.explanation = QStringLiteral("Candidate-background but not actionable: %1").arg(d.blockers.join(QStringLiteral("; ")));
            ++rep.observe;
        }
        rep.decisions << d;
    }
    return rep;
}

PollDiff diffSnapshots(const QVector<ProcInspect::ProcessRecord> &before,
                       const QVector<ProcInspect::ProcessRecord> &after)
{
    // identity comparison (pid + creation time) runs in Rust; this only sorts the records by flag
    auto toPoll = [](const QVector<ProcInspect::ProcessRecord> &records) {
        QVector<dn_poll_record> out;
        out.reserve(records.size());
        for (const auto &r : records) out << dn_poll_record{r.pid, 0u, r.created};
        return out;
    };
    const QVector<dn_poll_record> b = toPoll(before), a = toPoll(after);
    QVector<uint8_t> bf(b.size()), af(a.size());
    uint32_t uncertain = 0;
    const int32_t status = dn_guard_diff(b.constData(), uint32_t(b.size()), a.constData(), uint32_t(a.size()),
                                         bf.data(), af.data(), &uncertain);
    if (status != DN_OK)
        qFatal("dn_guard_diff failed with status %d", int(status));

    PollDiff out;
    out.uncertain = int(uncertain);
    for (qsizetype i = 0; i < after.size(); ++i)
        if (af[i] == DN_POLL_STARTED) out.started << after.at(i);
    for (qsizetype i = 0; i < before.size(); ++i)
        if (bf[i] == DN_POLL_EXITED) out.exited << before.at(i); // PID reuse shows as exit + start
    return out;
}

}
