#include "guardexec.h"

#include "dockly_native.h"

namespace Guard {

QString outcomeLabel(Outcome o)
{
    switch (o) {
    case Outcome::Skipped: return QStringLiteral("Skipped (nothing done)");
    case Outcome::IdentityChanged: return QStringLiteral("Identity changed (nothing done)");
    case Outcome::AlreadyGone: return QStringLiteral("Already exited");
    case Outcome::AccessDenied: return QStringLiteral("NOT DONE: access denied (process left untouched)");
    case Outcome::IdentityUnavailable: return QStringLiteral("NOT DONE: identity unavailable (process left untouched)");
    case Outcome::ClosedGracefully: return QStringLiteral("Closed gracefully");
    case Outcome::NoGracefulPath: return QStringLiteral("No graceful path (left running)");
    case Outcome::StillRunning: return QStringLiteral("Still running after grace period (left running)");
    case Outcome::ForceTerminated: return QStringLiteral("Force-terminated (explicit policy)");
    case Outcome::Failed: return QStringLiteral("Failed");
    case Outcome::SoftApplied: return QStringLiteral("Priority lowered (reversible)");
    case Outcome::SoftReverted: return QStringLiteral("Priority restored");
    }
    return {};
}

bool outcomeActed(Outcome o)
{
    return o == Outcome::ClosedGracefully || o == Outcome::ForceTerminated || o == Outcome::SoftApplied
        || o == Outcome::SoftReverted;
}

QString roleLabel(Role r)
{
    switch (r) {
    case Role::Protected: return QStringLiteral("Protected");
    case Role::Observed: return QStringLiteral("Observed");
    case Role::Eligible: return QStringLiteral("Eligible (user-selected)");
    }
    return {};
}

QSet<QString> closedCardsOf(const ProcInspect::Inspection &insp, const QSet<QString> &cardIds)
{
    QSet<QString> open;
    // A visible window counts as open too: behind a launcher stub (Update.exe style) the real program
    // is not the card's Main process.
    for (const auto &v : insp.verdicts)
        if ((v.cls == ProcInspect::Class::Main || v.proc.hasWindow) && !v.cardId.isEmpty())
            open.insert(v.cardId);
    QSet<QString> closed = cardIds;
    closed.subtract(open);
    return closed;
}

namespace {
enum class IdState { Same, Exited, AccessDenied, Unavailable, Mismatch };

// Same pid, same creation time, same executable as at inspection. Distinct failures are never conflated.
// Rust decides which of these it is; anything it cannot answer counts as "unavailable", so nothing is done.
IdState checkIdentity(ProcessOps *ops, const ProcInspect::ProcessRecord &p, QString *why)
{
    const LiveIdentity id = ops->identity(p.pid);
    uint32_t facts = 0;
    if (id.accessDenied) facts |= DN_ID_FACT_ACCESS_DENIED;
    if (id.unreadable) facts |= DN_ID_FACT_UNREADABLE;
    if (id.alive) facts |= DN_ID_FACT_ALIVE;
    if (!p.exePath.isEmpty() && !id.exePath.isEmpty()) {
        facts |= DN_ID_FACT_BOTH_PATHS;
        if (normPath(id.exePath) == normPath(p.exePath)) facts |= DN_ID_FACT_SAME_PATH;
    }
    switch (dn_guard_identity(facts, p.created, id.created)) {
    case DN_ID_IS_SAME: return IdState::Same;
    case DN_ID_IS_EXITED: *why = QStringLiteral("process exited"); return IdState::Exited;
    case DN_ID_IS_DENIED:
        *why = QStringLiteral("Windows denied access to the process, so its identity could not be verified");
        return IdState::AccessDenied;
    case DN_ID_IS_NOT_QUERYABLE:
        *why = QStringLiteral("the process could not be queried, so its identity could not be verified");
        return IdState::Unavailable;
    case DN_ID_IS_PID_REUSED: *why = QStringLiteral("creation time differs (PID reused)"); return IdState::Mismatch;
    case DN_ID_IS_OTHER_EXE: *why = QStringLiteral("executable differs"); return IdState::Mismatch;
    default:
        *why = QStringLiteral("creation time or executable path is unreadable, so identity could not be verified");
        return IdState::Unavailable;
    }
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

ActionRecord baseRecord(const ProcInspect::Verdict &v)
{
    ActionRecord r;
    r.cardId = v.cardId; r.processName = v.proc.name; r.pid = v.proc.pid; r.created = v.proc.created;
    r.exePath = v.proc.exePath;
    return r;
}
}

QVector<ActionRecord> enforceClosed(const DryRunReport &rep, const QSet<QString> &closedCards,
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

namespace {
QString openReason(uint32_t answer)
{
    switch (answer) {
    case DN_ANSWER_PROTECT_MAIN: return QStringLiteral("Main program: always protected.");
    case DN_ANSWER_PROTECT_ESSENTIAL: return QStringLiteral("Essential ancestor of the main program: protected.");
    case DN_ANSWER_PROTECT_SHARED: return QStringLiteral("Shared by several programs: protected.");
    case DN_ANSWER_PROTECT_UNKNOWN: return QStringLiteral("Unknown role: left untouched.");
    case DN_ANSWER_PROTECT_WINDOW: return QStringLiteral("Has a visible window: protected.");
    case DN_ANSWER_PROTECT_UNINSPECTABLE: return QStringLiteral("Cannot be inspected or is outside your session: protected.");
    case DN_ANSWER_OBSERVE_GUARD_OFF: return QStringLiteral("Guard is off for this card: observation only.");
    case DN_ANSWER_OBSERVE_DISABLED:
        return QStringLiteral("Open-app management is off: observation only. Having no window does not make a helper unnecessary.");
    case DN_ANSWER_OBSERVE_NOT_SELECTED: return QStringLiteral("Not selected by you: observed only.");
    case DN_ANSWER_OBSERVE_NOT_ACKNOWLEDGED:
        return QStringLiteral("Force stop was chosen but its warning was not acknowledged: observed only.");
    case DN_ANSWER_OBSERVE_NO_TERMINATE: return QStringLiteral("Windows does not allow terminating it: observed only.");
    case DN_ANSWER_OBSERVE_NO_CONTROL: return QStringLiteral("No restriction chosen: observed only.");
    case DN_ANSWER_ELIGIBLE_LOWER: return QStringLiteral("You selected it for a reversible priority reduction.");
    case DN_ANSWER_ELIGIBLE_FORCE: return QStringLiteral("You selected it for forced stop (may break the program).");
    default: return QStringLiteral("Native guard engine unavailable: untouched.");
    }
}
}

QVector<OpenDecision> planOpen(const ProcInspect::Inspection &insp, const QHash<quint32, ProcessFacts> &facts,
                               const Policy &policy, const QHash<QString, OpenPolicy> &perCard, bool)
{
    QVector<OpenDecision> out;
    QVector<dn_open_proc> inputs;
    for (const auto &v : insp.verdicts) {
        if (v.cardId.isEmpty() && v.ambiguousCards.isEmpty())
            continue; // unrelated processes are not part of any card's report
        OpenDecision d;
        d.verdict = v;
        const ProcessFacts f = facts.value(v.proc.pid);
        const OpenPolicy op = perCard.value(v.cardId);
        const QString exe = normPath(v.proc.exePath);
        const bool selected = op.selected.contains(exe);
        const Control control = op.selected.value(exe, Control::None);

        uint32_t flags = 0;
        auto set = [&flags](bool on, uint32_t bit) { if (on) flags |= bit; };
        set(!v.ambiguousCards.isEmpty(), DN_OPEN_AMBIGUOUS);
        set(v.proc.hasWindow, DN_OPEN_HAS_WINDOW);
        set(facts.contains(v.proc.pid), DN_OPEN_HAS_FACTS);
        set(f.queryDenied, DN_OPEN_QUERY_DENIED);
        set(v.proc.created != 0, DN_OPEN_HAS_CREATED);
        set(policy.masterOn, DN_OPEN_MASTER_ON);
        set(policy.cards.value(v.cardId).guardOn, DN_OPEN_CARD_GUARD_ON);
        set(op.enabled, DN_OPEN_ENABLED);
        set(selected, DN_OPEN_SELECTED);
        set(op.forceAcknowledged, DN_OPEN_FORCE_ACK);
        set(f.terminateAccess == Tri::Yes, DN_OPEN_CAN_TERMINATE);
        const uint32_t picked = control == Control::LowerPriority ? 1u : control == Control::ForceStop ? 2u : 0u;
        inputs << dn_open_proc{uint32_t(v.cls), flags, f.sessionId, policy.currentSessionId, picked};
        d.forceAcknowledged = op.forceAcknowledged;
        out << d;
    }

    QVector<uint32_t> answers(inputs.size(), 0u);
    const bool engineOk = dn_guard_open(inputs.constData(), uint32_t(inputs.size()), answers.data()) == DN_OK;
    for (qsizetype i = 0; i < out.size(); ++i) {
        OpenDecision &d = out[i];
        const uint32_t answer = engineOk ? answers[i] : 0u;
        d.why = openReason(answer);
        if (answer == DN_ANSWER_ELIGIBLE_LOWER || answer == DN_ANSWER_ELIGIBLE_FORCE) {
            d.role = Role::Eligible;
            d.control = answer == DN_ANSWER_ELIGIBLE_LOWER ? Control::LowerPriority : Control::ForceStop;
        } else {
            // fail closed: no answer means protected
            d.role = answer >= DN_ANSWER_OBSERVE_GUARD_OFF ? Role::Observed : Role::Protected;
            d.forceAcknowledged = false;
        }
    }
    return out;
}

QVector<ActionRecord> applyOpen(const QVector<OpenDecision> &plan, ProcessOps *ops, const StoreRestore &store)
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

}
