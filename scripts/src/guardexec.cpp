#include "guardexec.h"

#include "rustflow.h"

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
// Same pid, same creation time, same executable as at inspection. Distinct failures are never conflated.
// Rust decides which of these it is (DN_ID_IS_*); anything it cannot answer counts as unreadable, so
// nothing is done.
int32_t checkIdentity(ProcessOps *ops, const ProcInspect::ProcessRecord &p, QString *why)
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
    const int32_t state = dn_guard_identity(facts, p.created, id.created);
    switch (state) {
    case DN_ID_IS_SAME: break;
    case DN_ID_IS_EXITED: *why = QStringLiteral("process exited"); break;
    case DN_ID_IS_DENIED:
        *why = QStringLiteral("Windows denied access to the process, so its identity could not be verified");
        break;
    case DN_ID_IS_NOT_QUERYABLE:
        *why = QStringLiteral("the process could not be queried, so its identity could not be verified");
        break;
    case DN_ID_IS_PID_REUSED: *why = QStringLiteral("creation time differs (PID reused)"); break;
    case DN_ID_IS_OTHER_EXE: *why = QStringLiteral("executable differs"); break;
    default:
        *why = QStringLiteral("creation time or executable path is unreadable, so identity could not be verified");
        break;
    }
    return state;
}

ActionRecord baseRecord(const ProcInspect::Verdict &v)
{
    ActionRecord r;
    r.cardId = v.cardId; r.processName = v.proc.name; r.pid = v.proc.pid; r.created = v.proc.created;
    r.exePath = v.proc.exePath;
    return r;
}
}

// The order of the checks and actions is in native/src/flow_exec.rs; this performs them and words the result.
QVector<ActionRecord> enforceClosed(const DryRunReport &rep, const QSet<QString> &closedCards,
                                    const QHash<QString, ClosedPolicy> &perCard, ProcessOps *ops,
                                    const StillClosed &stillClosed, const std::atomic_bool *cancel)
{
    QVector<ActionRecord> out;
    for (const Decision &d : rep.decisions) {
        if (d.action != Action::WouldStop)
            continue;
        const quint32 pid = d.verdict.proc.pid;
        const quint64 created = d.verdict.proc.created;
        const ClosedPolicy cp = perCard.value(d.verdict.cardId);
        uint32_t flags = 0;
        if (closedCards.contains(d.verdict.cardId)) flags |= DN_EXEC_IN_CLOSED_CARD;
        if (cp.allowForce) flags |= DN_EXEC_ALLOW_FORCE;

        QString why, err;
        int asked = 0;
        const dn_flow_step end = Rust::runFlow(DN_FLOW_CLOSED, flags, cp.graceMs, [&](const dn_flow_step &step) -> int32_t {
            switch (step.command) {
            case DN_CMD_CANCELLED: return cancel && cancel->load();
            case DN_CMD_REOPENED: return stillClosed && !stillClosed(d.verdict.cardId);
            case DN_CMD_IDENTITY: return checkIdentity(ops, d.verdict.proc, &why);
            case DN_CMD_REQUEST_CLOSE: return asked = ops->requestClose(pid, created);
            case DN_CMD_SLEEP: ops->sleepMs(step.value); return 0;
            case DN_CMD_PEEK: {
                const LiveIdentity id = ops->identity(pid);
                if (id.accessDenied || id.unreadable) return DN_PEEK_LOST;
                return !id.alive || id.created != created ? DN_PEEK_GONE : DN_PEEK_THERE;
            }
            case DN_CMD_FORCE: return ops->forceTerminate(pid, created, &err);
            }
            return -1;
        });

        ActionRecord r = baseRecord(d.verdict);
        r.outcome = Outcome(end.outcome);
        r.acted = outcomeActed(r.outcome);
        switch (end.reason) {
        case DN_WHY_CARD_OPEN: r.explanation = QStringLiteral("The program is open: closed-app policy does not apply."); break;
        case DN_WHY_QUITTING: r.explanation = QStringLiteral("Dockly is quitting: nothing was done."); break;
        case DN_WHY_REOPENED:
            r.explanation = QStringLiteral("The program has been opened since the inspection: nothing was done.");
            break;
        case DN_WHY_NOT_ACTED: r.explanation = QStringLiteral("Not acted on: %1.").arg(why); break;
        case DN_WHY_LOST:
            r.explanation = QStringLiteral("NOT DONE: asked to close, but the process can no longer be inspected; its state is unknown.");
            break;
        case DN_WHY_EXITED_AFTER_ASK:
            r.explanation = QStringLiteral("Asked %1 window(s) to close; it exited.").arg(asked);
            break;
        case DN_WHY_STILL_RUNNING:
            r.explanation = QStringLiteral("Asked to close; still running after %1 ms. Forced termination is not enabled for this card.").arg(cp.graceMs);
            break;
        case DN_WHY_NO_WINDOW:
            r.explanation = QStringLiteral("It has no window to ask. Forced termination is not enabled for this card, so it was left running.");
            break;
        case DN_WHY_NOT_FORCED_REOPENED:
            r.explanation = QStringLiteral("Not force-terminated: the program was opened again or Dockly is quitting.");
            break;
        case DN_WHY_NOT_FORCED_IDENTITY: r.explanation = QStringLiteral("Not force-terminated: %1.").arg(why); break;
        case DN_WHY_FORCED_CLOSED:
            r.explanation = QStringLiteral("Graceful close did not work; terminated under this card's explicit force policy.");
            break;
        case DN_WHY_FORCE_FAILED: r.explanation = QStringLiteral("Force termination failed: %1").arg(err); break;
        default: r.explanation = QStringLiteral("Native guard engine unavailable: nothing further was done."); break;
        }
        out << r;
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
        const quint32 pid = d.verdict.proc.pid;
        const quint64 created = d.verdict.proc.created;
        // The executor validates the acknowledgement itself; a hand-built or stale plan cannot skip it.
        uint32_t flags = 0;
        if (d.control == Control::LowerPriority) flags |= DN_EXEC_CONTROL_LOWER;
        if (d.control == Control::ForceStop) flags |= DN_EXEC_CONTROL_FORCE;
        if (d.forceAcknowledged) flags |= DN_EXEC_FORCE_ACK;
        if (store) flags |= DN_EXEC_HAS_STORE;

        ActionRecord r = baseRecord(d.verdict);
        QString why, err;
        const dn_flow_step end = Rust::runFlow(DN_FLOW_OPEN, flags, 0, [&](const dn_flow_step &step) -> int32_t {
            switch (step.command) {
            case DN_CMD_IDENTITY: return checkIdentity(ops, d.verdict.proc, &why);
            case DN_CMD_PRIORITY: return ops->priorityOf(pid, created);
            case DN_CMD_STORE: {
                ActionRecord before = r;
                before.priorClass = step.value;
                if (!store || !store(before)) return 0;
                r.stored = true;
                return 1;
            }
            case DN_CMD_SET_LOWER: {
                int prior = 0;
                return ops->setPriority(pid, created, 0x4000 /*BELOW_NORMAL*/, &prior, &err) ? prior : -1;
            }
            case DN_CMD_RESTORE_IDLE: {
                int unused = 0;
                return ops->setPriority(pid, created, step.value, &unused, &err);
            }
            case DN_CMD_FORCE: return ops->forceTerminate(pid, created, &err);
            }
            return -1;
        });

        r.outcome = Outcome(end.outcome);
        r.acted = outcomeActed(r.outcome);
        switch (end.reason) {
        case 0: continue; // no control was chosen: nothing to record
        case DN_WHY_NOT_ACKNOWLEDGED:
            r.explanation = QStringLiteral("Force stop requires the user's acknowledgement; process left untouched.");
            break;
        case DN_WHY_NOT_ACTED: r.explanation = QStringLiteral("Not acted on: %1.").arg(why); break;
        case DN_WHY_NOT_SAVED:
            r.explanation = QStringLiteral("Its current priority could not be saved first: left as it was.");
            break;
        case DN_WHY_ALREADY_LOW: r.explanation = QStringLiteral("Its priority is already this low: left as it was."); break;
        case DN_WHY_LOWERED:
            r.priorClass = end.value;
            r.explanation = QStringLiteral("Priority lowered; restorable.");
            break;
        case DN_WHY_LOWER_FAILED: r.explanation = QStringLiteral("Could not lower priority: %1").arg(err); break;
        case DN_WHY_FORCED_OPEN: r.explanation = QStringLiteral("Terminated under your explicit force policy."); break;
        case DN_WHY_FORCE_FAILED: r.explanation = QStringLiteral("Force termination failed: %1").arg(err); break;
        default: r.explanation = QStringLiteral("Native guard engine unavailable: nothing further was done."); break;
        }
        out << r;
    }
    return out;
}

}
