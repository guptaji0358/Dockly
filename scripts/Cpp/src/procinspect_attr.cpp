#include "procinspect.h"

#include "dockly_native.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHash>

// The ownership and role decisions run in Rust (native/src/attribute.rs). This file compares paths and
// names (QDir::cleanPath stays in Qt) and writes every sentence.
namespace ProcInspect {

static QString nrm(const QString &p) { return QDir::toNativeSeparators(QDir::cleanPath(p)).toLower(); }

static bool under(const QString &path, const QString &dir)
{
    if (path.isEmpty() || dir.isEmpty())
        return false;
    const QString d = nrm(dir);
    return nrm(path).startsWith(d.endsWith(QLatin1Char('\\')) ? d : d + QLatin1Char('\\'));
}

Inspection attribute(const QVector<ProcessRecord> &procs, const QVector<CardRef> &cards,
                     const std::function<QString(const QString &)> &publisherOf)
{
    QElapsedTimer t;
    t.start();
    Inspection out;
    out.processCount = procs.size();
    const qsizetype n = procs.size();
    const qsizetype m = cards.size();
    out.verdicts.resize(n);

    QHash<QString, QString> pubCache;
    auto publisher = [&](const QString &path) {
        if (!publisherOf)
            return QString();
        auto it = pubCache.find(path);
        if (it == pubCache.end())
            it = pubCache.insert(path, publisherOf(path));
        return *it;
    };

    // direct signals per process and card
    QVector<uint8_t> signalBits(n * m, 0);
    QVector<dn_attr_proc> inputs(n);
    // Each card's path and folder are normalised once here, not once per process.
    QVector<QString> cardExe(m), cardDir(m); // cardDir: normalised folder with its trailing separator, empty = none
    for (qsizetype c = 0; c < m; ++c) {
        const CardRef &cd = cards[c];
        cardExe[c] = cd.exePath.isEmpty() ? QString() : nrm(cd.exePath);
        if (!cd.installDir.isEmpty()) {
            const QString d = nrm(cd.installDir);
            cardDir[c] = d.endsWith(QLatin1Char('\\')) ? d : d + QLatin1Char('\\');
        }
    }
    for (qsizetype i = 0; i < n; ++i) {
        const ProcessRecord &p = procs[i];
        bool anySignal = false;
        const QString pExe = nrm(p.exePath); // used by every card below and by the service check
        for (qsizetype c = 0; c < m; ++c) {
            const CardRef &cd = cards[c];
            uint8_t bits = 0;
            if (!p.exePath.isEmpty() && !cd.exePath.isEmpty() && pExe == cardExe[c])
                bits |= DN_SIG_EXACT;
            if (!p.packageFamily.isEmpty() && !cd.packageFamily.isEmpty()
                && p.packageFamily.compare(cd.packageFamily, Qt::CaseInsensitive) == 0)
                bits |= DN_SIG_PACKAGE;
            // same test as under(p.exePath, cd.installDir), with the normalised forms reused
            if (!bits && !p.exePath.isEmpty() && !cd.installDir.isEmpty() && pExe.startsWith(cardDir[c])) {
                bits |= DN_SIG_UNDER_DIR;
                const QString pub = publisher(p.exePath);
                if (!pub.isEmpty() && !cd.publisher.isEmpty() && pub.compare(cd.publisher, Qt::CaseInsensitive) == 0)
                    bits |= DN_SIG_PUBLISHER;
            }
            signalBits[i * m + c] = bits;
            anySignal = anySignal || bits;
        }
        uint32_t flags = p.hasWindow ? DN_PROC_HAS_WINDOW : 0u;
        if (pExe.endsWith(QLatin1String("\\system32\\services.exe")))
            flags |= DN_PROC_IS_SCM;
        // only a process with a signal of its own can be attributed, so only those need the folder check
        if (anySignal && !p.exePath.isEmpty() && isSharedLocation(QFileInfo(p.exePath).absolutePath()))
            flags |= DN_PROC_SHARED_DIR;
        inputs[i] = dn_attr_proc{p.pid, p.ppid, p.created, flags, 0u};
    }
    QVector<uint8_t> cardBits(m);
    for (qsizetype c = 0; c < m; ++c)
        cardBits[c] = cards[c].packageFamily.isEmpty() ? 0 : DN_CARD_PACKAGED;

    QVector<uint8_t> tiedBits(n * m, 0);
    QVector<dn_attr_verdict> results(n);
    if (dn_attribute(inputs.constData(), uint32_t(n), cardBits.constData(), uint32_t(m), signalBits.constData(),
                     tiedBits.data(), results.data()) != DN_OK) {
        // fail closed: everything stays Unknown and unattributed
        out.error = QStringLiteral("Native process attribution failed.");
        for (qsizetype i = 0; i < n; ++i) {
            out.verdicts[i].proc = procs[i];
            out.verdicts[i].reason = QStringLiteral("Native engine unavailable: untouched.");
        }
        out.elapsedMs = t.elapsed();
        return out;
    }

    auto isService = [&](qsizetype i) {
        const int parent = results[i].parent;
        return parent >= 0 && (inputs[parent].flags & DN_PROC_IS_SCM);
    };
    auto directEvidence = [&](qsizetype i, qsizetype c) {
        const ProcessRecord &p = procs[i];
        const CardRef &cd = cards[c];
        const uint8_t bits = signalBits[i * m + c];
        QStringList ev;
        if (bits & DN_SIG_EXACT)
            ev << QStringLiteral("Executable path equals the card's target (%1)").arg(QDir::toNativeSeparators(p.exePath));
        if (bits & DN_SIG_PACKAGE)
            ev << QStringLiteral("Package identity matches (%1)").arg(p.packageFamily);
        if (bits & DN_SIG_UNDER_DIR)
            ev << QStringLiteral("Runs from the card's install folder (%1)").arg(cd.installDir);
        if (bits & DN_SIG_PUBLISHER)
            ev << QStringLiteral("Same publisher (%1)").arg(publisher(p.exePath));
        return ev;
    };

    for (qsizetype i = 0; i < n; ++i) {
        const dn_attr_verdict &r = results[i];
        Verdict &v = out.verdicts[i];
        v.proc = procs[i];
        v.cls = Class(r.cls);
        if (r.parent >= 0) {
            v.parentValid = true;
            v.parentName = procs[r.parent].name;
        }
        QStringList tiedNames;
        for (qsizetype c = 0; c < m; ++c)
            if (tiedBits[i * m + c])
                tiedNames << cards[c].name;

        if (r.owner >= 0) {
            v.cardId = cards[r.owner].id;
            v.cardName = cards[r.owner].name;
            v.evidence = directEvidence(i, r.owner);
            if (r.via_parent)
                v.evidence << QStringLiteral("Parent process %1 (PID %2) belongs to this card")
                                  .arg(procs[r.parent].name).arg(procs[r.parent].pid);
            if (procs[i].hasWindow)
                v.evidence << QStringLiteral("Owns a visible window");
            if (isService(i))
                v.evidence << QStringLiteral("Started by the Service Control Manager");
            if (!v.parentValid)
                v.evidence << QStringLiteral("Detached: parent PID %1 is gone or was reused").arg(procs[i].ppid);
            switch (r.why) {
            case DN_WHY_MAIN: v.reason = QStringLiteral("The card's own program; never touched."); break;
            case DN_WHY_ESSENTIAL:
                v.reason = QStringLiteral("The card's Main process was started through it, so the app depends on it; never touched.");
                break;
            case DN_WHY_CANDIDATE:
                v.reason = QStringLiteral("Attributed by independent signals, no window, not a service child and nothing visible below it. Candidate only: Stage 2 takes no action.");
                break;
            case DN_WHY_WINDOW:
                v.reason = QStringLiteral("Belongs to this card but shows a window; its role is not proven, so it is left Unknown.");
                break;
            case DN_WHY_SERVICE:
                v.reason = QStringLiteral("Belongs to this card but runs under the service manager; services are never assumed unneeded or essential, so it is left Unknown.");
                break;
            case DN_WHY_MAIN_CHILD:
                v.reason = QStringLiteral("It is a descendant of the card's live Main process (PID %1); children are not assumed unnecessary, so it is left Unknown.")
                               .arg(procs[r.anchor].pid);
                break;
            case DN_WHY_SHARED_DIR:
                v.reason = QStringLiteral("It runs from a shared system location (%1), so it may serve other programs too; left Unknown.")
                               .arg(QDir::toNativeSeparators(QFileInfo(procs[i].exePath).absolutePath()));
                break;
            case DN_WHY_WINDOW_BELOW:
                v.reason = QStringLiteral("Belongs to this card but a visible window runs below it; left Unknown.");
                break;
            default:
                v.reason = QStringLiteral("Belongs to this card, but there is no main window to anchor on yet; left Unknown.");
            }
        } else if (!tiedNames.isEmpty()) {
            v.ambiguousCards = tiedNames;
            v.reason = QStringLiteral("Ambiguous ownership: equally matches %1. Left untouched.").arg(tiedNames.join(QStringLiteral(", ")));
            v.evidence << QStringLiteral("Equal evidence for several cards");
        } else if (procs[i].exePath.isEmpty()) {
            v.reason = QStringLiteral("Executable path not readable (protected process). Left untouched, no elevation attempted.");
        } else {
            // note a lone weak signal so the user can see why it was not attributed
            for (qsizetype c = 0; c < m; ++c)
                if (signalBits[i * m + c])
                    v.evidence << directEvidence(i, c) << QStringLiteral("...but only one weak signal for %1").arg(cards[c].name);
            v.reason = v.evidence.isEmpty() ? QStringLiteral("No signal links it to any card. Left untouched.")
                                            : QStringLiteral("Not enough independent signals to name an owner. Left untouched.");
        }
    }
    out.elapsedMs = t.elapsed();
    return out;
}

}
