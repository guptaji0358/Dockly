#include "appcore.h"
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QMessageAuthenticationCode>
#include "appsettings.h"
#include "database.h"
#include "softwarescanner.h"
#include "iconpack.h"
#include "procinspect.h"
#include "guardengine.h"
#include "attribute_reference.h"
#include "guard_reference.h"
#include "port8_reference.h"
#include "port9_reference.h"
#include "port10_reference.h"
#include "port11_reference.h"
#include "guardstartup.h"
#include "rusttext.h"
#include <vector>
#include "itemmodel.h"
#include "browserdiscovery.h"
#include "pyhelper.h"
#include <QDir>

#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QScopeGuard>
#include <QSettings>
#include <QTcpSocket>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QtTest>

// Reports one fixed live identity and records nothing else: no real process is ever touched.
struct FixedOps : Guard::ProcessOps {
    Guard::LiveIdentity id;
    int forced = 0;
    Guard::LiveIdentity identity(quint32) override { return id; }
    int requestClose(quint32, quint64) override { return 0; }
    bool forceTerminate(quint32, quint64, QString *) override { ++forced; return true; }
    bool setPriority(quint32, quint64, int, int *, QString *) override { return false; }
    void sleepMs(int) override {}
};

// A fake OS whose answers come from a seed. Two runs that ask the same things in the same order get
// the same answers, and the log shows every call.
struct ScriptOps : Guard::ProcessOps {
    explicit ScriptOps(quint32 seed) : rng(seed) {}
    QRandomGenerator rng;
    QStringList log;
    std::atomic_bool cancel{false};
    bool oneIn(int n) { return rng.bounded(n) == 0; }
    void note(const QString &what) { log << what; if (oneIn(60)) cancel = true; }
    int someClass() { const int c[] = {0, 0x20, 0x20, 0x40, 0x4000, 0x80}; return c[rng.bounded(6)]; }
    Guard::LiveIdentity identity(quint32 pid) override
    {
        note(QStringLiteral("identity %1").arg(pid));
        Guard::LiveIdentity id;
        id.alive = !oneIn(8); id.accessDenied = oneIn(20); id.unreadable = oneIn(20);
        id.created = oneIn(15) ? 0 : oneIn(15) ? 6 : 5;
        id.exePath = oneIn(15) ? QString() : oneIn(15) ? QStringLiteral("C:\B.exe") : QStringLiteral("C:\A.exe");
        return id;
    }
    int requestClose(quint32 pid, quint64) override { note(QStringLiteral("close %1").arg(pid)); return rng.bounded(3); }
    bool forceTerminate(quint32 pid, quint64, QString *err) override
    {
        note(QStringLiteral("force %1").arg(pid));
        if (!oneIn(3)) return true;
        *err = QStringLiteral("no"); return false;
    }
    bool setPriority(quint32 pid, quint64, int cls, int *prior, QString *err) override
    {
        note(QStringLiteral("set %1 %2").arg(pid).arg(cls));
        if (oneIn(5)) { *err = QStringLiteral("no"); return false; }
        *prior = someClass(); return true;
    }
    void sleepMs(int ms) override { note(QStringLiteral("sleep %1").arg(ms)); }
    int priorityOf(quint32 pid, quint64) override { note(QStringLiteral("priority %1").arg(pid)); return someClass(); }
};

static QStringList recordLines(const QVector<Guard::ActionRecord> &records)
{
    QStringList out;
    for (const auto &r : records)
        out << QStringLiteral("%1|%2|%3|%4|%5|%6|%7").arg(r.pid).arg(int(r.outcome)).arg(r.acted).arg(r.priorClass)
                   .arg(r.stored).arg(r.cardId, r.explanation);
    return out;
}

// Startup entries in memory, with failures drawn from a seed.
struct ScriptBackend : Guard::StartupBackend {
    QRandomGenerator rng{1};
    QMap<QString, QString> values; // name -> value
    QStringList log;
    bool oneIn(int n) { return rng.bounded(n) == 0; }
    QVector<Guard::StartupEntry> list() override { return {}; }
    bool read(Guard::StartupSource s, const QString &n, Guard::StartupEntry *out) override
    {
        log << "read " + n;
        if (oneIn(9)) return false;
        *out = {};
        out->source = s; out->name = n; out->location = "loc"; out->present = values.contains(n);
        out->value = values.value(n); out->meta = "m"; out->exeHint = oneIn(10) ? QString() : "C:\\Apps\\" + n + ".exe";
        return true;
    }
    bool remove(Guard::StartupSource, const QString &n, QString *err) override
    {
        log << "remove " + n;
        if (oneIn(6)) { *err = "denied"; return false; }
        if (!oneIn(6)) values.remove(n);
        return true;
    }
    bool write(Guard::StartupSource, const QString &n, const QString &v, const QString &meta, QString *err) override
    {
        log << "write " + n + " " + v + " " + meta;
        if (oneIn(6)) { *err = "denied"; return false; }
        values[n] = oneIn(6) ? v + "x" : v;
        return true;
    }
};

struct PlainProtector : Guard::ValueProtector {
    bool broken = false;
    QByteArray protect(const QByteArray &p, bool *ok) override { *ok = !broken; return "P" + p; }
    QByteArray unprotect(const QByteArray &b, bool *ok) override { *ok = !broken; return b.mid(1); }
};

static QStringList storeLines(const Guard::GuardStore &store, const QString &db)
{
    QStringList out;
    for (const auto &e : store.entries())
        out << QStringList{QString::number(e.id), e.cardId, e.name, e.state, e.originalHash}.join('|');
    {
        QSqlDatabase conn = QSqlDatabase::addDatabase("QSQLITE", "port11");
        conn.setDatabaseName(db);
        conn.open();
        QSqlQuery q(conn);
        q.exec("SELECT entry_id, kind, detail FROM recovery_events ORDER BY id");
        while (q.next())
            out << QStringList{q.value(0).toString(), q.value(1).toString(), q.value(2).toString()}.join('|');
    }
    QSqlDatabase::removeDatabase("port11");
    return out;
}

class CoreTest : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;
    QTemporaryFile m_realFile;
    AppCore *core = nullptr;
    QVariant m_autostart; // the real Windows autostart entry, read before AppCore starts

    static QSettings runKey()
    {
        return QSettings(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                         QSettings::NativeFormat);
    }

private slots:
    // The Rust keys and tags (native/src/item.rs) must equal what the Qt code produced before:
    // they are stored in library.db.
    void rustItemTextMatchesQt()
    {
        const auto oldTarget = [](const QString &target) {
            const QString t = target.trimmed();
            const int scheme = t.indexOf(QLatin1String("://"));
            if (scheme < 0)
                return QDir::cleanPath(t).toLower();
            int end = scheme + 3;
            while (end < t.size() && !QStringLiteral("/?#").contains(t.at(end)))
                ++end;
            return t.left(end).toLower() + t.mid(end);
        };
        const auto oldLaunch = [&](const QString &target, const QString &args) {
            const QString a = args.simplified();
            return a.isEmpty() ? oldTarget(target) : oldTarget(target) + QChar(0x1f) + a.toLower();
        };
        const auto oldTags = [](const QString &text) {
            QStringList out;
            for (QString t : text.split(QRegularExpression("[,;\\s]+"), Qt::SkipEmptyParts)) {
                t = t.toLower();
                while (t.startsWith(QLatin1Char('#')))
                    t.remove(0, 1);
                t.replace(QLatin1Char('_'), QLatin1Char('-'));
                if (!t.isEmpty() && t.size() <= 24 && !out.contains(t))
                    out << t;
            }
            out.sort();
            return out.mid(0, 12);
        };

        // every path of up to 7 characters that matter to path cleaning
        const QString alphabet = QStringLiteral("a./\\:");
        int mismatches = 0;
        for (int length = 0, count = 1; length <= 7; ++length, count *= int(alphabet.size())) {
            for (int n = 0; n < count; ++n) {
                QString s;
                for (int i = 0, rest = n; i < length; ++i, rest /= int(alphabet.size()))
                    s += alphabet.at(rest % alphabet.size());
                if (Item::normalizedTarget(s) != oldTarget(s) && ++mismatches <= 40)
                    qWarning().noquote() << "path" << s << "new" << Item::normalizedTarget(s) << "old" << oldTarget(s);
            }
        }
        QCOMPARE(mismatches, 0);

        // random strings built from the pieces that matter to paths, links and tags
        const QStringList pieces = {
            "a", "B", "c", "..", ".", "/", "/", "\\", "\\", ":", "://", "?", "#", " ", "\t", "\n", ",", ";", "_",
            "-", "C:", "http", "Z9", "long-long-long-word", QString(QChar(0x00A0)), QString(QChar(0x2003)),
            QString(QChar(0x0130)), QString(QChar(0x03A3)), QString(QChar(0x00C9)), QString(QChar(0xD800)),
            QString::fromUtf8("\xF0\x90\x90\x80"), QString(QChar(0))
        };
        QRandomGenerator random(1234);
        const auto make = [&] {
            QString s;
            for (int n = random.bounded(14); n > 0; --n)
                s += pieces.at(random.bounded(int(pieces.size())));
            return s;
        };
        for (int i = 0; i < 100000; ++i) {
            const QString a = make(), b = make();
            const QByteArray context = a.toUtf8().toPercentEncoding() + " | " + b.toUtf8().toPercentEncoding();
            // Unpaired surrogates are the one intended difference (Qt turns them into U+FFFD or drops
            // every tag, Rust keeps them): such input only has to get through.
            if (!a.isValidUtf16() || !b.isValidUtf16()) {
                Item::normalizedLaunch(a, b);
                Item::parseTags(a + b);
                continue;
            }
            QVERIFY2(Item::normalizedTarget(a) == oldTarget(a), context.constData());
            QVERIFY2(Item::normalizedLaunch(a, b) == oldLaunch(a, b), context.constData());
            QVERIFY2(Item::parseTags(a + b) == oldTags(a + b), context.constData());
        }
        const QString big = QStringLiteral("C:/") + QString(5000, QLatin1Char('X')); // past the first buffer
        QCOMPARE(Item::normalizedTarget(big), oldTarget(big));
    }

    // Quick-search order and site matching (native/src/search.rs, sites.rs) against the old Qt code.
    void rustSearchAndSitesMatchQt()
    {
        const QStringList pieces = {
            "a", "B", "pad", " ", " ", ".", "/", "://", "www.", "WWW.", "http", "x.io", "-", "\t", "\n",
            QString(QChar(0x00A0)), QString(QChar(0x0130)), QString(QChar(0x03A3)), QString(QChar(0x00C9)),
            QString(QChar(0x00B7)), QString::fromUtf8("\xF0\x90\x90\x80")
        };
        QRandomGenerator random(81);
        const auto make = [&](int most) {
            QString s;
            for (int n = random.bounded(most); n > 0; --n)
                s += pieces.at(random.bounded(int(pieces.size())));
            return s;
        };
        const auto u = [](const QString &s) { return Rust::units(s); };
        const auto n = [](const QString &s) { return Rust::length(s); };
        for (int i = 0; i < 60000; ++i) {
            const QString a = make(10), b = make(4), c = make(5), d = make(8);
            const QByteArray context = QStringList{a, b, c, d}.join('|').toUtf8().toPercentEncoding();
            const bool favorite = i % 2;
            QVERIFY2(dn_search_rank(u(a), n(a), u(b), n(b), favorite) == Ref::searchRank(a, b, favorite), context.constData());
            const QString host = Rust::text([&](uint16_t *o, uint32_t cap, uint32_t *count) {
                return dn_site_normalize_host(u(a), n(a), o, cap, count);
            });
            QVERIFY2(host == Ref::normalizeHost(a), context.constData());
            QVERIFY2((dn_site_host_matches(u(a), n(a), u(b), n(b)) == 1) == Ref::hostMatches(a, b), context.constData());
            const QString label = Rust::text([&](uint16_t *o, uint32_t cap, uint32_t *count) {
                return dn_site_label(u(a), n(a), o, cap, count);
            });
            QVERIFY2(label == Ref::label(a), context.constData());
            const uint32_t by = uint32_t(i % 3);
            const QString byName = by == DN_GROUP_BY_PATH ? "path" : by == DN_GROUP_BY_SUBDOMAIN ? "subdomain" : "none";
            const QString group = Rust::text([&](uint16_t *o, uint32_t cap, uint32_t *count) {
                return dn_site_group_name(by, u(c), n(c), u(a), n(a), u(b), n(b), u(d), n(d), o, cap, count);
            });
            QVERIFY2(group == Ref::groupName(byName, c, a, b, d), context.constData());
        }
    }

    // Every combination of pointer facts around each threshold (native/src/dock.rs).
    void rustDockMatchesCpp()
    {
        const double scores[] = {0, 50, 100, 150, 199, 200, 250, 266.5, 300, 500, 600, 666, 700, 900};
        const double speeds[] = {0, 249, 250, 251, 699, 700, 701, 899, 900, 901, 5000};
        for (double score : scores)
            for (double speed : speeds)
                for (uint32_t facts = 0; facts < 16; ++facts) {
                    double old = score, now = -1;
                    const bool open = Ref::dockIntent(old, speed, facts & DN_DOCK_IN_EDGE, facts & DN_DOCK_BUTTON_HELD,
                                                      facts & DN_DOCK_AT_WALL, facts & DN_DOCK_CALM_APP);
                    QCOMPARE(dn_dock_intent(score, speed, facts, &now), open ? 1 : 0);
                    QCOMPARE(now, old);
                }
        const double distances[] = {0, 89, 90, 91, 159, 160, 161, 349, 350, 351};
        const qint64 times[] = {-1, 0, 149, 150, 151, 499, 500, 501};
        for (double dist : distances)
            for (double speed : speeds)
                for (qint64 away : times)
                    for (uint32_t facts = 0; facts < 64; ++facts) {
                        const int old = Ref::dockLeave(facts & (DN_DOCK_IN_DOCK | DN_DOCK_IN_EDGE),
                                                       facts & DN_DOCK_BUTTON_HELD, facts & DN_DOCK_APPROACHING,
                                                       dist, speed, away);
                        QCOMPARE(dn_dock_leave(facts, dist, speed, away), old);
                    }
    }

    // Name choice, install-folder choice and the final merge (native/src/naming.rs).
    void rustNamingMatchesQt()
    {
        const QStringList pieces = {
            "a", "B", "tool", "Tool", "update", "agent", "helper", " ", " ", "_", "-", ".", "/", "\\", "://",
            "1.2.3", "x64", "(x86)", ".exe", "v2", "operating system", "{0a1b2c3d-1234-", "setup",
            QString(QChar(0x00C9)), QString(QChar(0x0928)), QString(QChar(0x093F)), QString(70, 'q')
        };
        QRandomGenerator random(82);
        const auto make = [&](int most) {
            QString s;
            for (int n = random.bounded(most); n > 0; --n)
                s += pieces.at(random.bounded(int(pieces.size())));
            return s;
        };
        for (int i = 0; i < 20000; ++i) {
            const QString exe = i % 3 ? "C:/x/" + make(3) + ".exe" : QString();
            QVector<NameCandidate> cands;
            for (int n = random.bounded(5); n > 0; --n)
                cands.append({make(6), 20 + random.bounded(41)});
            QByteArray context = exe.toUtf8();
            for (const NameCandidate &c : cands)
                context += '|' + c.text.toUtf8().toPercentEncoding() + ':' + QByteArray::number(c.prior);
            for (const NameCandidate &c : cands)
                QVERIFY2(nameQuality(c.text, exe) == Ref::nameQuality(c.text, exe), context.constData());
            QVERIFY2(rankNames(cands, exe) == Ref::rankNames(cands, exe), context.constData());

            const QString app = Ref::squash(make(4)), pub = Ref::squash(make(3)), base = Ref::squash(make(4)),
                          desc = Ref::squash(make(4));
            const bool nested = i % 2;
            int32_t score = -1;
            QCOMPARE(dn_exe_score(Rust::units(app), Rust::length(app), Rust::units(pub), Rust::length(pub),
                                  Rust::units(base), Rust::length(base), Rust::units(desc), Rust::length(desc),
                                  nested, &score),
                     DN_OK);
            QCOMPARE(score, Ref::exeScore(app, pub, base, desc, nested));
        }

        // few names, arguments and folders, so that entries collide often
        const QStringList folders = {"", "c:/a", "c:/a/b", "c:/a/b/c", "c:/ab", "d:/a"};
        int merged = 0;
        for (int round = 0; round < 40000; ++round) {
            QVector<Ref::Entry> entries;
            std::vector<uint32_t> names, args, facts, lengths;
            QString dirs;
            for (int n = random.bounded(8); n > 0; --n) {
                const int name = random.bounded(2), arg = random.bounded(3);
                const bool packaged = random.bounded(3) == 0;
                const QString dir = packaged ? QString() : folders.at(random.bounded(int(folders.size())));
                entries.append({QString::number(name), arg ? QString::number(arg) : QString(), packaged, dir});
                names.push_back(uint32_t(name));
                args.push_back(uint32_t(arg));
                facts.push_back((packaged ? DN_MERGE_PACKAGED : 0u) | (arg ? 0u : DN_MERGE_NO_ARGS));
                lengths.push_back(Rust::length(dir));
                dirs += dir;
            }
            std::vector<int32_t> into(names.size(), -2);
            QCOMPARE(dn_merge_plan(names.data(), args.data(), facts.data(), lengths.data(), uint32_t(names.size()),
                                   Rust::units(dirs), Rust::length(dirs), into.data()),
                     DN_OK);
            const QVector<int> old = Ref::mergePlan(entries);
            for (int j = 0; j < old.size(); ++j) {
                QCOMPARE(into[size_t(j)], old[j]);
                merged += old[j] >= 0;
            }
        }
        qInfo() << "rustNamingMatchesQt compared" << merged << "merges";
        QVERIFY(merged > 1000);
    }

    // Scanner text rules, the first grouping pass and browser engines (native/src/scan*.rs) against the
    // old Qt code.
    void rustScanMatchesQt()
    {
        const QStringList pieces = {
            "a", "B", "1", "2", "0", ".", ".", "-", "_", " ", " ", "\t", "\n", "(", ")", "[", "]", "%", "%", "\"",
            ",", "/", "\\", ":", "{", "!", "v", "V", "version", "ersion", "x64", "X86", "-bit", "64", "32-bit",
            "amd64", "arm64", ".exe", ".EXE", ".ex", "unins", "Uninstall", "uninst", "setup", "SETUP", "install",
            "installer", "installed", "vc_redist", "vcredist", "msiexec", "msiexec.exe", "dxsetup", "dotnet",
            "windowsdesktop-runtime", "readme", "release notes", "documentation", "manual", "help", "website",
            "license", "changelog", "what's new", "repair", "windows", "bin", "app", "app-", "current", "latest",
            "program files", " (x86)", "shell:", "AppsFolder", "shell:AppsFolder", "chrome", "firefox", "arc",
            "msedge", "floorp", "%DOCKLY_T10%", "%DOCKLY_UNSET%", "C:",
            QString(QChar(0x017F)), QString(QChar(0x212A)), QString(QChar(0x00A0)), QString(QChar(0x2003)),
            QString(QChar(0x00C9)), QString(QChar(0x0130)), QString(QChar(0x0663)), QString(QChar(0x0928))
        };
        QRandomGenerator random(103);
        const auto make = [&](int most) {
            QString s;
            for (int n = random.bounded(most); n > 0; --n)
                s += pieces.at(random.bounded(int(pieces.size())));
            return s;
        };
        const auto u = [](const QString &s) { return Rust::units(s); };
        const auto n = [](const QString &s) { return Rust::length(s); };
        qputenv("DOCKLY_T10", "C:\\a %DOCKLY_T10% b");
        qunsetenv("DOCKLY_UNSET");
        int noise = 0, installers = 0, stripped = 0, commands = 0;
        for (int i = 0; i < 200000; ++i) {
            const QString s = make(10);
            const QByteArray context = s.toUtf8().toPercentEncoding();
            const char *c = context.constData();
            const bool noisy = dn_noise_name(u(s), n(s)) == 1;
            QVERIFY2(noisy == Ref10::noiseName(s), c);
            noise += noisy;
            const bool installer = dn_installer_file(u(s), n(s), nullptr, 0) == 1;
            QVERIFY2(installer == Ref10::installerBase(s), c);
            installers += installer;
            QVERIFY2((dn_installer_description(u(s), n(s)) == 1) == Ref10::installerDescription(s), c);
            const QString plain = stripVersionDecoration(s);
            QVERIFY2(plain == Ref10::stripVersionDecoration(s), c);
            stripped += plain != s.trimmed();

            bool ok = false, oldOk = false;
            QVERIFY2(expandEnvironment(s, &ok) == Ref10::expandEnvironment(s, &oldOk) && ok == oldOk, c);
            for (const QString &value : {s, "\"" + s, s + ".exe" + make(4), "\"" + s + ".exe\"" + make(4)}) {
                QString args = "x", oldArgs = "x";
                const QString exe = exeFromRegistryValue(value, &args);
                const QByteArray what = value.toUtf8().toPercentEncoding();
                QVERIFY2(exe == Ref10::exeFromRegistryValue(value, &oldArgs) && args == oldArgs, what.constData());
                commands += !exe.isEmpty();
            }

            for (const QString &target : {s, "shell:AppsFolder" + s, " Shell:appsfolder\\" + s})
                QVERIFY2(isPackagedTarget(target) == Ref10::isPackagedTarget(target), c);
            const QString trimmed = s.trimmed();
            QVERIFY2(trimmed.mid(dn_aumid_start(u(trimmed), n(trimmed))) == Ref10::normalizeAumid(s), c);
            QVERIFY2((dn_aumid_like(u(s), n(s)) == 1) == Ref10::looksLikeAumid(s), c);
            const QString lower = s.toLower();
            const bool digit = !s.isEmpty() && s[0].isDigit();
            QVERIFY2((dn_product_folder(u(lower), n(lower), digit) == 1) == Ref10::productFolder(s), c);
            for (const QString &exe : {s, s + ".exe", "C:/x/" + s + ".EXE"})
                QVERIFY2(BrowserDiscovery::browserTypeFor(exe) == Ref10::browserTypeFor(exe), c);
        }
        qunsetenv("DOCKLY_T10");
        qInfo() << "rustScanMatchesQt" << noise << "noise" << installers << "installers" << stripped << "stripped"
                << commands << "commands";
        QVERIFY(noise > 1000 && installers > 100 && stripped > 1000 && commands > 1000);

        for (int s = 0; s < 5; ++s)
            QCOMPARE(dn_source_prior(uint32_t(s)), Ref10::sourcePrior(AppSource(s)));
        int joined = 0;
        for (int round = 0; round < 40000; ++round) {
            QVector<Ref10::Raw> old;
            std::vector<uint32_t> sources, facts, keys, bases;
            QHash<QString, uint32_t> ids;
            const auto id = [&](const QString &key) {
                if (!ids.contains(key))
                    ids.insert(key, uint32_t(ids.size()));
                return ids.value(key);
            };
            for (int count = random.bounded(9); count > 0; --count) {
                const auto source = AppSource(random.bounded(5));
                const bool noLaunch = random.bounded(8) == 0, isNoise = random.bounded(8) == 0;
                const QString base = QString::number(random.bounded(3));
                const QString args = random.bounded(2) ? QString::number(random.bounded(2)) : QString();
                old.append({source, noLaunch, isNoise, base, args});
                sources.push_back(uint32_t(source));
                facts.push_back((noLaunch ? DN_RECORD_NO_LAUNCH : 0u) | (isNoise ? DN_RECORD_NOISE : 0u)
                                | (args.isEmpty() ? DN_RECORD_NO_ARGS : 0u));
                keys.push_back(id(args.isEmpty() ? base : base + QChar(0x1f) + args));
                bases.push_back(id(base));
            }
            std::vector<int32_t> into(sources.size(), -3);
            QCOMPARE(dn_group_plan(sources.data(), facts.data(), keys.data(), bases.data(), uint32_t(sources.size()),
                                   into.data()),
                     DN_OK);
            const QVector<int> expected = Ref10::groupPlan(old);
            for (int j = 0; j < expected.size(); ++j) {
                QCOMPARE(into[size_t(j)], expected[j]);
                joined += expected[j] >= 0 && expected[j] != j;
            }
        }
        QVERIFY(joined > 1000);
    }

    // Add-item rules and "#" filters (native/src/add_item.rs, filter.rs) against the old Qt code.
    void rustAddAndFilterMatchQt()
    {
        const QStringList pieces = {
            "#", "#", " ", " ", " ", "\t", "\n", "a", "B", "we", "web", "work", "s", "www.", "WWW.", "://", "mailto:",
            "x.io", "/", ".", QString(QChar(0x00A0)), QString(QChar(0x2003)), QString(QChar(0x0130)),
            QString(QChar(0x03A3)), QString(QChar(0x00C9)), QString::fromUtf8("\xF0\x90\x90\x80")
        };
        QRandomGenerator random(91);
        const auto make = [&](int most) {
            QString s;
            for (int n = random.bounded(most); n > 0; --n)
                s += pieces.at(random.bounded(int(pieces.size())));
            return s;
        };
        const auto u = [](const QString &s) { return Rust::units(s); };
        const auto n = [](const QString &s) { return Rust::length(s); };
        const QVector<QPair<QString, QString>> categories = {{"software", "apps"}, {"documents", "docs"},
            {"entertainment", "media"}, {"web", "links"}, {"collections", "workspaces"}};
        int chosenCount = 0;
        for (int i = 0; i < 60000; ++i) {
            const QString a = make(10), b = make(6);
            const QByteArray context = (a + '|' + b).toUtf8().toPercentEncoding();
            const QString url = Rust::text([&](uint16_t *o, uint32_t cap, uint32_t *count) {
                return dn_url_complete(u(a), n(a), o, cap, count);
            });
            QVERIFY2(url == Ref::completeUrl(a), context.constData());
            const QString name = Rust::text([&](uint16_t *o, uint32_t cap, uint32_t *count) {
                return dn_web_name(u(a), n(a), u(b), n(b), o, cap, count);
            });
            QVERIFY2(name == Ref::webName(a, b), context.constData());

            uint32_t picked = 9, start = 0, length = 0;
            const QString word = Rust::text([&](uint16_t *o, uint32_t cap, uint32_t *count) {
                return dn_filter_parse(u(a), n(a), &picked, &start, &length, o, cap, count);
            });
            const Ref::Filter old = Ref::parseFilter(a);
            QVERIFY2(word == old.word, context.constData());
            QVERIFY2((picked != 0) == old.picked, context.constData());
            QVERIFY2(a.mid(start, length) == old.needle, context.constData());
            QVERIFY2((dn_filter_offers(u(a), n(a), u(b), n(b), u(url), n(url)) == 1) == Ref::filterOffers(a, b, url),
                     context.constData());

            // a short word and few tags, so that exact and abbreviated matches both happen
            static const QStringList words = {"", "s", "so", "software", "apps", "w", "we", "web", "websites", "wor",
                                              "work", "workspaces", "d", "docs", "x", "co", "media"};
            const QString typed = words.at(random.bounded(int(words.size())));
            QStringList tags;
            for (int k = random.bounded(4); k > 0; --k)
                tags << words.at(1 + random.bounded(int(words.size()) - 1));
            QString joined;
            std::vector<uint32_t> lengths;
            for (const auto &c : categories) {
                joined += c.first + c.second;
                lengths.push_back(n(c.first));
                lengths.push_back(n(c.second));
            }
            for (const QString &t : tags) {
                joined += t;
                lengths.push_back(n(t));
            }
            int32_t chosen = -2;
            QCOMPARE(dn_filter_choose(u(typed), n(typed), uint32_t(categories.size()), uint32_t(tags.size()),
                                      lengths.data(), u(joined), n(joined), &chosen),
                     DN_OK);
            QCOMPARE(chosen, Ref::chooseFilter(typed, categories, tags));
            chosenCount += chosen >= categories.size();
        }
        QVERIFY(chosenCount > 1000); // tags really were picked

        const QStringList extensions = {"", "exe", "lnk", "bat", "cmd", "com", "mp4", "mkv", "avi", "mov", "webm",
            "mp3", "wav", "flac", "ogg", "m4a", "png", "jpg", "jpeg", "gif", "bmp", "webp", "svg", "EXE", "ex",
            "exee", "txt", "pdf"};
        for (const QString &ext : extensions)
            for (int hint = -1; hint <= LH::Browser + 1; ++hint)
                QCOMPARE(dn_drop_category(u(ext), n(ext), hint), Ref::dropCategory(ext, hint));
    }

    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        qputenv("LH_DATA_DIR", m_dir.path().toUtf8());
        QVERIFY(m_realFile.open());
        core = AppCore::instance();
        core->settings()->set("checkMissingOnStartup", false);
        m_autostart = runKey().value("Dockly");
        core->init();
        QVERIFY(QFile::exists(m_dir.path() + "/library.db"));
        QVERIFY(QFile::exists(m_dir.path() + "/catalog.db"));
        QCOMPARE(core->queryIds(LH::ModeCategory, LH::AllCategories, {}, {}).size(), 0);
        // Detected software is never turned into cards on its own.
        QCOMPARE(core->queryIds(LH::ModeCategory, LH::Software, {}, {}).size(), 0);
    }

    // A separate profile (LH_DATA_DIR) must never add, change or remove the user's autostart entry.
    void separateProfileLeavesAutostartAlone()
    {
#ifndef Q_OS_WIN
        QSKIP("Windows only");
#endif
        // put the entry back if the check fails, so a regression does not damage the machine
        const auto restore = qScopeGuard([this] {
            QSettings run = runKey();
            if (run.value("Dockly") == m_autostart)
                return;
            if (m_autostart.isValid())
                run.setValue("Dockly", m_autostart);
            else
                run.remove("Dockly");
        });
        QCOMPARE(runKey().value("Dockly"), m_autostart); // after init()
        core->settings()->set("startWithWindows", true);
        QCOMPARE(runKey().value("Dockly"), m_autostart);
        core->settings()->set("startWithWindows", false);
        QCOMPARE(runKey().value("Dockly"), m_autostart);
    }

    void addNormalizesAndDedupes()
    {
        const QString id = core->addItem(LH::Web, {}, "example.com/path");
        QVERIFY(!id.isEmpty());
        QCOMPARE(core->item(id).target, QString("https://example.com/path"));
        QCOMPARE(core->item(id).name, QString("example.com"));
        QCOMPARE(core->addItem(LH::Web, "dup", "https://example.com/path"), id);
        QCOMPARE(core->item(id).status, LH::Normal);
    }

    void statusDetection()
    {
        const QString bad = core->addItem(LH::Web, "bad", "https://");
        QCOMPARE(core->item(bad).status, LH::Warning);
        const QString gone = core->addItem(LH::Document, "gone", m_dir.path() + "/nope.pdf");
        QCOMPARE(core->item(gone).status, LH::Missing);
        QCOMPARE(core->launch(gone), int(LH::TargetMissing));
        QCOMPARE(core->launch(bad), int(LH::TargetMissing));

        // "Locate again": pointing at a real file clears the warning.
        QVERIFY(core->updateItem(gone, "found", m_realFile.fileName()));
        QCOMPARE(core->item(gone).status, LH::Normal);
    }

    void collectionsAndModel()
    {
        const QString a = core->addItem(LH::Document, "a", m_realFile.fileName());
        const QString web = core->addItem(LH::Web, "w", "https://qt.io");
        const QString col = core->createCollection("Work");
        core->addToCollection(col, {a, web, web, col}); // duplicate and self are ignored
        QCOMPARE(core->item(col).memberCount, 2);

        ItemModel members;
        members.setMode(LH::ModeMembers);
        members.setCollectionId(col);
        QCOMPARE(members.count(), 2);

        core->setFavorite(web, true);
        ItemModel favs;
        favs.setMode(LH::ModeFavorites);
        QVERIFY(favs.count() >= 1);

        ItemModel search;
        search.setSearch("qt.io");
        QCOMPARE(search.count(), 1);

        // Deleting an item removes it from collections too.
        core->removeItem(web);
        QCOMPARE(core->item(col).memberCount, 1);
        QCOMPARE(members.count(), 1);
    }

    void registryValueParsing()
    {
        QCOMPARE(exeFromRegistryValue("\"C:\\Apps\\A\\a.exe\",0"), QString("C:/Apps/A/a.exe"));
        QCOMPARE(exeFromRegistryValue("C:\\Apps\\A\\a.exe,-3"), QString("C:/Apps/A/a.exe"));
        QCOMPARE(exeFromRegistryValue("  C:\\Apps\\A\\a.EXE "), QString("C:/Apps/A/a.EXE"));
        QVERIFY(exeFromRegistryValue("C:\\Apps\\A\\a.ico").isEmpty());
        QVERIFY(exeFromRegistryValue("C:\\Windows\\system32\\shell32.dll,-3").isEmpty());
        QVERIFY(exeFromRegistryValue({}).isEmpty());
    }

    void registryValueExpandsEnvironmentVariables()
    {
        qputenv("DOCKLY_TEST_DIR", "C:\\Apps");
        QCOMPARE(exeFromRegistryValue("%DOCKLY_TEST_DIR%\\A\\a.exe,0"), QString("C:/Apps/A/a.exe"));
        QCOMPARE(exeFromRegistryValue("\"%DOCKLY_TEST_DIR%\\a.exe\""), QString("C:/Apps/a.exe"));
        qputenv("DOCKLY_TEST_LOOP", "%DOCKLY_TEST_LOOP%");
        exeFromRegistryValue("%DOCKLY_TEST_LOOP%\\a.exe"); // must terminate
        qunsetenv("DOCKLY_TEST_DIR");
        qunsetenv("DOCKLY_TEST_LOOP");
    }

    void noiseIsMatchedByWholeWord()
    {
        QVERIFY(looksLikeNoise("Foo Help", "C:/x/foo.exe"));
        QVERIFY(looksLikeNoise("Foo Uninstaller", "C:/x/foo.exe"));
        QVERIFY(looksLikeNoise("Product Setup", "C:/x/foo.exe"));
        QVERIFY(!looksLikeNoise("Helpdesk Pro", "C:/x/foo.exe"));
        QVERIFY(!looksLikeNoise("Manualist", "C:/x/foo.exe"));
        QVERIFY(!looksLikeNoise("Setuptools GUI Studio", "C:/x/foo.exe"));
    }

    void packagedTargetsAreRecognised()
    {
        QVERIFY(isPackagedTarget("shell:AppsFolder\\Microsoft.WindowsCalculator_8wekyb3d8bbwe!App"));
        QVERIFY(isPackagedTarget("SHELL:appsfolder/Foo_123!App")); // after cleanPath-style separators
        QVERIFY(!isPackagedTarget("C:\\Apps\\a.exe"));
        QVERIFY(!isPackagedTarget("shell:AppsFolder\\"));
        QVERIFY(!isPackagedTarget("https://example.com"));
        QCOMPARE(packagedAppId("shell:AppsFolder\\Foo_123!App"), QString("Foo_123!App"));
        QVERIFY(packagedAppId("C:\\Apps\\a.exe").isEmpty());
        QVERIFY(!packagedAppExists("shell:AppsFolder\\Not.A.Real.Package_0000000000000!App"));

        QVector<RawRecord> in;
        in.append({AppSource::Packaged, "Calculator", "shell:AppsFolder\\Microsoft.WindowsCalculator_8wekyb3d8bbwe!App", {}});
        in.append({AppSource::Packaged, "Calculator again", "SHELL:AppsFolder\\microsoft.windowscalculator_8wekyb3d8bbwe!app", {}});
        const QVector<ScannedApp> out = mergeRecords(in, true);
        QCOMPARE(out.size(), 1); // same AUMID in another case is the same program
        QCOMPARE(out[0].target, QString("shell:AppsFolder\\Microsoft.WindowsCalculator_8wekyb3d8bbwe!App"));
        QCOMPARE(out[0].sources, 1 << int(AppSource::Packaged));
        QVERIFY(out[0].installDir.isEmpty() && out[0].publisher.isEmpty());
    }

    void noiseRules()
    {
        QVERIFY(looksLikeNoise("Uninstall Foo", "C:/x/foo.exe"));
        QVERIFY(looksLikeNoise("Foo", "C:/x/unins000.exe"));
        QVERIFY(looksLikeNoise("Foo", "C:/Windows/System32/msiexec.exe"));
        QVERIFY(!looksLikeNoise("Visual Studio Code", "C:/x/Code.exe"));
    }

    void mergeKeepsFirstRecordPerExe()
    {
        QVector<RawRecord> in;
        in.append({AppSource::StartMenu, "Alpha", "C:/Apps/al.exe", {}});
        in.append({AppSource::Uninstall, "Alpha Duplicate", "c:/apps/AL.exe", {}});
        in.append({AppSource::Uninstall, "Uninstall Beta", "C:/Apps/beta.exe", {}});
        RawRecord lazy{AppSource::AppPaths, "gamma", "C:/Apps/gamma.exe", [] { return QString("Gamma Pro"); }};
        in.append(lazy);
        in.append({AppSource::AppPaths, "x", "C:/Apps/x.exe", [] { return QString(); }}); // unresolvable name
        const QVector<ScannedApp> out = mergeRecords(in);
        QCOMPARE(out.size(), 2);
        QCOMPARE(out[0].name, QString("Alpha"));
        QCOMPARE(out[0].target, QDir::toNativeSeparators("C:/Apps/al.exe"));
        QCOMPARE(out[1].name, QString("Gamma Pro"));
    }

    void mergeFillsMissingMetadataFromLaterSources()
    {
        RawRecord a{AppSource::StartMenu, "Alpha", "C:/Apps/al.exe", {}};
        RawRecord b{AppSource::Uninstall, "Alpha Reg", "c:/apps/al.exe", {}};
        b.publisher = " Alpha Corp ";
        b.version = "1.2.3";
        b.installDir = "C:/Apps";
        RawRecord c{AppSource::AppPaths, "alpha", "C:/Apps/al.exe", {}};
        c.publisher = "Someone Else"; // never overrides a value that is already set
        const QVector<ScannedApp> out = mergeRecords({a, b, c});
        QCOMPARE(out.size(), 1);
        QCOMPARE(out[0].name, QString("Alpha"));
        QCOMPARE(out[0].publisher, QString("Alpha Corp"));
        QCOMPARE(out[0].version, QString("1.2.3"));
        QCOMPARE(out[0].installDir, QString("C:/Apps"));
        QCOMPARE(out[0].sources, (1 << int(AppSource::StartMenu)) | (1 << int(AppSource::Uninstall)) | (1 << int(AppSource::AppPaths)));
    }

    // ---- synthetic fixtures: no real software, no vendor names that the code could special-case ----------

    void nameRankingIsGeneric()
    {
        // an exe-like name loses to a human-readable one from another source, whatever the vendor
        QCOMPARE(rankNames({{"contosostudio", 20}, {"Contoso Studio", 39}}, "C:/x/contosostudio.exe"), QString("Contoso Studio"));
        QCOMPARE(rankNames({{"Fabrikam Notes", 48}, {"fabrikamnotes.exe", 20}}, "C:/x/fabrikamnotes.exe"), QString("Fabrikam Notes"));
        // only file-name-like candidates: no name at all rather than a wrong one
        QVERIFY(rankNames({{"zz.exe", 20}}, "C:/x/zz.exe").isEmpty());
        // version/arch decoration is stripped from the winner
        QCOMPARE(stripVersionDecoration("Northwind Editor 12.4.1 (x64)"), QString("Northwind Editor"));
        QCOMPARE(stripVersionDecoration("7-Zip 23.01 (x64 edition)"), QString("7-Zip 23.01 (x64 edition)")); // not a pure suffix: untouched
        QCOMPARE(stripVersionDecoration("Windows 11 Helper"), QString("Windows 11 Helper"));
        QCOMPARE(stripVersionDecoration("Qt 6.12.0 (MinGW 64-bit)"), QString("Qt 6.12.0 (MinGW 64-bit)")); // brackets never left half-open
        QCOMPARE(stripVersionDecoration("Tailspin Racer x64"), QString("Tailspin Racer"));
        QCOMPARE(stripVersionDecoration("Wingtip Mail v3.2"), QString("Wingtip Mail"));
        QVERIFY(nameQuality("Proper Name") > nameQuality("proper_name.exe"));
        QVERIFY(nameQuality("{1E87508D-89C2-42F0-8A7E-645A0F50CA58}") < 0);
        // two sources agreeing beat one outlier of the same prior
        QCOMPARE(rankNames({{"Tailspin Toys Racer", 48}, {"Tailspin Toys Racer Pro", 48}, {"Tailspin Toys Racer", 50}}), QString("Tailspin Toys Racer"));
    }

    void registryValuesKeepArgumentsAndRejectUnresolvedVariables()
    {
        QString args;
        QCOMPARE(exeFromRegistryValue("\"C:\\Apps\\A\\a.exe\" --flag \"x y\"", &args), QString("C:/Apps/A/a.exe"));
        QCOMPARE(args, QString("--flag \"x y\""));
        QCOMPARE(exeFromRegistryValue("C:\\Program Files\\Vendor App\\v.exe /silent", &args), QString("C:/Program Files/Vendor App/v.exe"));
        QCOMPARE(args, QString("/silent"));
        QCOMPARE(exeFromRegistryValue("C:\\Apps\\a.exe,0", &args), QString("C:/Apps/a.exe"));
        QVERIFY(args.isEmpty()); // an icon index is not an argument
        qunsetenv("DOCKLY_TEST_UNDEFINED");
        QVERIFY(exeFromRegistryValue("%DOCKLY_TEST_UNDEFINED%\\a.exe").isEmpty()); // never a wrong half-path
        bool ok = true;
        expandEnvironment("%DOCKLY_TEST_UNDEFINED%\\x", &ok);
        QVERIFY(!ok);
        qputenv("DOCKLY_TEST_A", "%DOCKLY_TEST_B%");
        qputenv("DOCKLY_TEST_B", "C:\\Loop");
        QCOMPARE(expandEnvironment("%DOCKLY_TEST_A%", &ok), QString("%DOCKLY_TEST_B%")); // single pass, no recursion
        qunsetenv("DOCKLY_TEST_A");
        qunsetenv("DOCKLY_TEST_B");
    }

    void installersAreFilteredByNameAndLocation()
    {
        for (const char *n : {"C:/x/setup.exe", "C:/x/Setup_v2.exe", "C:/x/vc_redist.x64.exe", "C:/x/unins000.exe",
                              "C:/x/install.exe", "C:/x/foo-installer.exe", "C:/Windows/System32/msiexec.exe",
                              "C:/Windows/Installer/{AB}/icon.exe"})
            QVERIFY2(looksLikeInstallerExe(n), n);
        for (const char *n : {"C:/x/Studio.exe", "C:/x/settings.exe", "C:/x/installed-apps.exe", "C:/x/Notes.exe"})
            QVERIFY2(!looksLikeInstallerExe(n), n);
    }

    void mainExeNeverChosenBySizeAlone()
    {
        QTemporaryDir d;
        QVERIFY(d.isValid());
        auto make = [&](const QString &rel, int size) {
            QDir().mkpath(QFileInfo(d.filePath(rel)).absolutePath());
            QFile f(d.filePath(rel));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QByteArray(size, 'x'));
        };
        make("zzbig.exe", 200000);          // largest, but unrelated to the product
        make("setup.exe", 100000);
        make("Aurora Notes.exe", 10);       // small, but named like the product
        make("aurora-updater.exe", 5000);
        make("bin/helper.exe", 90000);
        QCOMPARE(QFileInfo(findMainExeInDir(d.path(), "Aurora Notes")).fileName(), QString("Aurora Notes.exe"));
        QCOMPARE(QFileInfo(findMainExeInDir(d.path(), "Aurora", "Aurora Corp")).fileName(), QString("Aurora Notes.exe")); // partial name beats updater
        QVERIFY(findMainExeInDir(d.path(), "Unrelated Product").isEmpty()); // big files never win without evidence
        QVERIFY(findMainExeInDir(d.path() + "/missing", "Aurora").isEmpty());
        // one level down is searched, top level preferred when equal
        make("tools/Zephyr.exe", 10);
        QCOMPARE(findMainExeInDir(d.path(), "Zephyr"), d.filePath("tools/Zephyr.exe"));
    }

    void mergeReportsRejectionReasons()
    {
        QVector<RawRecord> in;
        in.append({AppSource::StartMenu, "Uninstall Foo", "C:/Apps/foo.exe", {}});
        in.append({AppSource::StartMenu, "Foo", "C:/Apps/unins000.exe", {}});
        in.append({AppSource::AppPaths, "x", "C:/Apps/x.exe", [] { return QString(); }});
        in.append({AppSource::Uninstall, "Good Tool", "", {}});
        in.append({AppSource::StartMenu, "Fine Program", "C:/Apps/fine.exe", {}});
        QVector<Rejection> rej;
        const QVector<ScannedApp> out = mergeRecords(in, false, &rej);
        QCOMPARE(out.size(), 1);
        QCOMPARE(rej.size(), 4);
        QStringList reasons;
        for (const Rejection &r : rej) {
            QVERIFY(!r.reason.isEmpty());
            reasons << r.reason;
        }
        reasons.sort();
        QCOMPARE(reasons, QStringList({"no-launch-target", "noise-name", "noise-target", "unresolved-name"}));
    }

    void argumentsAndNonExeTargetsSurvive()
    {
        QVector<RawRecord> in;
        RawRecord a{AppSource::StartMenu, "Console Tool", "C:/Apps/console.exe", {}};
        RawRecord b{AppSource::StartMenu, "Console Tool Debug", "C:/Apps/console.exe", {}};
        a.args = "--profile work";
        b.args = "--debug";
        RawRecord c{AppSource::StartMenu, "Batch Runner", "C:/Apps/run all.bat", {}};
        in << a << b << c;
        const QVector<ScannedApp> out = mergeRecords(in);
        QCOMPARE(out.size(), 3); // same exe, different arguments = different programs; .bat is not dropped
        QCOMPARE(out[0].args, QString("--profile work"));
        QCOMPARE(out[1].args, QString("--debug"));
        QVERIFY(isLaunchableTarget("C:/Apps/run all.bat") && isLaunchableTarget("x.msc") && isLaunchableTarget("x.lnk"));
        QVERIFY(!isLaunchableTarget("C:/Docs/readme.txt") && !isLaunchableTarget("C:/Docs"));

        // the card keeps the arguments, and they take part in identity
        const QString t = m_realFile.fileName();
        QCOMPARE(core->addSoftware({QVariantMap{{"name", "Args One"}, {"target", t}, {"args", "--one"}}}), 1);
        QCOMPARE(core->addSoftware({QVariantMap{{"name", "Args Two"}, {"target", t}, {"args", "--two"}}}), 1);
        QCOMPARE(core->addSoftware({QVariantMap{{"name", "Args One again"}, {"target", t}, {"args", "--one"}}}), 0);
        bool found = false;
        for (const QString &id : core->queryIds(LH::ModeCategory, LH::Software, {}, {}))
            if (core->item(id).name == "Args One") {
                QCOMPARE(core->item(id).args, QString("--one"));
                found = true;
            }
        QVERIFY(found);
        for (const QString &id : core->queryIds(LH::ModeCategory, LH::Software, {}, {})) // leave no cards behind
            if (core->item(id).name.startsWith("Args "))
                core->removeItem(id);
    }

    void aumidIdentityIsCaseAndSeparatorStable()
    {
        QVector<RawRecord> in;
        in.append({AppSource::AppsFolder, "Stable App", "shell:AppsFolder\\Contoso.Stable_8abc!App", {}});
        in.append({AppSource::Packaged, "Stable App", "SHELL:appsfolder/contoso.stable_8abc!app", {}});
        const QVector<ScannedApp> out = mergeRecords(in);
        QCOMPARE(out.size(), 1);
        QCOMPARE(out[0].sources, (1 << int(AppSource::AppsFolder)) | (1 << int(AppSource::Packaged)));
        QCOMPARE(packagedAppId(out[0].target), QString("Contoso.Stable_8abc!App")); // first spelling is kept
    }

    // ---- duplicates and stale data ------------------------------------------------------------------------

    static QString touch(const QTemporaryDir &d, const QString &rel)
    {
        QDir().mkpath(QFileInfo(d.filePath(rel)).absolutePath());
        QFile f(d.filePath(rel));
        // Without a file the duplicate/stale checks below would test nothing, so stop the run loudly.
        if (!f.open(QIODevice::WriteOnly))
            qFatal("touch: cannot create %s: %s", qPrintable(f.fileName()), qPrintable(f.errorString()));
        f.write("x");
        return d.filePath(rel);
    }

    void crossSourceDuplicatesMerge()
    {
        QTemporaryDir d;
        QVERIFY(d.isValid());
        const QString exe = touch(d, "Contoso/Studio/studio.exe");
        const QString exe2 = touch(d, "Contoso/Studio/bin/studio64.exe");
        const QString other = touch(d, "Fabrikam/Studio/studio.exe"); // same name, separate install: must stay
        RawRecord shell{AppSource::AppsFolder, "Contoso Studio", "shell:AppsFolder\\Contoso.Studio", {}};
        RawRecord sm{AppSource::StartMenu, "Contoso Studio", exe, {}};
        RawRecord reg{AppSource::Uninstall, "Contoso Studio", exe2, {}};
        RawRecord paths{AppSource::AppPaths, "Contoso Studio", QString(exe).replace("/Contoso/", "/Contoso/./"), {}}; // other spelling
        RawRecord sep{AppSource::StartMenu, "Contoso Studio", other, {}};
        const QVector<ScannedApp> out = mergeRecords({shell, sm, reg, paths, sep});
        QCOMPARE(out.size(), 2);
        QVERIFY(isPackagedTarget(out[0].target)); // first (primary-source) record survives
        QCOMPARE(out[0].sources, (1 << int(AppSource::AppsFolder)) | (1 << int(AppSource::StartMenu))
                                     | (1 << int(AppSource::Uninstall)) | (1 << int(AppSource::AppPaths)));
        QCOMPARE(out[1].target, QDir::toNativeSeparators(other));
    }

    void registryEntryJoinsArgumentShortcutsButArgsStayDistinct()
    {
        QTemporaryDir d;
        const QString exe = touch(d, "Tool/tool.exe");
        RawRecord a{AppSource::StartMenu, "Tool Work", exe, {}};
        a.args = "--profile work";
        RawRecord b{AppSource::StartMenu, "Tool Debug", exe, {}};
        b.args = "--debug";
        RawRecord reg{AppSource::Uninstall, "Tool Work", exe, {}};
        const QVector<ScannedApp> out = mergeRecords({a, b, reg});
        QCOMPARE(out.size(), 2); // registry record merged, the two argument variants kept apart
        QVERIFY(out[0].sources & (1 << int(AppSource::Uninstall)));
        QCOMPARE(out[1].args, QString("--debug"));
        // a shortcut-backed AUMID pairs with its exe+arguments entry (same name, unique AUMID)
        RawRecord au{AppSource::AppsFolder, "Tool Shell", "shell:AppsFolder\\Vendor.Auto.{1}", {}};
        RawRecord ex{AppSource::StartMenu, "Tool Shell", exe, {}};
        ex.args = "/K setup.bat";
        QCOMPARE(mergeRecords({au, ex}).size(), 1);
        // two packaged apps sharing a name are never merged with an exe
        RawRecord p1{AppSource::AppsFolder, "Photos", "shell:AppsFolder\\A.Photos!App", {}};
        RawRecord p2{AppSource::AppsFolder, "Photos", "shell:AppsFolder\\B.Photos!App", {}};
        RawRecord e{AppSource::Uninstall, "Photos", touch(d, "Other/photos.exe"), {}};
        QCOMPARE(mergeRecords({p1, p2, e}).size(), 3);
    }

    void catalogRefreshReflectsCurrentState()
    {
        QTemporaryDir d;
        const QString v1 = touch(d, "App/app.exe");
        const QString gone = touch(d, "Gone/gone.exe");
        Database db;
        QVERIFY(db.open(d.filePath("data")) || (QDir().mkpath(d.filePath("data")) && db.open(d.filePath("data"))));
        auto scan = [&] {
            QVector<RawRecord> in;
            in.append({AppSource::StartMenu, "App Pro", v1, {}});
            in.append({AppSource::StartMenu, "Gone Tool", gone, {}});
            return mergeRecords(in);
        };
        QCOMPARE(db.replaceCatalog(scan()), 2);              // first scan
        QCOMPARE(db.replaceCatalog(scan()), 2);              // repeated scan: identical, no growth
        QVERIFY(QFile::remove(gone));                        // uninstall
        QCOMPARE(db.pruneCatalog([](const QString &t) { return QFileInfo::exists(t); }), 1); // startup prune
        QCOMPARE(db.catalogCount(), 1);
        QVector<RawRecord> in;                               // update: same program, new publisher/version, rescan
        RawRecord u{AppSource::StartMenu, "App Pro", v1, {}};
        u.version = "2.0";
        in.append(u);
        QCOMPARE(db.replaceCatalog(mergeRecords(in)), 1);
        const QVariantList rows = db.catalog({}, 10);
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows[0].toMap()["version"].toString(), QString("2.0"));
        QCOMPARE(rows[0].toMap()["name"].toString(), QString("App Pro"));
        db.close();
    }

    void scanFillsCatalogOnlyOnDemand()
    {
        QCOMPARE(core->catalogCount(), 0); // nothing is scanned at startup
        QSignalSpy spy(core, &AppCore::catalogChanged);
        core->refreshSoftware();
        QVERIFY(spy.wait(60000));
        QVERIFY(core->catalogCount() > 0);
        const QVariantList some = core->catalogSearch({}, 5);
        QVERIFY(some.size() > 0);
        for (const QVariant &v : some) { // schema v2 columns are returned and filled where the exe has version info
            const QVariantMap m = v.toMap();
            QVERIFY(m.contains("publisher") && m.contains("version") && m.contains("installDir") && m.contains("sources"));
            QVERIFY(m["sources"].toInt() != 0);
            QVERIFY(!m["installDir"].toString().isEmpty() || isPackagedTarget(m["target"].toString()));
        }
        // Store/MSIX apps (present on any Windows 10/11 install) come through the shell's Apps folder.
        int packaged = 0;
        for (const QVariant &v : core->catalogSearch({}, 5000)) {
            const QString target = v.toMap()["target"].toString();
            if (!isPackagedTarget(target))
                continue;
            if (packaged++ == 0) {
                QVERIFY2(packagedAppExists(target), qPrintable(target));
                QVERIFY2(!packagedAppIcon(target, 48).isNull(), qPrintable(target));
            }
        }
        qInfo() << "packaged apps in catalog:" << packaged;
        QVERIFY(packaged > 0);
        // ...and the scan never creates cards by itself.
        QCOMPARE(core->queryIds(LH::ModeCategory, LH::Software, {}, {}).size(), 0);
    }

    void catalogRefreshNeverTouchesUserCards()
    {
        QTemporaryDir d;
        const QString exe = touch(d, "Keep/keep.exe");
        QCOMPARE(core->addSoftware({QVariantMap{{"name", "My Keep Card"}, {"target", exe}}}), 1);
        const int before = core->queryIds(LH::ModeCategory, LH::Software, {}, {}).size();
        QVERIFY(QFile::remove(exe)); // the program disappears from disk
        core->refreshSoftware();
        QSignalSpy spy(core, &AppCore::catalogChanged);
        QVERIFY(spy.wait(60000));
        const QStringList ids = core->queryIds(LH::ModeCategory, LH::Software, {}, {});
        QCOMPARE(ids.size(), before); // cards survive catalog refresh and uninstall
        QString id;
        for (const QString &i : ids)
            if (core->item(i).name == "My Keep Card")
                id = i;
        QVERIFY(!id.isEmpty());
        core->removeItem(id);
    }

    // ---- real machine: runs after the scan above; asserts invariants, not a nonzero count ----------------

    void realMachineCoverageAndNaming()
    {
        const ScanReport &rep = core->lastScanReport();
        QVERIFY(rep.shellEntries > 0);
        QVERIFY(rep.apps.size() == core->catalogCount());

        // 1. every rejected entry says why
        QHash<QString, int> byReason;
        for (const Rejection &r : rep.rejected) {
            QVERIFY2(!r.reason.isEmpty(), qPrintable(r.name + " | " + r.launch));
            byReason[r.reason]++;
        }
        // 2. coverage of the shell's Apps folder (what Start shows): kept + rejected-with-reason + merged duplicates
        int shellRejected = 0;
        for (const Rejection &r : rep.rejected)
            if (r.source == AppSource::AppsFolder)
                ++shellRejected;
        const int unaccounted = rep.shellEntries - rep.shellEntriesKept - shellRejected;
        qInfo().noquote() << QStringLiteral("COVERAGE shell=%1 kept=%2 rejected=%3 unaccounted(dup/merged)=%4 catalog=%5")
                                 .arg(rep.shellEntries).arg(rep.shellEntriesKept).arg(shellRejected).arg(unaccounted).arg(rep.apps.size());
        QVERIFY2(unaccounted >= 0, "more outcomes than entries");
        QVERIFY2(rep.shellEntriesKept + shellRejected >= rep.shellEntries * 0.9, "over 10% of Apps-folder entries vanished without a reason");

        // 3. naming accuracy: names that still look like file names / GUIDs / versions
        int bad = 0;
        QStringList badNames;
        for (const ScannedApp &a : rep.apps) {
            const QString exe = isPackagedTarget(a.target) ? QString() : a.target;
            if (nameQuality(a.name, exe) <= -50 || a.name.endsWith(".exe", Qt::CaseInsensitive)) { // same bar rankNames uses for "unusable"
                ++bad;
                badNames << a.name + " <- " + a.target;
            }
        }
        const double badPct = rep.apps.isEmpty() ? 100.0 : 100.0 * bad / rep.apps.size();
        qInfo().noquote() << QStringLiteral("NAMING weak=%1 of %2 (%3%)").arg(bad).arg(rep.apps.size()).arg(badPct, 0, 'f', 1);
        for (const QString &n : badNames)
            qInfo().noquote() << "  weak name:" << n;
        QVERIFY2(badPct < 5.0, "too many catalog names still look like file names");

        // 4. no duplicate launch identities, no installer targets, targets resolvable
        QSet<QString> seen;
        int args = 0, nonExe = 0;
        for (const ScannedApp &a : rep.apps) {
            const QString key = Item::normalizedLaunch(a.target, a.args);
            QVERIFY2(!seen.contains(key), qPrintable(a.target));
            seen.insert(key);
            if (!a.args.isEmpty())
                ++args;
            if (!isPackagedTarget(a.target) && !a.target.endsWith(".exe", Qt::CaseInsensitive))
                ++nonExe;
            if (a.target.endsWith(".exe", Qt::CaseInsensitive))
                QVERIFY2(!looksLikeInstallerExe(a.target), qPrintable(a.target));
        }
        qInfo().noquote() << QStringLiteral("SHORTCUT args kept on %1 entries; non-exe launch targets: %2").arg(args).arg(nonExe);
        for (auto it = byReason.constBegin(); it != byReason.constEnd(); ++it)
            qInfo().noquote() << QStringLiteral("REJECTED %1: %2").arg(it.key()).arg(it.value());
        QVERIFY(QFile::exists(m_dir.path() + "/scan-report.txt"));
        if (const QByteArray dump = qgetenv("DOCKLY_SCAN_DUMP"); !dump.isEmpty()) { // manual review of the real catalog
            QFile out(QString::fromLocal8Bit(dump));
            if (out.open(QIODevice::WriteOnly | QIODevice::Text)) {
                for (const ScannedApp &a : rep.apps)
                    out.write((QStringLiteral("%1 | %2 | args=%3 | src=%4").arg(a.name, a.target, a.args).arg(a.sources) + QLatin1Char('\n')).toUtf8());
                out.write("\n");
                out.write(rep.toText().toUtf8());
            }
        }
    }

    void catalogIsHiddenUntilPicked()
    {
        QVERIFY(core->catalogSearch({}, 3).size() > 0);

        const int before = core->queryIds(LH::ModeCategory, LH::Software, {}, {}).size();
        const int added = core->addSoftware({QVariantMap{{"name", "Fake App"}, {"target", m_realFile.fileName()}}});
        QCOMPARE(added, 1);
        QCOMPARE(core->queryIds(LH::ModeCategory, LH::Software, {}, {}).size(), before + 1);
        // Adding the same program twice does not duplicate the card.
        QCOMPARE(core->addSoftware({QVariantMap{{"name", "Fake App"}, {"target", m_realFile.fileName()}}}), 0);
    }

    void customIconReplacesOriginalOnlyWhenSet()
    {
        const QString id = core->addItem(LH::Web, "iconed", "https://iconed.example");
        const QPixmap original = core->pixmapFor(id, 64);
        QImage red(32, 32, QImage::Format_RGB32);
        red.fill(Qt::red);
        const QString png = m_dir.path() + "/own.bmp";
        QVERIFY(red.save(png));
        QVERIFY(core->setItemIcon(id, png));
        QCOMPARE(core->pixmapFor(id, 64).toImage().pixel(32, 32), QColor(Qt::red).rgb());
        QCOMPARE(core->pixmapOriginal(id, 64).toImage(), original.toImage()); // original stays reachable
        QVERIFY(!core->setItemIcon(id, m_dir.path() + "/missing.png"));
        core->clearItemIcon(id);
        QCOMPARE(core->pixmapFor(id, 64).toImage(), original.toImage());
        QVERIFY(core->imageFilter().contains("*.png"));
    }

    void backupRestoreRoundTrip()
    {
        core->settings()->set("theme", "light");
        core->settings()->set("maxRecent", 5);
        const QString id = core->addItem(LH::Web, "keep", "https://keep.me");
        const QString path = m_dir.path() + "/backup.json";
        QVERIFY(core->backupTo(path));

        core->removeItem(id);
        core->resetSettings();
        QCOMPARE(core->settings()->text("theme"), QString("dark"));

        QVERIFY(core->restoreFrom(path));
        QVERIFY(core->exists(id));
        QCOMPARE(core->settings()->text("theme"), QString("light"));
        QCOMPARE(core->settings()->integer("maxRecent"), 5);

        QFile bad(m_dir.path() + "/bad.json");
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write("{\"hello\":1}");
        bad.close();
        QVERIFY(!core->restoreFrom(bad.fileName()));
        QVERIFY(core->exists(id)); // a bad file leaves data untouched
    }

    void droppedFilesGoToTheRightHub()
    {
        const QString d = m_dir.path();
        auto touch = [&](const QString &name) {
            QFile f(d + "/" + name);
            if (f.open(QIODevice::WriteOnly))
                f.write("x");
            f.close(); // flush before the path is handed to addDropped
            return QUrl::fromLocalFile(f.fileName()).toString();
        };
        const QStringList drop = {touch("tool.exe"), touch("photo.png"), touch("notes.txt"),
                                  "https://dropped.example/page", d + "/does-not-exist.pdf"};
        QCOMPARE(core->addDropped(drop), 4); // the missing file is skipped
        QCOMPARE(core->addDropped(drop), 0); // dropping the same things again adds nothing new

        auto has = [&](int cat, const QString &needle) {
            return !core->queryIds(LH::ModeCategory, cat, needle, {}).isEmpty();
        };
        QVERIFY(has(LH::Software, "tool.exe"));
        QVERIFY(has(LH::Entertainment, "photo.png"));
        QVERIFY(has(LH::Document, "notes.txt"));
        QVERIFY(has(LH::Web, "dropped.example"));
    }

    void membersCanBeReordered()
    {
        const QString col = core->createCollection("Order");
        QStringList ids;
        for (const QString &n : {"a1", "a2", "a3"})
            ids << core->addItem(LH::Web, n, "https://" + n + ".order.example");
        core->addToCollection(col, ids);
        ItemModel m;
        m.setMode(LH::ModeMembers);
        m.setCollectionId(col);
        QCOMPARE(m.idAt(0), ids[0]);

        core->moveMember(col, ids[2], 0); // last -> first
        QCOMPARE(m.idAt(0), ids[2]);
        QCOMPARE(m.idAt(1), ids[0]);
        QCOMPARE(m.idAt(2), ids[1]);
        core->moveMember(col, ids[2], 99); // clamped to the end
        QCOMPARE(m.idAt(2), ids[2]);
    }

    void quickSearchRanksPrefixFirstAndFavouritesWin()
    {
        const QString contains = core->addItem(LH::Web, "myzqpad notes", "https://zq1.example");
        const QString exact = core->addItem(LH::Web, "zqpad", "https://zq2.example");
        const QString word = core->addItem(LH::Web, "the zqpad tool", "https://zq3.example");
        const QString fav = core->addItem(LH::Web, "zqpad pro", "https://zq4.example");
        const QString plain = core->addItem(LH::Web, "zqpad lite", "https://zq5.example");
        core->setFavorite(fav, true);

        const QVariantList hits = core->quickSearch("zqpad", 10);
        QCOMPARE(hits.size(), 5);
        QCOMPARE(hits[0].toMap()["id"].toString(), exact);    // exact name first
        QCOMPARE(hits[1].toMap()["id"].toString(), fav);      // among prefix matches the favourite comes first ...
        QCOMPARE(hits[2].toMap()["id"].toString(), plain);    // ... then the rest
        QCOMPARE(hits[3].toMap()["id"].toString(), word);     // word prefix before plain "contains"
        QCOMPARE(hits[4].toMap()["id"].toString(), contains);
        QCOMPARE(core->quickSearch("zqpad", 2).size(), 2);    // limit
        QVERIFY(core->quickSearch("no-such-thing-xyz", 5).isEmpty());
        QVERIFY(core->quickSearch({}, 50).toList().size() >= 1); // empty query lists favourites
    }

    void hashListsFiltersNotItems()
    {
        const QString t = core->addItem(LH::Web, "taggedsite", "https://tagged.example");
        core->setItemTags(t, "#Work, client_a  work");
        QCOMPARE(core->item(t).tags, QStringList({"client-a", "work"})); // lower-case, deduped, sorted

        // a bare "#" offers the categories (and tags), never the items themselves
        const QVariantList all = core->quickSearch("#", 50);
        QVERIFY(all.size() >= 7);
        for (const QVariant &v : all)
            QVERIFY(v.toMap()["filter"].toBool());
        QCOMPARE(all[0].toMap()["token"].toString(), QString("#software "));
        QVERIFY(core->quickSearch("#we", 50).size() >= 1);
        QCOMPARE(core->quickSearch("#we", 50)[0].toMap()["token"].toString(), QString("#web "));
        bool sawTag = false;
        for (const QVariant &v : core->quickSearch("#wor", 50))
            sawTag = sawTag || v.toMap()["token"].toString() == "#work ";
        QVERIFY(sawTag);

        // after the space the filter lists items
        const QVariantList web = core->quickSearch("#web ", 200);
        QVERIFY(!web.isEmpty());
        for (const QVariant &v : web)
            QVERIFY(!v.toMap()["filter"].toBool());
        const QVariantList byTag = core->quickSearch("#work ", 200);
        QCOMPARE(byTag.size(), 1);
        QCOMPARE(byTag[0].toMap()["id"].toString(), t);
        QCOMPARE(core->quickSearch("#work tagged", 10).size(), 1);
        QVERIFY(core->quickSearch("#work nothing-like-this", 10).isEmpty());
        QVERIFY(core->quickSearch("#nosuchfilter x", 10).isEmpty());

        // the model filter, the tag list and the backup keep tags
        ItemModel m;
        m.setTag("client-a");
        QCOMPARE(m.count(), 1);
        QVERIFY(core->tagList().toList().size() >= 2);
        QCOMPARE(core->tagList(LH::Document).toList().size(), 0);
        const QString backup = m_dir.path() + "/tags-backup.json";
        QVERIFY(core->backupTo(backup));
        core->setItemTags(t, "");
        QVERIFY(core->item(t).tags.isEmpty());
        QVERIFY(core->restoreFrom(backup));
        QCOMPARE(core->item(t).tags, QStringList({"client-a", "work"}));
    }

    void runningAppsTracksTheTestProcess()
    {
#ifdef Q_OS_WIN
        // this test program owns no window, so it must not be reported - and scanning must be safe
        RunningApps r;
        r.setTargets({{"x", QCoreApplication::applicationFilePath()}});
        r.setEnabled(true);
        r.refresh();
        QVERIFY(!r.isRunning("x"));
        QVERIFY(!r.focus("x"));
        r.setEnabled(false);
        QVERIFY(!r.isRunning("x"));
#endif
    }

    void droppedOnCollectionLandsInIt()
    {
        const QString col = core->createCollection("Drop target");
        const QString f = m_dir.path() + "/dropped-in.txt";
        QFile file(f);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("x");
        file.close();
        const QStringList drop = {QUrl::fromLocalFile(f).toString(), "https://into-collection.example", m_dir.path() + "/nope.bin"};
        QCOMPARE(core->addDroppedTo(col, drop), 2); // the missing path is skipped
        QCOMPARE(core->addDroppedTo(col, drop), 2); // already-known items are still (re)filed, no duplicates
        QCOMPARE(core->queryIds(LH::ModeMembers, LH::AllCategories, {}, col).size(), 2);
        QCOMPARE(core->addDroppedTo(m_realFile.fileName(), drop), 0); // not a collection
    }

    void workspaceLaunchSkipsMissingItems()
    {
        // (nothing launchable here on purpose: a test must not open real programs or browser tabs)
        core->settings()->set("workspaceDelay", 400);
        const QString col = core->createCollection("Workspace");
        const QString bad = core->addItem(LH::Web, "ws bad", "https://");
        const QString gone = core->addItem(LH::Document, "ws gone", m_dir.path() + "/ws-missing.pdf");
        core->addToCollection(col, {bad, gone});
        QSignalSpy msg(core, &AppCore::message);
        QCOMPARE(core->launchAll(col), 0); // nothing that can open is queued
        QVERIFY(!msg.isEmpty());
        QVERIFY(msg.last().at(0).toString().contains("2 couldn't be opened"));
        QCOMPARE(core->launchAll("not-a-collection"), 0);
    }

    void quickActionsOnlyApplyToPrograms()
    {
        const QString web = core->addItem(LH::Web, "qa web", "https://qa.example");
        QVERIFY(!core->launchAsAdmin(web));
        QVERIFY(!core->launchWithArgs(web, "--x"));
        core->copyPath(web);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("https://qa.example"));
    }

    void backgroundGuardSwitchDefaultsOnAndSurvivesBackup()
    {
        const QString id = core->addItem(LH::Software, "guard test", m_realFile.fileName());
        QVERIFY(!id.isEmpty());
        QVERIFY(core->item(id).guard); // new cards start with the guard on
        QCOMPARE(core->itemInfo(id).value("guardState").toString(), QString("notEnforced")); // never claims protection yet

        core->setGuard(id, false);
        QVERIFY(!core->item(id).guard);
        QCOMPARE(core->itemInfo(id).value("guardState").toString(), QString("off"));

        const QString path = m_dir.path() + "/guard-backup.json";
        QVERIFY(core->backupTo(path));
        core->setGuard(id, true);
        QVERIFY(core->restoreFrom(path));
        QVERIFY(!core->item(id).guard); // the saved off state is restored
        core->setGuard(id, true);

        core->settings()->set("guardEnabled", false); // master switch overrides the card
        QCOMPARE(core->itemInfo(id).value("guardState").toString(), QString("off"));
        core->settings()->set("guardEnabled", true);

        // older backups carry no guard key: on; only program cards have the switch
        QVERIFY(Item::fromJson(QJsonObject{{"id", "old"}}).guard);
        const QString web = core->addItem(LH::Web, "guard web", "https://guard.example");
        core->setGuard(web, false);
        QVERIFY(core->item(web).guard);
        QCOMPARE(core->itemInfo(web).value("guardState").toString(), QString("none"));
    }

    // Real migration path: a library.db made by the previous schema (no guard column) is opened by Database::open.
    void guardColumnMigrationKeepsExistingData()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString conn = "guard_migration_old_schema";
        {
            QSqlDatabase old = QSqlDatabase::addDatabase("QSQLITE", conn);
            old.setDatabaseName(dir.path() + "/library.db");
            QVERIFY(old.open());
            QSqlQuery q(old);
            QVERIFY(q.exec("CREATE TABLE items (id TEXT PRIMARY KEY, category INTEGER NOT NULL, name TEXT NOT NULL,"
                           " target TEXT NOT NULL DEFAULT '', norm TEXT NOT NULL DEFAULT '', favorite INTEGER NOT NULL DEFAULT 0,"
                           " last_opened TEXT, status INTEGER NOT NULL DEFAULT 0,"
                           " icon TEXT NOT NULL DEFAULT '', tags TEXT NOT NULL DEFAULT '', args TEXT NOT NULL DEFAULT '')"));
            QVERIFY(q.exec("CREATE TABLE members (collection_id TEXT NOT NULL REFERENCES items(id) ON DELETE CASCADE,"
                           " item_id TEXT NOT NULL REFERENCES items(id) ON DELETE CASCADE,"
                           " pos INTEGER NOT NULL, PRIMARY KEY(collection_id, item_id))"));
            QVERIFY(q.exec("INSERT INTO items(id,category,name,target,norm,favorite,tags,args) VALUES"
                           "('sw1',0,'Old Program','C:/Apps/old.exe','c:/apps/old.exe',1,'work,tools','--fast'),"
                           "('sw2',0,'Second Program','C:/Apps/two.exe','c:/apps/two.exe',0,'',''),"
                           "('web1',3,'Old Site','https://old.example','https://old.example',0,'',''),"
                           "('doc1',1,'Old Doc','C:/Docs/a.pdf','c:/docs/a.pdf',0,'',''),"
                           "('col1',4,'Old Collection','','',0,'','')"));
            QVERIFY(q.exec("INSERT INTO members(collection_id,item_id,pos) VALUES ('col1','sw1',0),('col1','web1',1)"));
            QVERIFY(!q.exec("SELECT guard FROM items")); // really the old schema
        }
        QSqlDatabase::removeDatabase(conn);

        auto verifyData = [](Database &db) {
            QCOMPARE(db.itemCount(), 5);
            Item a;
            QVERIFY(db.getItem("sw1", a));
            QCOMPARE(a.name, QString("Old Program"));
            QCOMPARE(a.target, QString("C:/Apps/old.exe"));
            QCOMPARE(a.args, QString("--fast"));
            QVERIFY(a.favorite);
            QCOMPARE(a.tags, QStringList({"tools", "work"})); // tags are read back sorted
            Item w;
            QVERIFY(db.getItem("web1", w));
            QCOMPARE(w.name, QString("Old Site"));
            QCOMPARE(w.target, QString("https://old.example"));
            QCOMPARE(db.members("col1"), QStringList({"sw1", "web1"}));
        };

        {
            Database db;
            QVERIFY(db.open(dir.path())); // runs the real migration
            QVERIFY(!db.libraryIsNew());
            Item sw1, sw2;
            QVERIFY(db.getItem("sw1", sw1));
            QVERIFY(db.getItem("sw2", sw2));
            QVERIFY(sw1.guard); // existing Software cards get guard = 1
            QVERIFY(sw2.guard);
            verifyData(db);

            // a card the user switches off must keep that choice
            db.setGuard("sw2", false);
            // new rows after migration also work
            Item added;
            added.id = "new1";
            added.category = LH::Software;
            added.name = "New Program";
            added.target = "C:/Apps/new.exe";
            QVERIFY(db.insertItem(added));
            Item got;
            QVERIFY(db.getItem("new1", got));
            QVERIFY(got.guard);
        }
        // repeated migration: reopen twice; nothing fails, nothing is reset or corrupted
        for (int round = 0; round < 2; ++round) {
            Database db;
            QVERIFY(db.open(dir.path()));
            QCOMPARE(db.itemCount(), 6);
            Item sw1, sw2;
            QVERIFY(db.getItem("sw1", sw1));
            QVERIFY(db.getItem("sw2", sw2));
            QVERIFY(sw1.guard);
            QVERIFY(!sw2.guard);
            Item a;
            QVERIFY(db.getItem("sw1", a));
            QCOMPARE(a.args, QString("--fast"));
            QCOMPARE(db.members("col1"), QStringList({"sw1", "web1"}));
        }
        {
            const QString c2 = "guard_migration_check";
            {
                QSqlDatabase chk = QSqlDatabase::addDatabase("QSQLITE", c2);
                chk.setDatabaseName(dir.path() + "/library.db");
                QVERIFY(chk.open());
                QSqlQuery q(chk);
                QVERIFY(q.exec("PRAGMA integrity_check") && q.next());
                QCOMPARE(q.value(0).toString(), QString("ok"));
                QVERIFY(q.exec("SELECT COUNT(*) FROM pragma_table_info('items') WHERE name='guard'") && q.next());
                QCOMPARE(q.value(0).toInt(), 1); // the column was added exactly once
            }
            QSqlDatabase::removeDatabase(c2);
        }
    }

    void guardMasterSwitchPersists()
    {
        QCOMPARE(AppSettings::defaults().value("guardEnabled").toBool(), true); // fresh installation
        QCOMPARE(AppSettings::defaults().value("guardEnforce").toBool(), false);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + "/settings.json";

        AppSettings fresh;
        QVERIFY(fresh.boolean("guardEnabled"));
        QVERIFY(!AppSettings().load(path)); // nothing saved yet: a fresh install keeps the default

        for (bool value : {false, true, false}) {
            AppSettings a;
            a.set("guardEnabled", value);
            QVERIFY(a.save(path));
            AppSettings b; // a new object, as after a restart
            QVERIFY(b.load(path));
            QCOMPARE(b.boolean("guardEnabled"), value);
        }
        // a settings file from before the switch existed falls back to the default (on)
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("{\"theme\":\"light\"}");
        f.close();
        AppSettings old;
        QVERIFY(old.load(path));
        QVERIFY(old.boolean("guardEnabled"));
    }

    void guardCardStatesAreIndependentOfMasterAndBackedUp()
    {
        QFile one(m_dir.path() + "/indep-on.exe"), two(m_dir.path() + "/indep-off.exe");
        QVERIFY(one.open(QIODevice::WriteOnly) && two.open(QIODevice::WriteOnly));
        one.close();
        two.close();
        const QString on = core->addItem(LH::Software, "guard indep on", one.fileName());
        const QString off = core->addItem(LH::Software, "guard indep off", two.fileName());
        QVERIFY(!on.isEmpty());
        QVERIFY(!off.isEmpty());
        QVERIFY(on != off);
        QVERIFY(core->item(on).guard);
        core->setGuard(off, false);

        core->settings()->set("guardEnabled", false); // master switch must not rewrite the cards
        QVERIFY(core->item(on).guard);
        QVERIFY(!core->item(off).guard);
        core->settings()->set("guardEnabled", true);
        QVERIFY(core->item(on).guard);
        QVERIFY(!core->item(off).guard);

        const QString path = m_dir.path() + "/guard-indep-backup.json";
        QVERIFY(core->backupTo(path));
        core->setGuard(on, false);
        core->setGuard(off, true);
        QVERIFY(core->restoreFrom(path));
        QVERIFY(core->item(on).guard);
        QVERIFY(!core->item(off).guard);

        // only Software cards have a switch: a Document stays on and reports no guard state
        const QString doc = core->addItem(LH::Document, "guard doc", m_realFile.fileName());
        core->setGuard(doc, false);
        QVERIFY(core->item(doc).guard);
        QCOMPARE(core->itemInfo(doc).value("guardState").toString(), QString("none"));
    }

    void colourThemesRetintTheSkin()
    {
        auto *s = core->settings();
        s->set("theme", "dark");
        s->set("accent", "");
        s->set("palette", "default");
        const QColor base = core->theme()->bg();
        s->set("palette", "forest");
        QVERIFY(core->theme()->bg() != base);
        QCOMPARE(core->theme()->accent(), QColor("#2fbf71"));
        s->set("accent", "#123456"); // a custom accent still wins over the theme's
        QCOMPARE(core->theme()->accent(), QColor("#123456"));
        s->set("accent", "");
        s->set("palette", "no-such-theme"); // unknown key behaves like "default"
        QCOMPARE(core->theme()->bg(), base);
        s->set("palette", "default");
        QCOMPARE(core->theme()->palettes().size(), 7);
    }

    void iconPackAndLetterTile()
    {
        for (const QString &name : IconPack::names()) {
            const QPixmap pm = IconPack::pixmap(name, 48, Qt::white);
            QVERIFY2(!pm.isNull(), qPrintable(name));
            const QImage img = pm.toImage();
            bool drawn = false;
            for (int y = 0; y < img.height() && !drawn; ++y)
                for (int x = 0; x < img.width(); ++x)
                    if (qAlpha(img.pixel(x, y)) > 0) { drawn = true; break; }
            QVERIFY2(drawn, qPrintable(name + " renders nothing"));
        }
        // A web card without a fetched icon gets a letter tile (never the old globe).
        const QString id = core->addItem(LH::Web, "Zebra", "https://zebra.invalid");
        const QPixmap tile = core->pixmapFor(id, 64);
        QVERIFY(!tile.isNull());
        QCOMPARE(tile.size(), QSize(64, 64));
    }

    void searchIsEscaped()
    {
        core->addItem(LH::Web, "100% legit", "https://pct.example");
        ItemModel m;
        m.setSearch("100%");
        QCOMPARE(m.count(), 1);
        m.setSearch("e_a");
        QCOMPARE(m.count(), 0); // '_' is literal, not a wildcard
    }

    // ---- audit regressions --------------------------------------------------------------

    void removingACardNeverDeletesForeignFiles()
    {
        QTemporaryDir outside;
        const QString precious = outside.filePath("precious.png");
        QFile p(precious);
        QVERIFY(p.open(QIODevice::WriteOnly));
        p.write("keep me");
        p.close();
        const QString backup = outside.filePath("hostile.json");
        QFile b(backup);
        QVERIFY(b.open(QIODevice::WriteOnly));
        b.write(QJsonDocument(QJsonObject{{"app", "Dockly"}, {"data", QJsonObject{{"items", QJsonArray{
                    QJsonObject{{"id", "evil1"}, {"category", "web"}, {"name", "x"}, {"target", "https://x.example"},
                                {"icon", precious}},
                    QJsonObject{{"id", "../../escape"}, {"category", "web"}, {"name", "y"},
                                {"target", "https://y.example"}}}}}}}).toJson());
        b.close();
        QVERIFY(core->restoreFrom(backup));
        QVERIFY(core->item("../../escape").id.isEmpty());
        QCOMPARE(core->item("evil1").name, QStringLiteral("x"));
        core->clearItemIcon("evil1");
        QVERIFY(QFile::exists(precious));
        core->removeItem("evil1");
        QVERIFY(QFile::exists(precious));
    }

    void restoreRefusesEmptyDataAndKeepsLaunchSettings()
    {
        const QString id = core->addItem(LH::Web, "Keep", "https://keep.example/restore");
        QVERIFY(!id.isEmpty());
        QTemporaryDir d;
        auto write = [&](const char *name, const QJsonObject &o) {
            QFile f(d.filePath(name));
            if (f.open(QIODevice::WriteOnly))
                f.write(QJsonDocument(o).toJson());
            return d.filePath(name);
        };
        QVERIFY(!core->restoreFrom(write("empty.json", {{"app", "Dockly"}, {"data", QJsonObject{}}})));
        QCOMPARE(core->item(id).name, QStringLiteral("Keep"));
        const QString browser = core->settings()->text("defaultBrowser");
        QVERIFY(core->restoreFrom(write("settings.json", {{"app", "Dockly"},
            {"settings", QJsonObject{{"defaultBrowser", "C:/evil.exe"}, {"bridgeEnabled", true},
                                     {"startupWorkspace", "evil"}, {"cardSize", "large"}}},
            {"data", QJsonObject{{"items", QJsonArray{}}}}})));
        QCOMPARE(core->settings()->text("defaultBrowser"), browser);
        QCOMPARE(core->settings()->text("startupWorkspace"), QString());
        QCOMPARE(core->settings()->text("cardSize"), QStringLiteral("large"));
        const QStringList safety = QDir(core->dataFolder() + "/backups").entryList({"before-restore-*.json"});
        QVERIFY(!safety.isEmpty());
        core->settings()->set("cardSize", "medium");
    }

    void damagedFilesAreKeptAndSettingsStayInRange()
    {
        QTemporaryDir d;
        auto put = [&](const char *name, const QByteArray &data) {
            QFile f(d.filePath(name));
            return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
        };
        auto get = [&](const char *name) {
            QFile f(d.filePath(name));
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };

        QVERIFY(put("settings.json", "{\"cardSize\": \"lar"));
        AppSettings s;
        QVERIFY(!s.load(d.filePath("settings.json")));
        QCOMPARE(get("settings.json.bad"), QByteArray("{\"cardSize\": \"lar"));
        s.set("memoryIdleTrim", 3000000);
        QCOMPARE(s.integer("memoryIdleTrim"), 86400);
        s.set("maxRecent", -5);
        QCOMPARE(s.integer("maxRecent"), 0);
        s.fromJson({{"bridgePort", 700000}});
        QCOMPARE(s.integer("bridgePort"), 65535);

        QVERIFY(put("sites.json", "{\"sites\": [ {\"id\": \"mine\""));
        Sites sites(core);
        sites.load(d.path());
        QCOMPARE(get("sites.json.bad"), QByteArray("{\"sites\": [ {\"id\": \"mine\""));
        QVERIFY(QJsonDocument::fromJson(get("sites.json")).object().contains("sites"));

        const QByteArray junk(4096, 'x');
        QVERIFY(put("library.db", junk));
        {
            Database db;
            QVERIFY(!db.open(d.path()));
            QVERIFY(!db.isOpen());
        }
        QCOMPARE(get("library.db"), junk); // left exactly as it was
    }

    void linksKeepTheirCaseAndNetworkPathsAreRecognised()
    {
        QCOMPARE(Item::normalizedTarget("HTTPS://YouTube.com/watch?v=AbC"), QStringLiteral("https://youtube.com/watch?v=AbC"));
        QCOMPARE(Item::normalizedTarget("C:\\Apps\\Tool.EXE"), QDir::cleanPath("C:\\Apps\\Tool.EXE").toLower());
        const QString a = core->addItem(LH::Web, "A", "https://case.example/v/AbC");
        const QString b = core->addItem(LH::Web, "B", "https://case.example/v/abc");
        QVERIFY(!a.isEmpty() && a != b);
        QCOMPARE(core->addItem(LH::Web, "C", "https://CASE.example/v/abc"), b);

        QVERIFY(AppCore::isNetworkTarget("\\\\server\\share\\a.exe"));
        QVERIFY(!AppCore::isNetworkTarget("C:\\Windows\\notepad.exe"));
        QElapsedTimer t; // an unreachable host: adding it must not wait for Windows to give up
        t.start();
        const QString far = core->addItem(LH::Software, {}, "\\\\10.255.255.1\\share\\tool.exe");
        QVERIFY(!far.isEmpty());
        QVERIFY(!core->pixmapFor(far, 32).isNull());
        QVERIFY2(t.elapsed() < 2000, qPrintable(QString::number(t.elapsed())));
        core->removeItem(a);
        core->removeItem(b);
        core->removeItem(far);
    }

    void olderLinkKeysAreRebuiltOnce()
    {
        QTemporaryDir d;
        const QString url = "https://upgrade.example/Path/AbC";
        {
            Database db;
            QVERIFY(db.open(d.path()));
            Item it;
            it.id = "old1";
            it.category = LH::Web;
            it.name = "old";
            it.target = url;
            QVERIFY(db.insertItem(it));
        }
        {   // the way an earlier Dockly left it: the whole key lowercased, no version mark
            QSqlDatabase raw = QSqlDatabase::addDatabase("QSQLITE", "upgrade-test");
            raw.setDatabaseName(d.filePath("library.db"));
            QVERIFY(raw.open());
            QSqlQuery q(raw);
            QVERIFY(q.exec("UPDATE items SET norm=lower(target)"));
            QVERIFY(q.exec("PRAGMA user_version=0"));
        }
        QSqlDatabase::removeDatabase("upgrade-test");
        Database db;
        QVERIFY(db.open(d.path()));
        QCOMPARE(db.findByNorm(LH::Web, Item::normalizedTarget(url)), QStringLiteral("old1"));
    }

    void aUsersCollectionStaysVisibleAndBackupsCarryPictures()
    {
        const QString link = core->addItem(LH::Web, "Repo", "https://github.com/keepme/repo");
        const QString mine = core->createCollection("My reading list");
        core->addToCollection(mine, {link});
        QVERIFY(core->queryIds(LH::ModeCategory, LH::Collection, {}, {}).contains(mine));
        const QString managed = core->createSiteGroup("managed-group");
        core->addToCollection(managed, {link});
        QVERIFY(!core->queryIds(LH::ModeCategory, LH::Collection, {}, {}).contains(managed));

        QTemporaryDir d;
        QImage img(16, 16, QImage::Format_RGB32);
        img.fill(Qt::red);
        QVERIFY(img.save(d.filePath("pic.png")));
        QVERIFY(core->setItemIcon(link, d.filePath("pic.png")));
        const QString backup = d.filePath("b.json");
        QVERIFY(core->backupTo(backup));
        core->clearItemIcon(link); // deletes the stored picture
        QVERIFY(core->restoreFrom(backup));
        const QString icon = core->item(link).icon;
        QVERIFY(!icon.isEmpty() && QFile::exists(icon));
        QCOMPARE(QImage(icon).pixelColor(0, 0), QColor(Qt::red));
        QVERIFY(core->queryIds(LH::ModeCategory, LH::Collection, {}, {}).contains(mine));
        QVERIFY(core->restoreWarnings(backup).isEmpty() || !core->restoreWarnings(backup).first().isEmpty());
        core->removeItem(link);
        core->removeItem(mine);
        core->removeItem(managed);
    }

    // ---- connectors -------------------------------------------------------------------

    QByteArray httpRequest(int port, const QByteArray &method, const QByteArray &path, const QByteArray &token,
                           const QByteArray &body = {}, const QByteArray &host = "127.0.0.1")
    {
        QTcpSocket sock;
        sock.connectToHost("127.0.0.1", quint16(port));
        for (int i = 0; i < 300 && sock.state() != QAbstractSocket::ConnectedState; ++i)
            QTest::qWait(10);
        QByteArray req = method + " " + path + " HTTP/1.1\r\nHost: " + host + "\r\n";
        if (!token.isEmpty())
            req += "Authorization: Bearer " + token + "\r\n";
        req += "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body;
        sock.write(req);
        QByteArray out;
        for (int i = 0; i < 300 && sock.state() != QAbstractSocket::UnconnectedState; ++i) {
            QTest::qWait(10);
            out += sock.readAll();
        }
        return out + sock.readAll();
    }

    void bridgeOnlyAcceptsPairedHttpLinks()
    {
        Connectors *cn = core->connectors();
        cn->setBridgeEnabled(true);
        QVERIFY(cn->bridgeRunning());
        const QString code = cn->pairingCode();
        const int port = cn->bridgePort();
        QCOMPARE(code.section('.', 0, 0).toInt(), port);
        const QByteArray token = code.section('.', 1).toUtf8();
        QVERIFY(token.size() >= 24);

        QVERIFY(httpRequest(port, "GET", "/ping", {}).contains("401"));
        QVERIFY(httpRequest(port, "GET", "/ping", "wrong").contains("401"));
        QVERIFY(httpRequest(port, "GET", "/ping", token, {}, "evil.example").contains("403"));
        QVERIFY(httpRequest(port, "GET", "/ping", token).contains("\"ok\":true"));
        QVERIFY(httpRequest(port, "GET", "/ping", token, {}, "127.0.0.1.evil.example").contains("403"));
        const QByteArray nonce = "00112233445566778899aabbccddeeff";
        const QByteArray proof = QMessageAuthenticationCode::hash(nonce + ':' + QByteArray::number(port), token,
                                                                  QCryptographicHash::Sha256).toHex();
        const QByteArray hello = httpRequest(port, "GET", "/hello?nonce=" + nonce, {});
        QVERIFY(hello.contains(proof));
        QVERIFY(!hello.contains(token));
        QVERIFY(httpRequest(port, "GET", "/hello?nonce=xyz", {}).contains("400"));
        QVERIFY(httpRequest(port, "GET", "/ping", token, {}, "localhost:" + QByteArray::number(port)).contains("\"ok\":true"));
        {   // a client that never finishes its request, beyond the cap, is refused
            QList<QTcpSocket *> idle;
            for (int i = 0; i < 40; ++i) {
                auto *s = new QTcpSocket;
                s->connectToHost("127.0.0.1", quint16(port));
                idle << s;
            }
            QTRY_VERIFY_WITH_TIMEOUT(std::count_if(idle.cbegin(), idle.cend(), [](QTcpSocket *s) {
                return s->state() == QAbstractSocket::UnconnectedState; }) >= 8, 5000);
            qDeleteAll(idle);
            QTest::qWait(200);
        }

        const QByteArray goodBody = "{\"url\":\"https://bridge.example/page\",\"title\":\"Bridge Page\"}";
        const QByteArray jsBody = "{\"url\":\"javascript:alert(1)\"}";
        const QByteArray fileBody = "{\"url\":\"file:///c:/secret\"}";
        const QByteArray reply = httpRequest(port, "POST", "/add", token, goodBody);
        QVERIFY(reply.contains("\"added\":1"));
        QCOMPARE(core->queryIds(LH::ModeCategory, LH::Web, "bridge.example", {}).size(), 1);

        QVERIFY(httpRequest(port, "POST", "/add", token, jsBody).contains("400"));
        QVERIFY(httpRequest(port, "POST", "/add", token, fileBody).contains("400"));
        QCOMPARE(core->queryIds(LH::ModeCategory, LH::AllCategories, "javascript", {}).size(), 0);

        // a regenerated token invalidates the old one
        cn->regenerateToken();
        QVERIFY(httpRequest(port, "GET", "/ping", token).contains("401"));
        cn->setBridgeEnabled(false);
        QVERIFY(!cn->bridgeRunning());
    }

    void bookmarksAreParsedFromChromeFormat()
    {
        QTemporaryFile f;
        QVERIFY(f.open());
        f.write("{\"roots\":{\"bookmark_bar\":{\"name\":\"Bookmarks bar\",\"type\":\"folder\",\"children\":["
                "{\"name\":\"Qt\",\"type\":\"url\",\"url\":\"https://qt.io\"},"
                "{\"name\":\"Dev\",\"type\":\"folder\",\"children\":["
                "{\"name\":\"Docs\",\"type\":\"url\",\"url\":\"https://doc.qt.io\"},"
                "{\"name\":\"Bad\",\"type\":\"url\",\"url\":\"javascript:alert(1)\"}]}]},"
                "\"other\":{\"name\":\"Other\",\"type\":\"folder\",\"children\":[]}}}");
        f.flush();
        const QVariantList list = core->connectors()->bookmarksFromFile(f.fileName());
        QCOMPARE(list.size(), 2); // the javascript: bookmark is dropped
        QCOMPARE(list[0].toMap()["target"].toString(), QString("https://qt.io"));
        QCOMPARE(list[1].toMap()["sub"].toString(), QString("Bookmarks bar / Dev"));
        QCOMPARE(core->connectors()->addEntries(list), 2);
    }

    void helperRepliesAreValidated()
    {
        const PyHelper::Result ok = PyHelper::parse(
            "{\"v\":1,\"ok\":true,\"entries\":[{\"name\":\"Qt\",\"target\":\"https://qt.io\",\"sub\":\"Dev\"},"
            "{\"name\":\"Again\",\"target\":\"https://qt.io\"},{\"name\":\"Js\",\"target\":\"javascript:alert(1)\"},"
            "{\"name\":\"File\",\"target\":\"file:///c:/secret\"},{\"name\":\"No host\",\"target\":\"https://\"},7,{}]}");
        QVERIFY(ok.error.isEmpty());
        QCOMPARE(ok.entries.size(), 1);
        QCOMPARE(ok.entries[0].toMap()["sub"].toString(), QString("Dev"));

        const QByteArray longName = "{\"v\":1,\"ok\":true,\"entries\":[{\"name\":\"" + QByteArray(1000, 'a')
                                    + "\",\"target\":\"https://qt.io\"}]}";
        QCOMPARE(PyHelper::parse(longName).entries[0].toMap()["name"].toString().size(), 300);

        for (const char *bad : {"", "not json", "[]", "{\"v\":2,\"ok\":true,\"entries\":[]}", "{\"v\":1,\"ok\":true}",
                                "{\"v\":1,\"ok\":false}"}) {
            QVERIFY2(!PyHelper::parse(bad).error.isEmpty(), bad);
            QVERIFY(PyHelper::parse(bad).entries.isEmpty());
        }
        QCOMPARE(PyHelper::parse("{\"v\":1,\"ok\":false,\"error\":\"Nope\"}").error, QString("Nope"));
    }

    void firefoxBookmarksComeThroughThePythonHelper()
    {
        if (PyHelper::interpreter().isEmpty())
            QSKIP("no Python on this machine");
        QVERIFY(!PyHelper::script().isEmpty());

        QTemporaryDir appData;
        const QString root = appData.path() + "/Mozilla/Firefox";
        QVERIFY(QDir().mkpath(root + "/Profiles/test.default"));
        const QByteArray before = qgetenv("APPDATA");
        const auto restore = qScopeGuard([before] { qputenv("APPDATA", before); });
        qputenv("APPDATA", appData.path().toLocal8Bit());

        Connectors *cn = core->connectors();
        QSignalSpy spy(cn, &Connectors::firefoxReady);
        const auto import = [&] {
            spy.clear();
            cn->fetchFirefox();
            return !spy.isEmpty() || spy.wait(30000);
        };

        QVERIFY(!cn->firefoxInstalled());
        QVERIFY(import());
        QCOMPARE(spy.first().at(1).toString(), QString("No Firefox profile with bookmarks was found."));

        QFile ini(root + "/profiles.ini");
        QVERIFY(ini.open(QIODevice::WriteOnly));
        ini.write("[Profile0]\nName=default\nIsRelative=1\nPath=Profiles/test.default\n");
        ini.close();
        QVERIFY(cn->firefoxInstalled());

        // Firefox's layout, in WAL mode and left open so the rows are still in places.sqlite-wal
        {
            QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "ff_fixture");
            db.setDatabaseName(root + "/Profiles/test.default/places.sqlite");
            QVERIFY(db.open());
            QSqlQuery q(db);
            for (const char *sql : {
                     "PRAGMA journal_mode=WAL",
                     "CREATE TABLE moz_places (id INTEGER PRIMARY KEY, url TEXT)",
                     "CREATE TABLE moz_bookmarks (id INTEGER PRIMARY KEY, type INTEGER, fk INTEGER, parent INTEGER,"
                     " position INTEGER, title TEXT, guid TEXT)",
                     "INSERT INTO moz_places VALUES (1,'https://qt.io/'),(2,'https://doc.qt.io/'),"
                     "(3,'javascript:alert(1)'),(4,'https://tagged.example/')",
                     "INSERT INTO moz_bookmarks VALUES"
                     " (1,2,NULL,0,0,'','root________'),(2,2,NULL,1,0,'toolbar','toolbar_____'),"
                     " (3,2,NULL,1,1,'tags','tags________'),(4,2,NULL,2,1,'Dev','aaaaaaaaaaaa'),"
                     " (5,1,1,2,0,'Qt \xc3\xa9','bbbbbbbbbbbb'),(6,1,2,4,0,'Docs','cccccccccccc'),"
                     " (7,1,3,2,2,'Bad','dddddddddddd'),(8,2,NULL,3,0,'a tag','eeeeeeeeeeee'),"
                     " (9,1,4,8,0,'Tagged','ffffffffffff')"})
                QVERIFY2(q.exec(QString::fromUtf8(sql)), sql);

            QVERIFY(import());
        }
        QSqlDatabase::removeDatabase("ff_fixture");

        QCOMPARE(spy.first().at(1).toString(), QString());
        const QVariantList list = spy.first().at(0).toList();
        QCOMPARE(list.size(), 2); // the javascript: bookmark and the tag copy are left out
        QCOMPARE(list[0].toMap()["name"].toString(), QString::fromUtf8("Qt \xc3\xa9"));
        QCOMPARE(list[0].toMap()["sub"].toString(), QString("Bookmarks toolbar"));
        QCOMPARE(list[1].toMap()["target"].toString(), QString("https://doc.qt.io/"));
        QCOMPARE(list[1].toMap()["sub"].toString(), QString("Bookmarks toolbar / Dev"));
        QVERIFY(!cn->firefoxBusy());
    }

    static int siteIndex(Sites *s, const QString &id)
    {
        for (const QVariant &v : s->list())
            if (v.toMap()["id"].toString() == id)
                return v.toMap()["index"].toInt();
        return -1;
    }

    void sitesFileLinksAutomatically()
    {
        Sites *s = core->sites();
        const int gpt = siteIndex(s, "chatgpt"), gh = siteIndex(s, "github");
        QVERIFY(gpt >= 0 && gh >= 0); // presets are seeded

        const QString chat = core->addItem(LH::Web, "Chat", "https://chatgpt.com/c/abc");
        const QString repo = core->addItem(LH::Web, "Dockly", "https://github.com/siteowner/dockly");
        const QString bare = core->addItem(LH::Web, "Profile", "https://github.com/siteowner");
        QVERIFY(!chat.isEmpty() && !repo.isEmpty() && !bare.isEmpty());

        // each link landed in its site's group; a link with nothing to group by stays loose
        QCOMPARE(s->viewIds(gpt, {}), QStringList{chat});
        QVERIFY(s->viewIds(gh, {}).contains(repo));
        QVERIFY(!s->viewIds(gh, {}).contains(bare));
        QVERIFY(core->queryIds(LH::ModeCategory, LH::Web, {}, {}).contains(bare));
        QVERIFY(!core->queryIds(LH::ModeCategory, LH::Web, {}, {}).contains(chat));
        QCOMPARE(s->viewIds(gh, "dockly"), QStringList{repo});
        QVERIFY(s->viewIds(gh, "no-such-thing").isEmpty());

        // the group is a site group, so the Collections list hides it
        QStringList names;
        for (const QString &id : core->queryIds(LH::ModeCategory, LH::Collection, {}, {}))
            names << core->item(id).name;
        QVERIFY(!names.contains("ChatGPT"));
        QVERIFY(!names.contains("GitHub · siteowner"));
        QCOMPARE(s->groups(gpt).size(), 1);

        // the dock offers an entry for each site that has links
        bool dockHasChat = false;
        for (const QVariant &v : s->dockEntries())
            dockHasChat |= v.toMap()["cat"].toInt() == LH::SiteViewBase + gpt;
        QVERIFY(dockHasChat);
    }

    void importerPickedGroupIsNotOverridden()
    {
        core->connectors()->addEntriesToNewCollection(
            {QVariantMap{{"name", "Mine"}, {"target", "https://claude.ai/chat/mine1"}}}, "My Claude chats");
        const int claude = siteIndex(core->sites(), "claude");
        const QStringList ids = core->sites()->viewIds(claude, {});
        QCOMPARE(ids.size(), 1); // only in the group the user named, not also in "Claude"
        QCOMPARE(core->sites()->groups(claude).first().toMap()["name"].toString(), QString("My Claude chats"));
    }

    void sitesCanBeDefinedByTheUser()
    {
        Sites *s = core->sites();
        QVERIFY(!s->saveSite({{"name", ""}, {"hosts", "x.example"}}));  // a name is required
        QVERIFY(!s->saveSite({{"name", "X"}, {"hosts", "  "}}));         // and at least one host

        // a host with many loose links is suggested, and accepting it files them
        for (int i = 0; i < 5; ++i)
            core->addItem(LH::Web, {}, QString("https://notes.example/page%1").arg(i));
        bool suggested = false;
        for (const QVariant &v : s->suggestions())
            suggested |= v.toMap()["host"].toString() == "notes.example";
        QVERIFY(suggested);
        QVERIFY(s->acceptSuggestion("notes.example"));
        const int idx = siteIndex(s, s->list().last().toMap()["id"].toString());
        QCOMPARE(s->viewIds(idx, {}).size(), 5);
        QCOMPARE(s->looseCount(), 0);

        // later links on that host are filed on arrival, subdomains included
        const QString extra = core->addItem(LH::Web, {}, "https://www.notes.example/new");
        QVERIFY(s->viewIds(idx, {}).contains(extra));

        // a dismissed host is not suggested again
        for (int i = 0; i < 5; ++i)
            core->addItem(LH::Web, {}, QString("https://dismiss.example/p%1").arg(i));
        s->dismissSuggestion("dismiss.example");
        for (const QVariant &v : s->suggestions())
            QVERIFY(v.toMap()["host"].toString() != "dismiss.example");

        // removing the rule turns its group back into an ordinary collection
        s->removeSite(s->list().at(idx).toMap()["id"].toString());
        QStringList names;
        for (const QString &id : core->queryIds(LH::ModeCategory, LH::Collection, {}, {}))
            names << core->item(id).name;
        QVERIFY(names.contains("Notes"));
    }

    void importersAreSafeToCall()
    {
        Connectors *cn = core->connectors();
        cn->vscodeRecent();             // empty when VS Code isn't installed
        cn->browserBookmarks("nope");   // unknown browser
        QSignalSpy spy(cn, &Connectors::githubReady);
        cn->fetchGithub("not a valid name!");
        QCOMPARE(spy.count(), 1);
        QVERIFY(!spy.first().at(1).toString().isEmpty());
    }

    // ---- Stage 2: read-only process attribution (synthetic records) ----
    static ProcInspect::ProcessRecord P(quint32 pid, quint32 ppid, quint64 created, const QString &path, bool win = false,
                                        const QString &pkg = {})
    {
        ProcInspect::ProcessRecord r;
        r.pid = pid; r.ppid = ppid; r.created = created; r.exePath = path; r.hasWindow = win; r.packageFamily = pkg;
        r.name = path.section('\\', -1);
        return r;
    }
    static const ProcInspect::Verdict &V(const ProcInspect::Inspection &i, quint32 pid)
    {
        for (const auto &v : i.verdicts) if (v.proc.pid == pid) return v;
        static ProcInspect::Verdict none; return none;
    }
    static std::function<QString(const QString &)> pub(const QString &p)
    {
        return [p](const QString &) { return p; };
    }

    void procMultipleExesOfOneApp()
    {
        using namespace ProcInspect;
        CardRef c{"a", "Acme", "D:\\Acme\\acme.exe", "D:\\Acme", "Acme Inc", {}};
        auto r = attribute({P(10, 4, 100, "D:\\Acme\\acme.exe", true), P(11, 10, 110, "D:\\Acme\\helper.exe"),
                            P(12, 10, 120, "D:\\Acme\\render.exe", true), P(13, 4, 90, "D:\\Other\\acme.exe")}, {c}, pub("Acme Inc"));
        QCOMPARE(V(r, 10).cls, Class::Main);
        QCOMPARE(V(r, 11).cls, Class::Unknown);              // child of the live Main: not assumed unnecessary
        QVERIFY(V(r, 11).reason.contains("descendant"));
        QCOMPARE(V(r, 12).cls, Class::Unknown);              // window alone does not make it Essential
        QCOMPARE(V(r, 12).cardId, QString("a"));             // ...but it is still attributed to the card
        QCOMPARE(V(r, 11).cardId, QString("a"));
        // a same-card process that is NOT below Main (detached leftover) is the only kind that becomes a candidate
        auto rd = attribute({P(10, 4, 100, "D:\\Acme\\acme.exe", true), P(14, 4, 95, "D:\\Acme\\sync.exe")}, {c}, pub("Acme Inc"));
        QCOMPARE(V(rd, 14).cls, Class::CandidateBackground);
        QCOMPARE(V(r, 13).cls, Class::Unknown); // same file name elsewhere: filename alone is not evidence
        QVERIFY(V(r, 13).cardId.isEmpty());
    }

    void procInstallDirAloneIsNotEnough()
    {
        using namespace ProcInspect;
        CardRef c{"a", "Acme", "D:\\Acme\\acme.exe", "D:\\Acme", "Acme Inc", {}};
        auto r = attribute({P(20, 1, 100, "D:\\Acme\\tool.exe")}, {c}, pub("Someone Else"));
        QCOMPARE(V(r, 20).cls, Class::Unknown);
        QVERIFY(!V(r, 20).reason.isEmpty());
    }

    void procSharedHostIsAmbiguous()
    {
        using namespace ProcInspect;
        CardRef a{"a", "Suite Writer", "D:\\Suite\\writer.exe", "D:\\Suite", "Suite Co", {}};
        CardRef b{"b", "Suite Sheet", "D:\\Suite\\sheet.exe", "D:\\Suite", "Suite Co", {}};
        auto r = attribute({P(30, 1, 100, "D:\\Suite\\shared_host.exe")}, {a, b}, pub("Suite Co"));
        QCOMPARE(V(r, 30).cls, Class::Unknown);
        QCOMPARE(V(r, 30).ambiguousCards.size(), 2);
        QVERIFY(V(r, 30).reason.contains("Ambiguous"));
        auto r2 = attribute({P(31, 1, 100, "C:\\Program Files\\Common Files\\host.exe")}, {a, b}, pub("Suite Co"));
        QCOMPARE(V(r2, 31).cls, Class::Unknown);
        auto r3 = attribute({P(32, 1, 100, "D:\\Suite\\writer.exe", true)}, {a, b}, pub("Suite Co"));
        QCOMPARE(V(r3, 32).cardId, QString("a"));
        QCOMPARE(V(r3, 32).cls, Class::Main);
    }

    void procDetachedProcessKeepsOwnership()
    {
        using namespace ProcInspect;
        CardRef c{"a", "Acme", "D:\\Acme\\acme.exe", "D:\\Acme", "Acme Inc", {}};
        auto r = attribute({P(40, 9999, 100, "D:\\Acme\\updater.exe")}, {c}, pub("Acme Inc"));
        QVERIFY(!V(r, 40).parentValid);
        QCOMPARE(V(r, 40).cls, Class::CandidateBackground);
        QVERIFY(V(r, 40).evidence.join(" ").contains("Detached"));
    }

    void procPackagedAppUsesPackageIdentity()
    {
        using namespace ProcInspect;
        QCOMPARE(packageFamilyOfAumid("Contoso.Calc_8wekyb3d8bbwe!App"), QString("Contoso.Calc_8wekyb3d8bbwe"));
        CardRef c;
        c.id = "p"; c.name = "Calc"; c.packageFamily = "Contoso.Calc_8wekyb3d8bbwe";
        auto r = attribute({P(50, 1, 100, "C:\\WindowsApps\\Contoso\\Calc.exe", true, "contoso.calc_8wekyb3d8bbwe"),
                            P(51, 1, 110, "C:\\WindowsApps\\Contoso\\Bg.exe", false, "Contoso.Calc_8wekyb3d8bbwe"),
                            P(53, 50, 120, "C:\\WindowsApps\\Contoso\\Child.exe", false, "Contoso.Calc_8wekyb3d8bbwe"),
                            P(52, 1, 100, "C:\\WindowsApps\\Other\\Calc.exe", true, "Other.Thing_abc")}, {c});
        QCOMPARE(V(r, 50).cls, Class::Main);
        QCOMPARE(V(r, 51).cls, Class::CandidateBackground);
        QCOMPARE(V(r, 53).cls, Class::Unknown);               // child of Main
        QCOMPARE(V(r, 52).cls, Class::Unknown);
    }

    void procPidReuseIsDetectedByCreationTime()
    {
        using namespace ProcInspect;
        CardRef c{"a", "Acme", "D:\\Acme\\acme.exe", "D:\\Acme", "Acme Inc", {}};
        auto r = attribute({P(10, 1, 500, "D:\\Acme\\acme.exe", true), P(11, 10, 100, "D:\\Acme\\helper.exe")}, {c}, pub("Acme Inc"));
        QVERIFY(!V(r, 11).parentValid);
        QCOMPARE(V(r, 11).cls, Class::CandidateBackground);
        const quint32 me = quint32(QCoreApplication::applicationPid());
        const quint64 t = creationTimeOf(me);
        QVERIFY(t != 0);
        QVERIFY(stillSameProcess(me, t));
        QVERIFY(!stillSameProcess(me, t + 12345));
    }

    void procServicesAndSharedFolders()
    {
        using namespace ProcInspect;
        CardRef c{"a", "Acme", "D:\\Acme\\acme.exe", "D:\\Acme", "Acme Inc", {}};
        auto r = attribute({P(60, 1, 10, "C:\\Windows\\System32\\services.exe"), P(61, 60, 100, "D:\\Acme\\svc.exe")}, {c}, pub("Acme Inc"));
        QCOMPARE(V(r, 61).cls, Class::Unknown);              // service child alone: neither essential nor candidate
        QCOMPARE(V(r, 61).cardId, QString("a"));
        QVERIFY(isSharedLocation("C:\\Windows\\System32"));
        QVERIFY(isSharedLocation("C:\\"));
        QVERIFY(!isSharedLocation("D:\\Acme"));
        CardRef cmd = makeCardRef("x", "Command Prompt", "C:\\Windows\\System32\\cmd.exe");
        QVERIFY(cmd.installDir.isEmpty());
    }

    void procEssentialNeedsDependencyEvidence()
    {
        using namespace ProcInspect;
        CardRef c{"a", "Acme", "D:\\Acme\\acme.exe", "D:\\Acme", "Acme Inc", {}};
        // launcher (no window) started the Main process: the launcher is Essential; its sibling helper is a candidate
        auto r = attribute({P(70, 1, 100, "D:\\Acme\\launcher.exe"), P(71, 70, 110, "D:\\Acme\\acme.exe", true),
                            P(72, 1, 105, "D:\\Acme\\sync.exe")}, {c}, pub("Acme Inc"));
        QCOMPARE(V(r, 71).cls, Class::Main);
        QCOMPARE(V(r, 70).cls, Class::Essential);
        QCOMPARE(V(r, 72).cls, Class::CandidateBackground);
        // an ancestor of a non-Main window owner is not a candidate (something visible hangs below it)
        auto r2 = attribute({P(80, 1, 100, "D:\\Acme\\host.exe"), P(81, 80, 110, "D:\\Acme\\view.exe", true)}, {c}, pub("Acme Inc"));
        QCOMPARE(V(r2, 80).cls, Class::Unknown);
        QCOMPARE(V(r2, 81).cls, Class::Unknown);
        // packaged app without a windowed process: nothing to anchor on, everything stays Unknown
        CardRef p; p.id = "p"; p.name = "Pkg"; p.packageFamily = "X.Y_abc";
        auto r3 = attribute({P(90, 1, 100, "C:\\WindowsApps\\X\\bg.exe", false, "X.Y_abc")}, {p});
        QCOMPARE(V(r3, 90).cardId, QString("p"));
        QCOMPARE(V(r3, 90).cls, Class::Unknown);
    }

    void procRealPackagedApps()
    {
        using namespace ProcInspect;
        const ScanReport rep = scanInstalledSoftwareReport();
        QVector<CardRef> cards;
        for (const ScannedApp &a : rep.apps)
            if (isPackagedTarget(a.target))
                cards << makeCardRef(a.target, a.name, a.target);
        const auto procs = collectProcesses();
        const auto r = attribute(procs, cards);
        int pkgProcs = 0, attributed = 0, noWindow = 0;
        QSet<QString> cardsRunning;
        for (const auto &v : r.verdicts) {
            if (v.proc.packageFamily.isEmpty())
                continue;
            ++pkgProcs;
            if (!v.cardId.isEmpty()) {
                ++attributed;
                cardsRunning.insert(v.cardId);
                // the family on the process must equal the family of the card it was attributed to
                for (const CardRef &c : cards)
                    if (c.id == v.cardId)
                        QCOMPARE(c.packageFamily.toLower(), v.proc.packageFamily.toLower());
            }
            qInfo().noquote() << "PKG" << v.proc.pid << v.proc.name << v.proc.packageFamily << "->"
                              << (v.cardName.isEmpty() ? QString("(no card)") : v.cardName) << classLabel(v.cls)
                              << (v.proc.hasWindow ? "window" : "no-window");
        }
        for (const QString &cid : cardsRunning) {
            bool win = false;
            QString nm;
            for (const auto &v : r.verdicts)
                if (v.cardId == cid) { nm = v.cardName; win = win || v.proc.hasWindow; }
            if (!win)
                ++noWindow, qInfo().noquote() << "PKG-NOWINDOW" << nm << "has processes but no visible window";
        }
        qInfo() << "packaged cards" << cards.size() << "packaged processes" << pkgProcs << "attributed" << attributed
                << "cards running" << cardsRunning.size() << "running without window" << noWindow;
    }

    void procRealMachineDiscovery()
    {
        using namespace ProcInspect;
        QString err;
        QElapsedTimer t;
        t.start();
        const auto procs = collectProcesses(&err);
        QVERIFY2(procs.size() > 10, qPrintable(err));
        const quint32 me = quint32(QCoreApplication::applicationPid());
        bool found = false;
        for (const auto &p : procs)
            if (p.pid == me) { found = true; QVERIFY(!p.exePath.isEmpty()); QVERIFY(p.created != 0); }
        QVERIFY(found);
        CardRef self = makeCardRef("me", "core_test", QCoreApplication::applicationFilePath());
        const auto r = inspectNow({self});
        qInfo() << "processes" << r.processCount << "in" << t.elapsed() << "ms";
        QCOMPARE(V(r, me).cardId, QString("me"));
        QCOMPARE(V(r, me).cls, Class::Main);
        QVERIFY2(t.elapsed() < 3000, "process inspection should take well under 3 s");
    }
    // Browser cards: the category, its JSON form and its database row keep the browser type. Nothing is launched.
    void browserCategoryRoundTrips()
    {
        Item b;
        b.id = "browser-json";
        b.category = LH::Browser;
        b.name = "Test Browser";
        b.target = "C:/fake/browser.exe";
        b.browserType = "chromium";
        const Item back = Item::fromJson(b.toJson());
        QCOMPARE(back.category, LH::Browser);
        QCOMPARE(back.browserType, QString("chromium"));
        QCOMPARE(Item::categoryFromKey(Item::categoryKey(LH::Browser)), LH::Browser);
        QCOMPARE(Item::categoryLabel(LH::Browser), QString("Browser"));
        QVERIFY(!Item().toJson().contains("browserType"));
    }

    // The Browser hub uses the software catalog: the browser filter keeps only known browser executables.
    void browserCatalogFilterKeepsBrowsers()
    {
        for (const QVariant &v : core->catalogSearch({}, 5000, LH::Browser)) {
            const QVariantMap row = v.toMap();
            QVERIFY(BrowserDiscovery::isKnownEntry(row.value("target").toString(), row.value("installDir").toString()));
        }
        QVERIFY(core->catalogSearch({}, 5000, LH::Browser).size() <= core->catalogSearch({}, 5000).size());
    }

    // Apps-folder browsers (Chrome, Edge) have a shell:AppsFolder target; their engine is found in the install dir.
    void shellEntryBrowserEngineFromInstallDir()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QFile(dir.filePath("chrome.exe")).open(QIODevice::WriteOnly));
        QCOMPARE(BrowserDiscovery::engineFor("shell:AppsFolder\\Chrome", dir.path()), QString("chromium"));
        QVERIFY(BrowserDiscovery::isKnownEntry("shell:AppsFolder\\Chrome", dir.path()));
        QCOMPARE(BrowserDiscovery::engineFor("shell:AppsFolder\\Chrome", {}), QString("other"));
        QVERIFY(!BrowserDiscovery::isKnownEntry("shell:AppsFolder\\Notepad", dir.path() + "/missing"));
    }

    // Adding a browser is user-driven (through the picker or the item dialog): one card per executable,
    // stored as a Browser card with its engine type. Nothing is launched.
    void addBrowserDedupesAndStoresType()
    {
        const QString exe = m_realFile.fileName(); // an existing file; never launched
        QCOMPARE(core->addSoftware({QVariantMap{{"name", "Fake Browser"}, {"target", exe}}}, LH::Browser), 1);
        QCOMPARE(core->addSoftware({QVariantMap{{"name", "Fake Browser again"}, {"target", exe}}}, LH::Browser), 0);
        QString id;
        for (const QVariant &v : core->browserCards())
            if (QDir::toNativeSeparators(v.toMap().value("target").toString()) == QDir::toNativeSeparators(exe))
                id = v.toMap().value("id").toString();
        QVERIFY(!id.isEmpty());
        const Item it = core->item(id);
        QCOMPARE(it.category, LH::Browser);
        QCOMPARE(it.browserType, BrowserDiscovery::browserTypeFor(exe));
        core->removeItem(id);
    }

    // The Rust gate decision (native/src/guard.rs) must equal the C++ logic it replaced, sentence for
    // sentence. This is the old `dryRun` body, kept here as the reference.
    static Guard::DryRunReport oldDryRun(const ProcInspect::Inspection &insp,
                                         const QHash<quint32, Guard::ProcessFacts> &facts,
                                         const Guard::Policy &policy, quint64 now)
    {
        using ProcInspect::Class;
        using namespace Guard;
        DryRunReport rep;
        for (const auto &v : insp.verdicts) {
            Decision d;
            d.verdict = v;
            d.facts = facts.value(v.proc.pid);
            const bool haveFacts = facts.contains(v.proc.pid);
            if (v.cls != Class::CandidateBackground) {
                d.action = Action::Keep;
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
            auto block = [&](const QString &s) { d.blockers << s; };
            if (!policy.masterOn) block(QStringLiteral("Master switch is off"));
            const auto cp = policy.cards.constFind(v.cardId);
            if (cp == policy.cards.constEnd()) {
                block(QStringLiteral("No explicit policy for this card"));
            } else {
                if (!cp->guardOn) block(QStringLiteral("Card guard switch is off"));
                if (v.proc.exePath.isEmpty() || !cp->allowedExePaths.contains(normPath(v.proc.exePath)))
                    block(QStringLiteral("Executable is not on the card's explicit allow-list (Candidate is not authorisation)"));
            }
            if (v.proc.created == 0) block(QStringLiteral("Process identity unverifiable (no creation time)"));
            if (!haveFacts) block(QStringLiteral("No access facts collected"));
            else {
                if (d.facts.queryDenied) block(QStringLiteral("Process cannot be queried"));
                if (d.facts.sessionId < 0) block(QStringLiteral("Session unknown"));
                else if (d.facts.sessionId == 0) block(QStringLiteral("Session 0 (services): never eligible"));
                else if (policy.currentSessionId >= 0 && d.facts.sessionId != policy.currentSessionId)
                    block(QStringLiteral("Belongs to another session"));
                if (d.facts.terminateAccess == Tri::No) block(QStringLiteral("Windows denies PROCESS_TERMINATE to this user"));
                else if (d.facts.terminateAccess == Tri::Unknown) block(QStringLiteral("Terminate access not verified"));
            }
            if (cp != policy.cards.constEnd() && v.proc.created && now >= v.proc.created) {
                const qint64 ageS = qint64((now - v.proc.created) / 10000000ULL);
                if (ageS < cp->minAgeSeconds)
                    block(QStringLiteral("Younger than the %1 s grace period").arg(cp->minAgeSeconds));
            }
            if (d.blockers.isEmpty()) {
                d.action = Action::WouldStop;
                d.explanation = QStringLiteral("DRY-RUN: all gates pass; would propose stopping it. Nothing is executed.");
                ++rep.wouldStop;
            } else {
                d.action = Action::Observe;
                d.explanation = QStringLiteral("Candidate-background but not actionable: %1").arg(d.blockers.join(QStringLiteral("; ")));
                ++rep.observe;
            }
            rep.decisions << d;
        }
        return rep;
    }

    void rustGuardMatchesQt()
    {
        using namespace Guard;
        const quint64 now = 500000000000ULL;
        const QStringList exes = {QStringLiteral("C:\\Apps\\A.exe"), QStringLiteral("C:\\Apps\\B.exe"), QString()};
        QRandomGenerator random(4321);
        const auto pick = [&](int n) { return random.bounded(n); };
        int checked = 0, candidates = 0;
        for (int round = 0; round < 20000; ++round) {
            ProcInspect::Inspection insp;
            QHash<quint32, ProcessFacts> facts;
            Policy policy;
            policy.masterOn = pick(4) != 0;
            policy.currentSessionId = pick(5) - 1;
            for (const QString cardId : {QStringLiteral("card-a"), QStringLiteral("card-b")}) {
                if (pick(3) == 0) continue;
                CardPolicy cp;
                cp.cardId = cardId;
                cp.guardOn = pick(4) != 0;
                cp.minAgeSeconds = pick(3) * 60;
                if (pick(2)) cp.allowedExePaths.insert(normPath(exes.at(pick(2))));
                policy.cards.insert(cardId, cp);
            }
            const int procs = 1 + pick(4);
            for (int i = 0; i < procs; ++i) {
                ProcInspect::Verdict v;
                v.proc.pid = quint32(100 + i);
                v.proc.exePath = exes.at(pick(3));
                const quint64 created[] = {0, now - 10 * 10000000ULL, now - 500 * 10000000ULL, now + 5};
                v.proc.created = created[pick(4)];
                v.cls = ProcInspect::Class(pick(4));
                v.cardId = pick(4) == 0 ? QStringLiteral("unknown-card") : QStringLiteral("card-") + QString(QChar('a' + pick(2)));
                v.reason = QStringLiteral("reason %1").arg(i);
                if (pick(5) == 0) v.ambiguousCards << QStringLiteral("other");
                insp.verdicts << v;
                if (pick(4) != 0) {
                    ProcessFacts f;
                    f.pid = v.proc.pid;
                    f.sessionId = pick(4) - 1;
                    f.queryDenied = pick(6) == 0;
                    f.terminateAccess = Tri(pick(3));
                    facts.insert(v.proc.pid, f);
                }
            }

            const DryRunReport expected = oldDryRun(insp, facts, policy, now);
            const DryRunReport actual = dryRun(insp, facts, policy, now);
            QCOMPARE(actual.keep, expected.keep);
            QCOMPARE(actual.observe, expected.observe);
            QCOMPARE(actual.wouldStop, expected.wouldStop);
            QCOMPARE(actual.decisions.size(), expected.decisions.size());
            for (qsizetype i = 0; i < expected.decisions.size(); ++i) {
                const Decision &e = expected.decisions.at(i);
                const Decision &a = actual.decisions.at(i);
                if (e.action == Action::WouldStop || e.action == Action::Observe) ++candidates;
                QCOMPARE(a.action, e.action);
                QCOMPARE(a.blockers, e.blockers);
                QCOMPARE(a.explanation, e.explanation);
                QVERIFY(!a.executed);
                ++checked;
            }
        }
        QVERIFY(candidates > 1000); // the generator must reach the gates, not only Keep
        qInfo() << "rustGuardMatchesQt compared" << checked << "decisions," << candidates << "candidates";
    }

    // The Rust-backed attribution must give the same verdicts, evidence and sentences as the C++ code it
    // replaced (attribute_reference.h).
    void rustAttributeMatchesQt()
    {
        using namespace ProcInspect;
        const QStringList paths = {
            QString(), "C:\\Apps\\Foo\\foo.exe", "c:/apps/foo/FOO.EXE", "C:\\Apps\\Foo\\helper.exe",
            "C:\\Apps\\Foo\\sub\\..\\worker.exe", "C:\\Apps\\Bar\\bar.exe", "C:\\Apps\\Foobar\\x.exe",
            "C:\\Windows\\System32\\services.exe", "C:\\Windows\\System32\\dllhost.exe"};
        const QStringList families = {QString(), QString(), "Acme.App_abc", "acme.app_ABC", "Other.App_x"};
        const QStringList dirs = {QString(), "C:\\Apps\\Foo", "C:\\Apps\\Foo\\", "C:\\Apps\\Bar", "C:\\Windows\\System32", "C:\\Apps"};
        const QStringList publishers = {QString(), "Acme Inc", "ACME INC", "Other"};
        QRandomGenerator random(98765);
        const auto pick = [&](const QStringList &l) { return l.at(random.bounded(int(l.size()))); };
        const auto publisherOf = [](const QString &path) {
            return path.contains("helper") || path.contains("dllhost") || path.contains("worker")
                       ? QStringLiteral("Acme Inc") : QString();
        };
        QHash<QString, int> reasons; // first words of each sentence seen
        int checked = 0;
        for (int round = 0; round < 40000; ++round) {
            QVector<CardRef> cards(random.bounded(4));
            for (qsizetype c = 0; c < cards.size(); ++c) {
                CardRef &cd = cards[c];
                cd.id = QString("id%1").arg(c);
                cd.name = QString("Card %1").arg(c);
                if (random.bounded(4) == 0) cd.packageFamily = pick(families);
                else cd.exePath = pick(paths);
                cd.installDir = pick(dirs);
                cd.publisher = pick(publishers);
            }
            QVector<ProcessRecord> procs(random.bounded(9));
            for (qsizetype i = 0; i < procs.size(); ++i) {
                ProcessRecord &r = procs[i];
                r.pid = random.bounded(12) == 0 ? 10u : quint32(10 + i); // sometimes a duplicate pid
                r.ppid = quint32(9 + random.bounded(int(procs.size()) + 2));
                r.created = random.bounded(10) == 0 ? 0 : quint64(100 + i * 10 + random.bounded(25));
                r.name = QString("p%1.exe").arg(i);
                r.exePath = pick(paths);
                r.packageFamily = pick(families);
                r.hasWindow = random.bounded(4) == 0;
            }
            QStringList askedOld, askedNew;
            const Inspection e = AttributeReference::attribute(procs, cards, [&](const QString &p) { askedOld << p; return publisherOf(p); });
            const Inspection a = ProcInspect::attribute(procs, cards, [&](const QString &p) { askedNew << p; return publisherOf(p); });
            QCOMPARE(askedNew, askedOld);
            QVERIFY(a.error.isEmpty());
            QCOMPARE(a.processCount, e.processCount);
            QCOMPARE(a.verdicts.size(), e.verdicts.size());
            for (qsizetype i = 0; i < e.verdicts.size(); ++i) {
                const Verdict &x = e.verdicts.at(i), &y = a.verdicts.at(i);
                QCOMPARE(y.key(), x.key());
                QCOMPARE(y.reason, x.reason);
                QCOMPARE(int(y.cls), int(x.cls));
                QCOMPARE(y.cardId, x.cardId);
                QCOMPARE(y.cardName, x.cardName);
                QCOMPARE(y.evidence, x.evidence);
                QCOMPARE(y.ambiguousCards, x.ambiguousCards);
                QCOMPARE(y.parentValid, x.parentValid);
                QCOMPARE(y.parentName, x.parentName);
                ++reasons[x.reason.left(30)];
                for (const QString &line : x.evidence)
                    if (line.startsWith("Parent process")) ++reasons["via parent"];
                ++checked;
            }
        }
        qInfo() << "rustAttributeMatchesQt compared" << checked << "verdicts" << reasons;
        QVERIFY(reasons.value("via parent") > 0);
        QVERIFY2(reasons.size() >= 13, "the generator must reach every kind of verdict");
    }

    // The Rust poll diff against the C++ logic it replaced.
    void rustPollDiffMatchesQt()
    {
        using ProcInspect::ProcessRecord;
        QRandomGenerator random(2468);
        const auto poll = [&] {
            QVector<ProcessRecord> out(random.bounded(7));
            for (ProcessRecord &r : out) {
                r.pid = quint32(1 + random.bounded(5));
                r.created = quint64(random.bounded(4));
            }
            return out;
        };
        const auto keys = [](const QVector<ProcessRecord> &v) {
            QStringList out;
            for (const auto &r : v) out << QString("%1-%2").arg(r.pid).arg(r.created);
            return out;
        };
        for (int round = 0; round < 50000; ++round) {
            const QVector<ProcessRecord> before = poll(), after = poll();
            const QStringList was = keys(before), is = keys(after);
            QStringList started, exited;
            int uncertain = 0;
            for (qsizetype i = 0; i < after.size(); ++i) {
                if (after[i].created == 0) ++uncertain;
                else if (!was.contains(is[i])) started << is[i];
            }
            for (qsizetype i = 0; i < before.size(); ++i)
                if (before[i].created != 0 && !is.contains(was[i])) exited << was[i];
            const Guard::PollDiff d = Guard::diffSnapshots(before, after);
            QCOMPARE(keys(d.started), started);
            QCOMPARE(keys(d.exited), exited);
            QCOMPARE(d.uncertain, uncertain);
        }
    }

    void rustOpenPlanMatchesQt()
    {
        using namespace Guard;
        QRandomGenerator random(1357);
        const auto pick = [&](int n) { return random.bounded(n); };
        const QStringList exes = {"C:\\Apps\\A.exe", "c:/apps/a.exe", "C:\\Apps\\B.exe", QString()};
        QHash<QString, int> seen;
        for (int round = 0; round < 40000; ++round) {
            ProcInspect::Inspection insp;
            QHash<quint32, ProcessFacts> facts;
            Policy policy;
            QHash<QString, OpenPolicy> perCard;
            policy.masterOn = pick(5) != 0;
            policy.currentSessionId = pick(5) == 0 ? -1 : 1;
            if (pick(2)) { CardPolicy cp; cp.guardOn = pick(4) != 0; policy.cards.insert("card", cp); }
            if (pick(5)) {
                OpenPolicy op;
                op.enabled = pick(5) != 0;
                op.forceAcknowledged = pick(2);
                for (int i = pick(3); i > 0; --i) op.selected.insert(normPath(exes.at(pick(3))), Control(pick(3)));
                perCard.insert("card", op);
            }
            for (int i = 1 + pick(4); i > 0; --i) {
                ProcInspect::Verdict v;
                v.proc.pid = quint32(100 + i);
                v.proc.exePath = exes.at(pick(4));
                v.proc.created = pick(8) == 0 ? 0 : 5;
                v.proc.hasWindow = pick(8) == 0;
                v.cls = pick(2) ? ProcInspect::Class::CandidateBackground : ProcInspect::Class(pick(4));
                v.cardId = pick(8) == 0 ? QString() : QStringLiteral("card");
                if (pick(8) == 0) v.ambiguousCards << "other";
                insp.verdicts << v;
                if (pick(8) != 0) {
                    ProcessFacts f;
                    f.sessionId = pick(8) == 0 ? pick(4) - 1 : 1;
                    f.queryDenied = pick(10) == 0;
                    f.terminateAccess = pick(3) == 0 ? Tri(pick(3)) : Tri::Yes;
                    facts.insert(v.proc.pid, f);
                }
            }
            const auto e = GuardReference::planOpen(insp, facts, policy, perCard, true);
            const auto a = planOpen(insp, facts, policy, perCard);
            QCOMPARE(a.size(), e.size());
            for (qsizetype i = 0; i < e.size(); ++i) {
                QCOMPARE(a[i].why, e[i].why);
                QCOMPARE(int(a[i].role), int(e[i].role));
                QCOMPARE(int(a[i].control), int(e[i].control));
                QCOMPARE(a[i].forceAcknowledged, e[i].forceAcknowledged);
                QCOMPARE(a[i].verdict.key(), e[i].verdict.key());
                ++seen[e[i].why];
            }
        }
        qInfo() << "rustOpenPlanMatchesQt answers seen" << seen.size();
        QCOMPARE(seen.size(), 14); // every answer reached
    }

    // Every combination of live identity facts, through the real executor with a fake adapter.
    void rustIdentityMatchesQt()
    {
        using namespace Guard;
        const QStringList paths = {QString(), "C:\\Apps\\A.exe", "c:/apps/a.exe", "C:\\Apps\\B.exe"};
        int checked = 0, acted = 0;
        for (int bits = 0; bits < 8; ++bits)
            for (quint64 was : {0ULL, 5ULL, 6ULL})
                for (quint64 is : {0ULL, 5ULL, 6ULL})
                    for (const QString &wasPath : paths)
                        for (const QString &isPath : paths) {
                            FixedOps ops;
                            ops.id = {bool(bits & 1), bool(bits & 2), bool(bits & 4), is, isPath};
                            // LiveIdentity is {alive, accessDenied, unreadable, created, exePath}
                            OpenDecision d;
                            d.role = Role::Eligible;
                            d.control = Control::ForceStop;
                            d.forceAcknowledged = true;
                            d.verdict.proc.pid = 7;
                            d.verdict.proc.created = was;
                            d.verdict.proc.exePath = wasPath;
                            QString why;
                            const auto state = GuardReference::checkIdentity(&ops, d.verdict.proc, &why);
                            const auto out = applyOpen({d}, &ops);
                            QCOMPARE(out.size(), 1);
                            if (state == GuardReference::IdState::Same) {
                                QCOMPARE(int(out[0].outcome), int(Outcome::ForceTerminated));
                                QCOMPARE(ops.forced, 1);
                                ++acted;
                            } else {
                                const Outcome expected = state == GuardReference::IdState::Exited ? Outcome::AlreadyGone
                                    : state == GuardReference::IdState::AccessDenied ? Outcome::AccessDenied
                                    : state == GuardReference::IdState::Unavailable ? Outcome::IdentityUnavailable
                                    : Outcome::IdentityChanged;
                                QCOMPARE(int(out[0].outcome), int(expected));
                                QCOMPARE(out[0].explanation, QStringLiteral("Not acted on: %1.").arg(why));
                                QCOMPARE(ops.forced, 0);
                            }
                            ++checked;
                        }
        QCOMPARE(checked, 8 * 9 * 16);
        QVERIFY(acted > 0);
    }

    void rustRestoreMatchesQt()
    {
        using namespace Guard;
        const QString original = "original", written = "written", other = "other";
        int checked = 0;
        for (int source = 0; source < 5; ++source)
            for (const char *state : {"planned", "applied", "restored", "abandoned"})
                for (bool removed : {false, true})
                    for (bool present : {false, true})
                        for (const QString &now : {original, written, other})
                            for (const QString &appliedHash : {QString(), hashOf(written), hashOf(original)}) {
                                LedgerEntry e;
                                e.source = StartupSource(source);
                                e.state = QLatin1String(state);
                                e.appliedRemoved = removed;
                                e.originalHash = hashOf(original);
                                e.appliedHash = appliedHash;
                                StartupEntry cur;
                                cur.present = present;
                                cur.value = now;
                                QCOMPARE(int(evaluateRestore(e, cur)), int(GuardReference::evaluateRestore(e, cur)));
                                ++checked;
                            }
        QCOMPARE(checked, 5 * 4 * 2 * 2 * 3 * 3);
    }

    // Random and hand-picked requests through the Rust reader and the old C++ parsing.
    void rustBridgeMatchesQt()
    {
        const QByteArray token = "0123456789abcdef0123456789abcdef";
        const auto rust = [&](const QByteArray &buf) -> QList<QByteArray> {
            dn_bridge_request r{};
            r.struct_size = sizeof(r);
            if (dn_bridge_read(reinterpret_cast<const uint8_t *>(buf.constData()), uint32_t(buf.size()),
                               reinterpret_cast<const uint8_t *>(token.constData()), uint32_t(token.size()), &r) != DN_OK)
                return {"error"};
            static const char *const names[] = {"wait", "large", "length", "host", "preflight", "hello", "nonce",
                                                "unauthorized", "ping", "match", "site", "add", "notfound"};
            const QByteArray name = r.action <= DN_BRIDGE_NOT_FOUND ? names[r.action] : "?";
            if (r.action <= DN_BRIDGE_BAD_HOST)
                return {name};
            const QByteArray origin = buf.mid(r.origin_start, r.origin_len);
            if (r.action == DN_BRIDGE_HELLO)
                return {name, {}, buf.mid(r.nonce_start, r.nonce_len), origin};
            const bool routed = r.action >= DN_BRIDGE_PING && r.action <= DN_BRIDGE_ADD;
            return {name, routed ? buf.mid(r.body_start, r.body_len) : QByteArray(), {}, origin};
        };
        QRandomGenerator rng(11);
        const auto pick = [&](const QList<QByteArray> &from) { return from[rng.bounded(from.size())]; };
        // one in twelve pieces is damaged, so most requests still reach the access checks
        const auto damaged = [&](QByteArray s) {
            static const QByteArray junk("\0\t\n\v\f\r :+-0aZ\x80\xff", 15);
            if (rng.bounded(12) == 0)
                s.insert(rng.bounded(s.size() + 1), junk[rng.bounded(junk.size())]);
            return s;
        };
        const QList<QByteArray> methods = {"GET", "POST", "OPTIONS", "get", "PUT", ""};
        const QList<QByteArray> paths = {"/ping", "/match", "/site", "/add", "/", "/hello?nonce=0011223344556677",
                                         "/hello?nonce=00112233445566AA", "/hello?nonce=12", "/hello?nonce=", ""};
        const QList<QByteArray> hosts = {"127.0.0.1", "localhost:47821", "LocalHost", "127.0.0.1:65536", "127.0.0.1:",
                                         "localhost: 80", "localhost:+80", "localhost:-0", "evil.example", "[::1]:80", ""};
        const QList<QByteArray> auths = {"Bearer " + token, "Bearer " + token, "bearer " + token, "Bearer  " + token,
                                         "Bearer x", "Bearer ", ""};
        const QList<QByteArray> lengths = {"0", "2", "5", "+2", "-1", "-0", "262144", "262145", "2147483648", "0x2", "2 2", ""};
        const QList<QByteArray> origins = {"chrome-extension://abc", "moz-extension://x", "https://evil.example", ""};
        QHash<QByteArray, int> seen;
        int stricter = 0;
        for (int i = 0; i < 200000; ++i) {
            QByteArray buf = damaged(pick(methods)) + pick({" ", " ", " ", "  ", "\t"}) + damaged(pick(paths)) + " HTTP/1.1\r\n";
            const auto header = [&](const QByteArray &name, const QByteArray &value) {
                if (rng.bounded(8) == 0)
                    return;
                buf += damaged(rng.bounded(4) ? name : name.toUpper()) + pick({": ", ": ", ":", " : ", " "})
                       + damaged(value) + pick({"\r\n", "\r\n", "\r\n", "\n", " \r\n"});
            };
            header("Host", pick(hosts));
            header("Authorization", pick(auths));
            header("Origin", pick(origins));
            if (rng.bounded(2))
                header("Content-Length", pick(lengths));
            if (rng.bounded(10) == 0)
                header("Host", pick(hosts)); // repeated: the last one counts
            buf += pick({"\r\n", "\r\n", "\r\n", "", "\n"}) + pick({"", "{}", "{\"a\":1}", "xx"});
            if (rng.bounded(20) == 0)
                buf.truncate(rng.bounded(buf.size() + 1));
            const auto expected = Port11Reference::readRequest(buf, token);
            const auto got = rust(buf);
            // on purpose: Qt accepts a number followed by a NUL byte, the Rust reader refuses it
            if (got != expected && buf.contains('\0') && (got.value(0) == "length" || got.value(0) == "host")) {
                ++stricter;
                continue;
            }
            QVERIFY2(got == expected, qPrintable(QString::fromLatin1(buf.toPercentEncoding()) + " rust=" + got.value(0)
                                                 + " qt=" + expected.value(0)));
            ++seen[expected.value(0)];
        }
        for (const int size : {262143, 262144, 262145})
            QCOMPARE(rust(QByteArray(size, 'a')), Port11Reference::readRequest(QByteArray(size, 'a'), token));
        qInfo() << "rustBridgeMatchesQt" << seen << "refused for a NUL byte:" << stricter;
        QCOMPARE(seen.size(), 12); // every verdict but "large", checked above
    }

    void rustExecutorMatchesQt()
    {
        using namespace Guard;
        QRandomGenerator rng(12);
        QHash<int, int> closedSeen, openSeen;
        for (int run = 0; run < 40000; ++run) {
            DryRunReport rep;
            QVector<OpenDecision> plan;
            QHash<QString, ClosedPolicy> policies;
            QSet<QString> closed;
            for (quint32 i = 0; i < 1 + rng.bounded(3u); ++i) {
                Decision d;
                d.action = rng.bounded(8) ? Action::WouldStop : Action::Keep;
                d.verdict.cardId = QStringLiteral("c%1").arg(i);
                d.verdict.proc.pid = 100 + i;
                d.verdict.proc.created = rng.bounded(12) ? 5 : 0;
                d.verdict.proc.exePath = rng.bounded(12) ? QStringLiteral("C:\A.exe") : QString();
                rep.decisions << d;
                policies.insert(d.verdict.cardId, {int(rng.bounded(5u)) * 90, bool(rng.bounded(2))});
                if (rng.bounded(6))
                    closed.insert(d.verdict.cardId);
                OpenDecision o;
                o.verdict = d.verdict;
                o.role = rng.bounded(8) ? Role::Eligible : Role::Observed;
                o.control = Control(rng.bounded(3));
                o.forceAcknowledged = rng.bounded(4);
                plan << o;
            }
            const quint32 seed = rng.generate();
            const bool withStore = rng.bounded(4);
            const auto closedRun = [&](bool reference, QStringList *log) {
                ScriptOps ops(seed);
                const StillClosed still = [&](const QString &card) { ops.note("still " + card); return !ops.oneIn(8); };
                const auto out = reference ? Port11Reference::enforceClosed(rep, closed, policies, &ops, still, &ops.cancel)
                                           : enforceClosed(rep, closed, policies, &ops, still, &ops.cancel);
                *log = ops.log;
                for (const auto &r : out) ++closedSeen[int(r.outcome)];
                return recordLines(out);
            };
            const auto openRun = [&](bool reference, QStringList *log) {
                ScriptOps ops(seed);
                StoreRestore store;
                if (withStore)
                    store = [&](const ActionRecord &r) { ops.note(QStringLiteral("store %1").arg(r.priorClass)); return !ops.oneIn(6); };
                const auto out = reference ? Port11Reference::applyOpen(plan, &ops, store) : applyOpen(plan, &ops, store);
                *log = ops.log;
                for (const auto &r : out) ++openSeen[int(r.outcome)];
                return recordLines(out);
            };
            QStringList a, b;
            const QStringList was = closedRun(true, &a), now = closedRun(false, &b);
            QCOMPARE(b, a);
            QCOMPARE(now, was);
            const QStringList openWas = openRun(true, &a), openNow = openRun(false, &b);
            QCOMPARE(b, a);
            QCOMPARE(openNow, openWas);
        }
        qInfo() << "rustExecutorMatchesQt closed" << closedSeen << "open" << openSeen;
        QCOMPARE(closedSeen.size(), 10); // every outcome the closed-app flow can end with
        QCOMPARE(openSeen.size(), 8);
    }

    // Random sequences of disable, restore and recovery, each side with its own store and backend.
    void rustStartupMatchesQt()
    {
        using namespace Guard;
        for (int source = 0; source < 5; ++source)
            for (bool present : {false, true}) {
                StartupEntry e;
                e.source = StartupSource(source);
                e.present = present;
                const StartupPlan was = Port11Reference::planStartup(e), now = planStartup(e);
                QCOMPARE(now.reason, was.reason);
                QCOMPARE(now.actionable, was.actionable);
                QCOMPARE(now.managedByWindows, was.managedByWindows);
            }

        const auto card = [](const QString &id, const QString &exe, const QString &dir) {
            ProcInspect::CardRef c;
            c.id = id; c.name = id.toUpper(); c.exePath = exe; c.installDir = dir;
            return c;
        };
        const QVector<ProcInspect::CardRef> cards = {
            card("a", "C:\\Apps\\a.exe", ""), card("b", "", "C:\\Apps"), card("c", "C:\\apps\\c.EXE", ""),
            card("d", "C:\\Other\\d.exe", "C:\\Other")};
        const QStringList names = {"a", "b", "c", "d", "none"};
        const auto line = [](const StartupResult &r) {
            return QStringLiteral("%1|%2|%3|%4").arg(r.ok).arg(r.conflict).arg(int(r.verdict)).arg(r.message);
        };

        QRandomGenerator rng(13);
        QSet<QString> messages;
        for (int run = 0; run < 60; ++run) {
            QTemporaryDir dir;
            GuardStore storeA, storeB;
            PlainProtector protA, protB;
            QVERIFY(storeA.open(dir.path() + "/a.db", &protA));
            QVERIFY(storeB.open(dir.path() + "/b.db", &protB));
            ScriptBackend a, b;
            const quint32 seed = rng.generate();
            a.rng.seed(seed);
            b.rng.seed(seed);
            Port11Reference::Manager was(&storeA, &a);
            StartupManager now(&storeB, &b);
            // fewer cards in some runs, so that one, none and several matches all happen
            const auto some = cards.mid(rng.bounded(4), 1 + rng.bounded(4));
            for (int step = 0; step < 40; ++step) {
                const QString name = names[rng.bounded(names.size())];
                const auto source = StartupSource(rng.bounded(4) ? 0 : rng.bounded(5));
                const int what = rng.bounded(10);
                if (what < 3) {
                    const QString value = QString::number(rng.bounded(3));
                    a.values[name] = value;
                    b.values[name] = value;
                } else if (what < 6) {
                    const bool consent = rng.bounded(8);
                    const QString got = line(now.disable(source, name, some, consent));
                    QCOMPARE(got, line(was.disable(source, name, some, consent)));
                    messages.insert(got.section('|', 3).left(16));
                } else if (what < 9) {
                    const qint64 id = rng.bounded(8);
                    protA.broken = protB.broken = rng.bounded(10) == 0;
                    const QString got = line(now.restore(id));
                    QCOMPARE(got, line(was.restore(id)));
                    messages.insert(got.section('|', 3).left(16));
                    protA.broken = protB.broken = false;
                } else {
                    // an interrupted disable: a row left "planned"
                    LedgerEntry e;
                    e.cardId = "a"; e.name = name; e.location = "loc"; e.originalValue = "1"; e.originalHash = hashOf("1");
                    QCOMPARE(storeB.addPlanned(e, "m"), storeA.addPlanned(e, "m"));
                    QCOMPARE(now.recover(), was.recover());
                }
                QCOMPARE(b.log, a.log);
                QCOMPARE(b.values, a.values);
            }
            QCOMPARE(storeLines(storeB, dir.path() + "/b.db"), storeLines(storeA, dir.path() + "/a.db"));
        }
        qInfo() << "rustStartupMatchesQt messages seen" << messages.size() << messages.values();
        QVERIFY(messages.size() >= 14);
    }
};

QTEST_MAIN(CoreTest)
#include "core_test.moc"
