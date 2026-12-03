#pragma once

// Guard logic as it was before the decisions moved to Rust (native/src/guard_exec.rs), kept only as
// the reference for the differential tests in core_test.cpp.
#include "guardexec.h"
#include "guardledger.h"

namespace GuardReference {

using namespace Guard;

enum class IdState { Same, Exited, AccessDenied, Unavailable, Mismatch };

// Same pid, same creation time, same executable as at inspection. Distinct failures are never conflated.
IdState checkIdentity(ProcessOps *ops, const ProcInspect::ProcessRecord &p, QString *why)
{
    const LiveIdentity id = ops->identity(p.pid);
    if (id.accessDenied) { *why = QStringLiteral("Windows denied access to the process, so its identity could not be verified"); return IdState::AccessDenied; }
    if (id.unreadable) { *why = QStringLiteral("the process could not be queried, so its identity could not be verified"); return IdState::Unavailable; }
    if (!id.alive) { *why = QStringLiteral("process exited"); return IdState::Exited; }
    if (p.created == 0 || id.created == 0 || p.exePath.isEmpty() || id.exePath.isEmpty()) {
        *why = QStringLiteral("creation time or executable path is unreadable, so identity could not be verified");
        return IdState::Unavailable;
    }
    if (id.created != p.created) { *why = QStringLiteral("creation time differs (PID reused)"); return IdState::Mismatch; }
    if (normPath(id.exePath) != normPath(p.exePath)) { *why = QStringLiteral("executable differs"); return IdState::Mismatch; }
    return IdState::Same;
}

Outcome outcomeFor(IdState s)
{
    switch (s) {
    case IdState::Exited: return Outcome::AlreadyGone;
    case IdState::AccessDenied: return Outcome::AccessDenied;
    case IdState::Unavailable: return Outcome::IdentityUnavailable;
    default: return Outcome::IdentityChanged;
    }
}

QVector<OpenDecision> planOpen(const ProcInspect::Inspection &insp, const QHash<quint32, ProcessFacts> &facts,
                               const Policy &policy, const QHash<QString, OpenPolicy> &perCard, bool)
{
    using ProcInspect::Class;
    QVector<OpenDecision> out;
    for (const auto &v : insp.verdicts) {
        if (v.cardId.isEmpty() && v.ambiguousCards.isEmpty())
            continue; // unrelated processes are not part of any card's report
        OpenDecision d;
        d.verdict = v;
        auto prot = [&](const QString &w) { d.role = Role::Protected; d.why = w; out << d; };
        if (v.cls == Class::Main) { prot(QStringLiteral("Main program: always protected.")); continue; }
        if (v.cls == Class::Essential) { prot(QStringLiteral("Essential ancestor of the main program: protected.")); continue; }
        if (!v.ambiguousCards.isEmpty()) { prot(QStringLiteral("Shared by several programs: protected.")); continue; }
        if (v.cls != Class::CandidateBackground) { prot(QStringLiteral("Unknown role: left untouched.")); continue; }
        if (v.proc.hasWindow) { prot(QStringLiteral("Has a visible window: protected.")); continue; }
        const ProcessFacts f = facts.value(v.proc.pid);
        if (!facts.contains(v.proc.pid) || f.queryDenied || f.sessionId <= 0
            || (policy.currentSessionId >= 0 && f.sessionId != policy.currentSessionId) || v.proc.created == 0) {
            prot(QStringLiteral("Cannot be inspected or is outside your session: protected.")); continue;
        }
        const OpenPolicy op = perCard.value(v.cardId);
        d.role = Role::Observed;
        if (!policy.masterOn || !policy.cards.value(v.cardId).guardOn)
            d.why = QStringLiteral("Guard is off for this card: observation only.");
        else if (!op.enabled)
            d.why = QStringLiteral("Open-app management is off: observation only. Having no window does not make a helper unnecessary.");
        else if (!op.selected.contains(normPath(v.proc.exePath)))
            d.why = QStringLiteral("Not selected by you: observed only.");
        else {
            const Control c = op.selected.value(normPath(v.proc.exePath));
            if (c == Control::ForceStop && !op.forceAcknowledged)
                d.why = QStringLiteral("Force stop was chosen but its warning was not acknowledged: observed only.");
            else if (c == Control::ForceStop && f.terminateAccess != Tri::Yes)
                d.why = QStringLiteral("Windows does not allow terminating it: observed only.");
            else if (c == Control::None)
                d.why = QStringLiteral("No restriction chosen: observed only.");
            else {
                d.role = Role::Eligible; d.control = c;
                d.forceAcknowledged = op.forceAcknowledged;
                d.why = c == Control::LowerPriority
                    ? QStringLiteral("You selected it for a reversible priority reduction.")
                    : QStringLiteral("You selected it for forced stop (may break the program).");
            }
        }
        out << d;
    }
    return out;
}

RestoreVerdict evaluateRestore(const LedgerEntry &e, const StartupEntry &cur)
{
    if (e.source == StartupSource::PackagedStartupTask)
        return RestoreVerdict::RefusedManagedByWindows;
    if (e.source == StartupSource::RunKeyHklm || e.source == StartupSource::ScheduledTask)
        return RestoreVerdict::RefusedUnsupported;
    if (e.state != QLatin1String("applied"))
        return RestoreVerdict::RefusedNotApplied;
    if (cur.present && hashOf(cur.value) == e.originalHash)
        return RestoreVerdict::AlreadyRestored;
    if (e.appliedRemoved)
        return cur.present ? RestoreVerdict::ConflictRecreated : RestoreVerdict::SafeToRestore;
    if (!cur.present)
        return RestoreVerdict::ConflictMissing;
    return hashOf(cur.value) == e.appliedHash ? RestoreVerdict::SafeToRestore : RestoreVerdict::ConflictModified;
}

}
