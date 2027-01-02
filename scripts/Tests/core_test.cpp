#include "shellintegration.h"
#include "appcore.h"
#include "relocate.h"
#include "httpfetch.h"
#include <QBuffer>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QMessageAuthenticationCode>
#include "appsettings.h"
#include "database.h"
#include "softwarescanner.h"
#include "runningapps.h"
#include "iconpack.h"
#include "procinspect.h"
#include "guardengine.h"
#include "guardstartup.h"
#include "rusttext.h"
#include <vector>
#include "itemmodel.h"
#include "browserdiscovery.h"
#include "pyhelper.h"
#include "hotkey.h"
#include "dockguard.h"
#include "tray.h"
#include "soundmanager.h"
#include <QMenu>
#include <QDir>
#include <QEventLoop>
#include <QTimer>

#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QCryptographicHash>
#include <QScopeGuard>
#include <QSettings>
#include <QTcpSocket>
#include <QTcpServer>
#include <QNetworkProxy>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QEventLoop>
#include <QTimer>
#include <QTemporaryFile>
#include <QtTest>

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
    void explorerEntriesAreAddedAndRemoved()
    {
        const QString key = QStringLiteral("HKEY_CURRENT_USER\\Software\\DocklyTest-shell");
        QTemporaryDir sendTo;
        const QString exe = QCoreApplication::applicationFilePath();
        QVERIFY(ShellIntegration::apply(true, exe, key, sendTo.path()));
        QSettings added(key, QSettings::NativeFormat);
        for (const char *type : {"*", "Directory"}) {
            const QString verb = QLatin1String(type) + QStringLiteral("/shell/Dockly");
            QCOMPARE(added.value(verb + "/MUIVerb").toString(), QStringLiteral("Add to Dockly"));
            QCOMPARE(added.value(verb + "/command/.").toString(),
                     QStringLiteral("\"%1\" \"%2\"").arg(QDir::toNativeSeparators(exe), QStringLiteral("%1")));
        }
        QVERIFY(QFile::exists(sendTo.filePath("Dockly.lnk")));
        QVERIFY(ShellIntegration::apply(false, exe, key, sendTo.path()));
        added.sync();
        QVERIFY(!added.contains("*/shell/Dockly/MUIVerb"));
        QVERIFY(!added.contains("Directory/shell/Dockly/MUIVerb"));
        QVERIFY(!QFile::exists(sendTo.filePath("Dockly.lnk")));
        QSettings(QStringLiteral("HKEY_CURRENT_USER\\Software"), QSettings::NativeFormat).remove("DocklyTest-shell");
    }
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
        QVERIFY(packagedAppExe("shell:AppsFolder\\Not.A.Real.Package_0000000000000!App").isEmpty());
        QVERIFY(packagedAppExe("C:\\Apps\\a.exe").isEmpty());
        // a desktop browser listed in the Apps folder resolves to its program, so links can be handed to it
        if (packagedAppExists("shell:AppsFolder\\Chrome"))
            QVERIFY(packagedAppExe("shell:AppsFolder\\Chrome").endsWith("chrome.exe", Qt::CaseInsensitive));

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

    // A site's downloaded icon wins over the letter tile in every theme; the tile is only for a
    // site whose icon is missing or unreadable.
    void websiteIconBeatsLetterTile()
    {
        const QString file = m_dir.path() + "/icons/cached-icon.invalid.png";
        const auto corner = [this] { // inside the tile, away from its letter; this call is never cached
            return core->pixmapForNew(LH::Web, "https://cached-icon.invalid", "Cached", 64).toImage().pixelColor(32, 8);
        };
        const QColor tile = corner(); // no icon yet
        QVERIFY(tile.alpha() > 0);
        QVERIFY(tile != QColor(Qt::red));

        QImage red(128, 128, QImage::Format_RGB32);
        red.fill(Qt::red);
        QVERIFY(red.save(file, "PNG"));
        for (const char *theme : {"light", "dark"}) {
            for (const char *palette : {"ocean", "forest"}) {
                core->settings()->set("theme", theme);
                core->settings()->set("palette", palette);
                QCOMPARE(corner(), QColor(Qt::red));
            }
        }

        QFile broken(file);
        QVERIFY(broken.open(QIODevice::WriteOnly | QIODevice::Truncate));
        broken.write("<html>not an image</html>");
        broken.close();
        QCOMPARE(corner(), tile);
        QVERIFY(QFile::remove(file));
    }

    // A lookup that ends without any icon (here: every request fails) is made again later, not
    // forgotten until the next start. A local stand-in proxy keeps the test off the network.
    void failedIconLookupIsRetried()
    {
        QTcpServer proxy;
        QVERIFY(proxy.listen(QHostAddress::LocalHost));
        int lookups = 0;
        connect(&proxy, &QTcpServer::newConnection, &proxy, [&] {
            while (QTcpSocket *c = proxy.nextPendingConnection()) {
                connect(c, &QTcpSocket::readyRead, c, [c, &lookups] {
                    if (c->readAll().startsWith("CONNECT retry-icon.invalid:"))
                        ++lookups;
                    c->write("HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    c->disconnectFromHost();
                });
            }
        });
        const QNetworkProxy before = QNetworkProxy::applicationProxy();
        QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", proxy.serverPort()));
        const auto restore = qScopeGuard([before] { QNetworkProxy::setApplicationProxy(before); });

        const QString id = core->addItem(LH::Web, "Retry", "https://retry-icon.invalid");
        QVERIFY(!core->pixmapOriginal(id, 64).isNull()); // starts the first lookup
        QTRY_VERIFY_WITH_TIMEOUT(lookups > 0, 5000);
        QTest::qWait(1000); // let the first lookup finish
        const int first = lookups;
        QTRY_VERIFY_WITH_TIMEOUT(lookups > first, 25000); // the second try
        core->removeItem(id);
    }

    // Changing one item's icon evicts only that item's cached pictures (RAM and disk). The other
    // item's PNG stays where it was: a single change no longer wipes the whole cache.
    void iconEvictionTouchesOnlyTheChangedItem()
    {
        const QString pixDir = m_dir.path() + "/cache/pix3";
        const auto pngFor = [&](const QString &key) {
            const qsizetype bar = key.lastIndexOf('|');
            return pixDir + '/' + QString::fromLatin1(QCryptographicHash::hash(key.left(bar).toUtf8(), QCryptographicHash::Sha1).toHex())
                   + '-' + key.mid(bar + 1) + ".png";
        };
        QImage red(32, 32, QImage::Format_RGB32);
        red.fill(Qt::red);
        const QString png = m_dir.path() + "/evict-red.png";
        QVERIFY(red.save(png, "PNG"));

        const QString a = core->addItem(LH::Web, "EvictA", "https://evict-a.invalid");
        const QString b = core->addItem(LH::Web, "EvictB", "https://evict-b.invalid");
        QVERIFY(core->setItemIcon(a, png));
        QVERIFY(core->setItemIcon(b, png));
        QVERIFY(!core->pixmapFor(a, 48).isNull()); // stores "a|48" in RAM and on disk
        QVERIFY(!core->pixmapFor(b, 48).isNull());
        QTRY_VERIFY(QFile::exists(pngFor(a + "|48")));
        QTRY_VERIFY(QFile::exists(pngFor(b + "|48")));

        // a size saved by an earlier run, which this run never loaded, has to go too
        QVERIFY(red.save(pngFor(a + "|110"), "PNG"));
        QVERIFY(core->setItemIcon(a, png)); // only a's entries go
        QTRY_VERIFY(!QFile::exists(pngFor(a + "|48")));
        QVERIFY(!QFile::exists(pngFor(a + "|110")));
        QVERIFY(QFile::exists(pngFor(b + "|48")));
        QVERIFY(!core->pixmapFor(b, 48).isNull());
        core->removeItem(a);
        core->removeItem(b);
    }

    // Several icon changes for one item in quick succession (possibly within the same millisecond)
    // must each succeed, and each must store a different file, so no copy can collide with the last.
    void setItemIconTwiceInQuickSuccession()
    {
        const QString id = core->addItem(LH::Web, "QuickIcon", "https://quick-icon.invalid");
        QImage red(32, 32, QImage::Format_RGB32);
        red.fill(Qt::red);
        const QString png = m_dir.path() + "/quick-red.png";
        QVERIFY(red.save(png, "PNG"));

        QString previous;
        for (int i = 0; i < 20; ++i) {
            QVERIFY(core->setItemIcon(id, png));
            const QString stored = core->item(id).icon;
            QVERIFY(!stored.isEmpty());
            QVERIFY(stored != previous);
            QVERIFY(QFile::exists(stored));
            previous = stored;
        }
        core->removeItem(id);
    }

    // Relocate::find: installed programs first, then the disk; anything doubtful is only offered.
    void relocateFindsMovedProgramsAndFolders()
    {
        QTemporaryDir tmp;
        const auto make = [&](const QString &rel) {
            const QString path = tmp.path() + '/' + rel;
            QDir().mkpath(QFileInfo(path).path());
            QFile f(path);
            if (f.open(QIODevice::WriteOnly))
                f.write("x");
            return path;
        };
        Relocate::Request r;
        r.program = true;
        r.roots = {tmp.path() + "/disk"};

        // a renamed exe is found through the installed program's name
        const QString renamed = make("apps/code/code-desktop.exe");
        r.name = "Code";
        r.oldTarget = tmp.path() + "/apps/code/Code.exe";
        r.apps = {{"Code", renamed, tmp.path() + "/apps/code"}};
        Relocate::Result res = Relocate::find(r);
        QVERIFY(res.certain);
        QCOMPARE(res.paths.value(0), renamed);

        // a card that pointed at an installer is offered the program, and asked about
        const QString app = make("vendor/drive/drive.exe");
        const QString setup = make("vendor/drive/2.0/drivesetup.exe");
        r.name = "Microsoft Drive";
        r.oldTarget = tmp.path() + "/vendor/drive/1.0/drivesetup.exe";
        r.apps = {{"Microsoft Drive", setup, tmp.path() + "/vendor/drive/2.0"},
                  {"Drive", app, tmp.path() + "/vendor/drive"}};
        res = Relocate::find(r);
        QVERIFY(!res.certain);
        QCOMPARE(res.paths.value(0), app);

        // two copies on disk: offered, never chosen
        make("disk/a/tool.exe");
        make("disk/b/tool.exe");
        r.name = "Tool";
        r.oldTarget = tmp.path() + "/gone/tool.exe";
        r.apps.clear();
        res = Relocate::find(r);
        QVERIFY(!res.certain);
        QCOMPARE(res.paths.size(), 2);

        // a folder card finds a folder, not a file of the same name
        QDir().mkpath(tmp.path() + "/disk/moved/Photos");
        make("disk/c/Photos");
        r.program = false;
        r.folder = true;
        r.oldTarget = tmp.path() + "/disk/old/Photos"; // moved inside the searched tree: sure
        res = Relocate::find(r);
        QVERIFY(res.certain);
        QCOMPARE(res.paths, QStringList{tmp.path() + "/disk/moved/Photos"});
        r.oldTarget = tmp.path() + "/gone/Photos"; // from elsewhere, and the search stopped early: asked
        res = Relocate::find(r);
        QVERIFY(!res.certain);
        QCOMPARE(res.paths.size(), 1);
    }

    // "Locate Again" walks the disk off the UI thread and reports through relocateFinished. A file
    // moved under the item's old parent is found and the item is fixed; a missing file reports false
    // and leaves the target alone.
    void locateAgainReportsItsResultBySignal()
    {
        const QString wanted = "dockly-relocate-probe.exe";
        const QString moved = m_dir.path() + "/relocate-moved/" + wanted;
        QVERIFY(QDir().mkpath(m_dir.path() + "/relocate-moved"));
        QFile f(moved);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("probe");
        f.close();

        const QString oldPath = m_dir.path() + "/relocate-old/" + wanted; // the old folder does not exist
        const QString id = core->addItem(LH::Software, "Probe", oldPath);
        QVERIFY(!id.isEmpty());
        QSignalSpy done(core, &AppCore::relocateFinished);
        QVERIFY(core->autoRelocate(id));
        QVERIFY(done.wait(15000));
        QCOMPARE(done.count(), 1);
        QCOMPARE(done.first().at(0).toString(), id);
        QVERIFY(done.first().at(1).toBool());
        QCOMPARE(QFileInfo(core->item(id).target).absoluteFilePath().toLower(),
                 QFileInfo(moved).absoluteFilePath().toLower());

        const QString missing = m_dir.path() + "/relocate-none/dockly-no-such-probe-zz.exe";
        const QString gone = core->addItem(LH::Software, "Gone", missing);
        QVERIFY(!gone.isEmpty());
        QSignalSpy none(core, &AppCore::relocateFinished);
        QVERIFY(core->autoRelocate(gone));
        QVERIFY(none.wait(15000));
        QCOMPARE(none.count(), 1);
        QCOMPARE(none.first().at(0).toString(), gone);
        QVERIFY(!none.first().at(1).toBool());
        QCOMPARE(QFileInfo(core->item(gone).target).absoluteFilePath().toLower(),
                 QFileInfo(missing).absoluteFilePath().toLower());

        const QString web = core->addItem(LH::Web, "NoLocate", "https://relocate-web.invalid");
        QVERIFY(!core->autoRelocate(web)); // web links are never searched for
        core->removeItem(id);
        core->removeItem(gone);
        core->removeItem(web);
    }

    // An .ico usually lists its smallest size first; the card wants the largest.
    void iconFileGivesItsLargestSize()
    {
        QByteArray header, data;
        QDataStream out(&header, QIODevice::WriteOnly);
        out.setByteOrder(QDataStream::LittleEndian);
        const int sizes[] = {16, 128, 32};
        out << quint16(0) << quint16(1) << quint16(3);
        for (int px : sizes) {
            QImage img(px, px, QImage::Format_ARGB32);
            img.fill(Qt::red);
            QByteArray png;
            QBuffer buffer(&png);
            QVERIFY(buffer.open(QIODevice::WriteOnly) && img.save(&buffer, "PNG"));
            out << quint8(px) << quint8(px) << quint8(0) << quint8(0) << quint16(1) << quint16(32)
                << quint32(png.size()) << quint32(6 + 3 * 16 + data.size());
            data += png;
        }
        QCOMPARE(AppCore::largestImage(header + data).width(), 128);
        QVERIFY(AppCore::largestImage("<html>no icon</html>").isNull());
    }

    // Site-icon lookups: https first, then http, each at the card's own port when it has a
    // non-default one. No network needed: only the addresses are checked.
    void faviconSitesFollowSchemeAndPort()
    {
        auto urls = [](const QList<QUrl> &list) {
            QStringList out;
            for (const QUrl &u : list)
                out << u.toString();
            return out;
        };
        // no port: default ports, https before http
        QCOMPARE(urls(AppCore::faviconSites(QUrl("https://example.com/a/b?q=1"))),
                 (QStringList{"https://example.com/", "http://example.com/"}));
        QCOMPARE(urls(AppCore::faviconSites(QUrl("http://example.com/login"))),
                 (QStringList{"https://example.com/", "http://example.com/"}));
        // a custom port is kept for both schemes
        QCOMPARE(urls(AppCore::faviconSites(QUrl("http://192.168.1.5:8080/x"))),
                 (QStringList{"https://192.168.1.5:8080/", "http://192.168.1.5:8080/"}));
        QCOMPARE(urls(AppCore::faviconSites(QUrl("https://host.local:8443"))),
                 (QStringList{"https://host.local:8443/", "http://host.local:8443/"}));
        // the default port written out is the same as no port
        QCOMPARE(urls(AppCore::faviconSites(QUrl("http://example.com:80/"))),
                 (QStringList{"https://example.com/", "http://example.com/"}));
        QCOMPARE(urls(AppCore::faviconSites(QUrl("https://example.com:443/"))),
                 (QStringList{"https://example.com/", "http://example.com/"}));
        // no host, nothing to ask
        QVERIFY(AppCore::faviconSites(QUrl("file:///C:/x")).isEmpty());
        QVERIFY(AppCore::faviconSites(QUrl("")).isEmpty());
    }

    // The downloader behind site icons: follows a redirect, reports the status and final address,
    // and answers status 0 when nothing listens.
    void httpGetFollowsRedirectsAndReportsFailure()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            while (QTcpSocket *c = server.nextPendingConnection()) {
                connect(c, &QTcpSocket::readyRead, c, [c] {
                    c->write(c->readAll().startsWith("GET /old ")
                                 ? "HTTP/1.1 302 Found\r\nLocation: /new\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
                                 : "HTTP/1.1 200 OK\r\nContent-Length: 5\r\nConnection: close\r\n\r\nhello");
                    c->disconnectFromHost();
                });
            }
        });
        const QString base = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
        HttpResult got;
        bool done = false;
        const auto keep = [&](const HttpResult &r) { got = r; done = true; };
        httpGet(QUrl(base + "/old"), "test", this, keep);
        QTRY_VERIFY_WITH_TIMEOUT(done, 20000);
        QCOMPARE(got.status, 200);
        QCOMPARE(got.body, QByteArray("hello"));
        QCOMPARE(got.url.path(), QString("/new"));
        QVERIFY(!got.truncated);

        server.close();
        done = false;
        httpGet(QUrl(base + "/new"), "test", this, keep);
        QTRY_VERIFY_WITH_TIMEOUT(done, 40000);
        QCOMPARE(got.status, 0);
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

        // dropped on the dock: what the library already holds is pinned, not duplicated
        QSignalSpy said(core, &AppCore::message);
        const QStringList again = {drop.at(2), d + "/does-not-exist.pdf"};
        const QString notes = core->queryIds(LH::ModeCategory, LH::Document, "notes.txt", {}).value(0);
        QVERIFY(!core->queryIds(LH::ModeFavorites, LH::AllCategories, {}, {}).contains(notes));
        QCOMPARE(core->addDropped(again, -1, true), 0);
        QVERIFY(core->queryIds(LH::ModeFavorites, LH::AllCategories, {}, {}).contains(notes));
        QCOMPARE(core->queryIds(LH::ModeCategory, LH::Document, "notes.txt", {}).size(), 1);
        QCOMPARE(said.last().at(1).toInt(), int(LH::AttentionMessage)); // the missing file is reported
        QCOMPARE(core->addDropped({drop.at(2)}, -1, true), 0);
        QCOMPARE(said.last().at(0).toString(), QString("Already on the dock."));
    }

    void droppedFoldersAndDotFilesKeepTheirNames()
    {
        const QString d = m_dir.path() + "/any-type";
        QVERIFY(QDir().mkpath(d + "/songs.mp3"));
        QFile dot(d + "/.gitignore");
        QVERIFY(dot.open(QIODevice::WriteOnly));
        dot.close();
        QCOMPARE(core->addDropped({d + "/songs.mp3", d + "/.gitignore"}), 2);
        auto named = [&](const QString &needle) {
            return core->itemInfo(core->queryIds(LH::ModeCategory, LH::AllCategories, needle, {}).value(0));
        };
        QCOMPARE(named("songs.mp3").value("name").toString(), QString("songs.mp3")); // a folder, not media
        QCOMPARE(named(".gitignore").value("name").toString(), QString(".gitignore"));

        // a bare name must not reach into the working folder
        const QString before = QDir::currentPath();
        QVERIFY(QDir::setCurrent(d));
        const int added = core->addDropped({".gitignore"});
        QVERIFY(QDir::setCurrent(before));
        QCOMPARE(added, 0);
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

    // R-27: the pointer poll must stop while the dock is off and restart when it is turned on
    void dockGuardPollsOnlyWhileDockIsOn()
    {
        DockGuard g;
        QVERIFY(g.polling()); // default: a dock that has not been told otherwise is polled
        QSignalSpy spy(&g, &DockGuard::pollingChanged);
        g.setPolling(false);
        QVERIFY(!g.polling());
        QCOMPARE(spy.count(), 1);
        g.setPolling(false); // no change, no signal
        QCOMPARE(spy.count(), 1);
        g.setPolling(true);
        QVERIFY(g.polling());
        QCOMPARE(spy.count(), 2);
        g.setPolling(true);
        QCOMPARE(spy.count(), 2);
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

    void deckSiteLinksFollowTheSiteFlag()
    {
        // a site-group link is greyed out in the picker until its site allows placing its links
        Sites *s = core->sites();
        QVERIFY(s->saveSite({{"name", "Deck site"}, {"hosts", "deck-site.example"}, {"groupBy", "none"}}));
        auto siteRow = [&]() {
            for (const QVariant &v : s->list())
                if (v.toMap().value("name").toString() == "Deck site")
                    return v.toMap();
            return QVariantMap();
        };
        const QString siteId = siteRow().value("id").toString();
        QVERIFY(!siteId.isEmpty());
        QVERIFY(!siteRow().value("placeLinks").toBool()); // the flag is off by default

        const QString a = core->addItem(LH::Web, "deck site a", "https://deck-site.example/a");
        const QString b = core->addItem(LH::Web, "deck site b", "https://deck-site.example/b");
        const QString col = core->createCollection("Deck site group");
        core->addToCollection(col, {a, b});
        const QString tab = core->createDeckTab("Site tab", "", 0);
        QVERIFY(!tab.isEmpty());
        auto row = [&](const QString &id) {
            for (const QVariant &v : core->placementCandidates())
                if (v.toMap().value("id").toString() == id)
                    return v.toMap();
            return QVariantMap();
        };

        // flag off: greyed, listed under its site, and refused by placeItems
        QVERIFY(!core->isPlaceable(a));
        QVERIFY(row(a).value("grouped").toBool());
        QCOMPARE(row(a).value("siteId").toString(), siteId);
        QCOMPARE(row(a).value("site").toString(), QString("Deck site"));
        QCOMPARE(core->placeItems({a}, tab).value("placed").toInt(), 0);
        QCOMPARE(core->placementTab(a), QString());

        // flag on: the links become placeable, one by one; the site and its group are never placed
        QVERIFY(s->saveSite({{"id", siteId}, {"name", "Deck site"}, {"hosts", "deck-site.example"},
                             {"groupBy", "none"}, {"placeLinks", true}}));
        QVERIFY(siteRow().value("placeLinks").toBool());
        QVERIFY(core->isPlaceable(a));
        QVERIFY(core->isPlaceable(b));
        QVERIFY(!row(a).value("grouped").toBool());
        QCOMPARE(row(a).value("siteId").toString(), siteId);
        QCOMPARE(core->placeItems({a, b}, tab).value("placed").toInt(), 2);
        QCOMPARE(core->placementTab(a), tab);
        QCOMPARE(core->placedIn(tab).size(), 2);
        QVERIFY(!core->isPlaceable(col));
        // placed links leave their site's view: they show only in the Deck tab
        QVERIFY(s->viewIds(siteIndex(s, siteId), {}).isEmpty());
        QVERIFY(s->groups(siteIndex(s, siteId)).isEmpty()); // groups left empty disappear from the site

        // un-placing returns the link to its site's view and groups
        core->unplaceItem(a);
        QVERIFY(s->viewIds(siteIndex(s, siteId), {}).contains(a));
        QCOMPARE(core->placementTab(a), QString());
        QCOMPARE(core->placeItems({a}, tab).value("placed").toInt(), 1);
        QVERIFY(s->viewIds(siteIndex(s, siteId), {}).isEmpty());

        // the rule is read back per site: turning the flag off greys the links again
        QVERIFY(s->saveSite({{"id", siteId}, {"name", "Deck site"}, {"hosts", "deck-site.example"},
                             {"groupBy", "none"}, {"placeLinks", false}}));
        QVERIFY(!core->isPlaceable(b));
        QVERIFY(row(b).value("grouped").toBool());

        core->deleteDeckTab(tab);
        s->removeSite(siteId);
    }

    void deckTabPlacements()
    {
        // placements hide a resource from its built-in list and never change the resource itself
        const QString app = core->addItem(LH::Software, "deck app", m_realFile.fileName());
        const QString web = core->addItem(LH::Web, "deck web", "https://deck-web.example");
        const QString grouped = core->addItem(LH::Web, "deck grouped", "https://deck-grouped.example");
        const QString col = core->createCollection("Deck group");
        core->addToCollection(col, {grouped});
        const QString tab1 = core->createDeckTab("Tab one", "", 0);
        const QString tab2 = core->createDeckTab("Tab two", "", 0);
        QVERIFY(!tab1.isEmpty());
        QVERIFY(!tab2.isEmpty());
        QCOMPARE(core->deckTabs().size(), 2);
        QVERIFY(core->isPlaceable(web));
        QVERIFY(!core->isPlaceable(grouped)); // site-grouped link: shown disabled in the picker
        QVERIFY(!core->isPlaceable(col));      // collections are not placeable

        const QVariantMap placed = core->placeItems({app, web, grouped}, tab1);
        QCOMPARE(placed.value("placed").toInt(), 2);
        QCOMPARE(placed.value("skipped").toInt(), 1);
        QCOMPARE(core->placementTab(app), tab1);
        QCOMPARE(core->placementTab(grouped), QString());
        // picker states: here (tab), other (tab), grouped (disabled), free
        auto row = [&](const QString &id) {
            for (const QVariant &v : core->placementCandidates())
                if (v.toMap().value("id").toString() == id)
                    return v.toMap();
            return QVariantMap();
        };
        QCOMPARE(row(app).value("tabId").toString(), tab1);
        QVERIFY(row(grouped).value("grouped").toBool());
        QVERIFY(!row(web).value("grouped").toBool());
        QCOMPARE(row(web).value("cat").toInt(), int(LH::Web));
        QVERIFY(row(web).value("tabId").toString() == tab1);

        // hidden from the built-in lists, but still in the tab and found by search
        QVERIFY(!core->queryIds(LH::ModeCategory, LH::Software, {}, {}, {}, true).contains(app));
        QVERIFY(core->queryIds(LH::ModeCategory, LH::Software, {}, {}, {}, false).contains(app)); // internal callers keep it
        QVERIFY(!core->queryIds(LH::ModeCategory, LH::Web, {}, {}, {}, true).contains(web));
        QVERIFY(core->queryIds(LH::ModeCategory, LH::Web, "deck-web", {}, {}, true).contains(web));
        QCOMPARE(core->queryIds(LH::ModeDeckTab, LH::AllCategories, {}, tab1).size(), 2);

        // move between tabs: one placement, the old tab loses it
        core->placeItems({app}, tab2);
        QCOMPARE(core->placementTab(app), tab2);
        QCOMPARE(core->placedIn(tab1), QStringList{web});
        QCOMPARE(core->placedIn(tab2), QStringList{app});

        // remove placement: the resource returns to its built-in list
        core->unplaceItem(app);
        QVERIFY(core->queryIds(LH::ModeCategory, LH::Software, {}, {}, {}, true).contains(app));

        // delete tab: placements go, resources stay
        core->deleteDeckTab(tab1);
        QCOMPARE(core->placementTab(web), QString());
        QVERIFY(core->item(web).id.size() > 0);
        QVERIFY(core->queryIds(LH::ModeCategory, LH::Web, {}, {}, {}, true).contains(web));

        // deleting the resource cascades the placement
        core->placeItems({app}, tab2);
        core->removeItem(app);
        QCOMPARE(core->placedIn(tab2).size(), 0);
        QVERIFY(core->item(app).id.isEmpty());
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

    void hotkeyLabelOnlyForARegisteredShortcut()
    {
        // F23 combinations are on no keyboard, so nothing else should own them
        const QString seq = "Ctrl+Alt+Shift+F23";
        GlobalHotkey first(0x7001), second(0x7002);
        QCOMPARE(first.label(), QString());
        QVERIFY(first.setSequence(seq));
        QCOMPARE(first.label(), seq);
        QVERIFY(!second.setSequence(seq)); // taken: must not be advertised
        QCOMPARE(second.label(), QString());
        QVERIFY(second.setSequence("Meta+Ctrl+Shift+F23"));
        QCOMPARE(second.label(), QString("Win+Ctrl+Shift+F23"));
        QVERIFY(first.setSequence(QString())); // "None" in Settings
        QCOMPARE(first.label(), QString());
    }

    void trayMenuShowsTheActiveShortcuts()
    {
        const auto trayTexts = [] {
            QStringList texts;
            for (QWidget *w : QApplication::topLevelWidgets())
                if (auto *m = qobject_cast<QMenu *>(w))
                    for (QAction *a : m->actions())
                        if (!a->isSeparator())
                            texts << a->text();
            return texts;
        };
        const QStringList plain = {"Quick launcher\tAlt+Q", "Show dock\tAlt+D", "Manage Dockly...\tAlt+O", "Quit\tAlt+X"};
        core->setActiveShortcuts({}, {});
        TrayController tray(core);
        QCOMPARE(trayTexts(), plain);
        core->setActiveShortcuts("Alt+Space", "Ctrl+Alt+D");
        QCOMPARE(trayTexts(), QStringList({QString::fromUtf8("Quick launcher\tAlt+Space  \xc2\xb7  Alt+Q"),
                                           QString::fromUtf8("Show dock\tCtrl+Alt+D  \xc2\xb7  Alt+D"),
                                           "Manage Dockly...\tAlt+O", "Quit\tAlt+X"}));
        core->setActiveShortcuts({}, {});
        QCOMPARE(trayTexts(), plain);
    }

    void trayMenuShortcutsWorkOnlyWhileItIsOpen()
    {
        TrayController tray(core);
        QMenu *menu = nullptr;
        for (QWidget *w : QApplication::topLevelWidgets())
            if (auto *m = qobject_cast<QMenu *>(w))
                menu = m;
        QVERIFY(menu);
        QSignalSpy dock(&tray, &TrayController::dockRequested);
        QSignalSpy show(&tray, &TrayController::showRequested);
        QSignalSpy quit(&tray, &TrayController::quitRequested);

        menu->popup(QPoint(100, 100));
        QTest::keyClick(menu, Qt::Key_Alt);
        QVERIFY(menu->isVisible()); // Alt alone leaves it open
        QTest::keyClick(menu, Qt::Key_D);                       // without Alt: nothing
        QTest::keyClick(menu, Qt::Key_D, Qt::ControlModifier);  // other modifier: nothing
        QCOMPARE(dock.count(), 0);
        QTest::keyClick(menu, Qt::Key_D, Qt::AltModifier);
        QCOMPARE(dock.count(), 1);
        QVERIFY(!menu->isVisible());

        menu->popup(QPoint(100, 100));
        QTest::keyClick(menu, Qt::Key_O, Qt::AltModifier);
        QCOMPARE(show.count(), 1);
        menu->popup(QPoint(100, 100));
        QTest::keyClick(menu, Qt::Key_X, Qt::AltModifier);
        QCOMPARE(quit.count(), 1);

        // closed menu: its keys mean nothing anywhere else
        QWidget other;
        other.show();
        QTest::keyClick(&other, Qt::Key_D, Qt::AltModifier);
        QCOMPARE(dock.count(), 1);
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

    void nonAsciiSearchIgnoresCase()
    {
        const QString cyr = core->addItem(LH::Web, "Привет Мир", "https://cyr.example");
        const QString acc = core->addItem(LH::Web, "Élan Café", "https://acc.example");
        QVERIFY(!cyr.isEmpty() && !acc.isEmpty());
        auto found = [&](const char *needle) {
            return core->queryIds(LH::ModeCategory, LH::Web, QString::fromUtf8(needle), {});
        };
        QVERIFY(found("привет").contains(cyr));          // lower-case query, capitalised name
        QVERIFY(found("ПРИВЕТ МИР").contains(cyr));       // upper-case query
        QVERIFY(found("мир").contains(cyr));
        QVERIFY(found("élan").contains(acc));             // accented capital vs lower-case query
        QVERIFY(found("CAFÉ").contains(acc));
        QVERIFY(found("cyr.example").contains(cyr));      // ASCII still works
        QVERIFY(!found("привет").contains(acc));
        QCOMPARE(found("пока").size(), 0);
        QCOMPARE(found("*").size(), 0);                    // wildcard characters stay literal
        QCOMPARE(found("[").size(), 0);
    }

    void urlsWithSpacesAndBracesAreValid()
    {
        const QString spaced = core->addItem(LH::Web, "spaced", "https://example.com/my page");
        const QString braces = core->addItem(LH::Web, "braces", "https://example.com/a{b}?q=[1]&x=\"y\"");
        const QString unicode = core->addItem(LH::Web, "unicode", "https://example.com/Привет");
        const QString badHost = core->addItem(LH::Web, "bad host", "https://exa mple.com/path");
        QVERIFY(!spaced.isEmpty() && !braces.isEmpty() && !unicode.isEmpty() && !badHost.isEmpty());
        QCOMPARE(core->item(spaced).status, LH::Normal);
        QCOMPARE(core->item(braces).status, LH::Normal);
        QCOMPARE(core->item(unicode).status, LH::Normal);
        QCOMPARE(core->item(badHost).status, LH::Warning); // the host itself is still checked strictly
        QCOMPARE(core->item(spaced).target, QString("https://example.com/my page")); // stored text is unchanged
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

    // Chromium: every profile is read (not only Default), through the Python helper
    void bookmarksAreParsedFromChromeFormat()
    {
        if (PyHelper::interpreter().isEmpty())
            QSKIP("no Python on this machine");

        QTemporaryDir localApp;
        const QString data = localApp.path() + "/Google/Chrome/User Data";
        QVERIFY(QDir().mkpath(data + "/Default"));
        QVERIFY(QDir().mkpath(data + "/Profile 1"));
        QVERIFY(QDir().mkpath(data + "/Guest Profile")); // not a profile folder: ignored
        const auto writeFile = [](const QString &path, const QByteArray &bytes) {
            QFile f(path);
            return f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size();
        };
        QVERIFY(writeFile(data + "/Default/Bookmarks",
                          "{\"roots\":{\"bookmark_bar\":{\"name\":\"Bookmarks bar\",\"type\":\"folder\",\"children\":["
                          "{\"name\":\"Qt\",\"type\":\"url\",\"url\":\"https://qt.io\"},"
                          "{\"name\":\"Dev\",\"type\":\"folder\",\"children\":["
                          "{\"name\":\"Docs\",\"type\":\"url\",\"url\":\"https://doc.qt.io\"},"
                          "{\"name\":\"Bad\",\"type\":\"url\",\"url\":\"javascript:alert(1)\"}]}]},"
                          "\"other\":{\"name\":\"Other\",\"type\":\"folder\",\"children\":[]}}}"));
        QVERIFY(writeFile(data + "/Profile 1/Bookmarks",
                          "{\"roots\":{\"bookmark_bar\":{\"name\":\"Bookmarks bar\",\"type\":\"folder\",\"children\":["
                          "{\"name\":\"Work\",\"type\":\"url\",\"url\":\"https://work.example\"}]}}}"));
        QVERIFY(writeFile(data + "/Local State",
                          "{\"profile\":{\"info_cache\":{\"Profile 1\":{\"name\":\"Work\"}}}}"));
        QVERIFY(writeFile(data + "/Guest Profile/Bookmarks", "{\"roots\":{}}"));

        const QByteArray before = qgetenv("LOCALAPPDATA");
        const auto restore = qScopeGuard([before] { qputenv("LOCALAPPDATA", before); });
        qputenv("LOCALAPPDATA", localApp.path().toLocal8Bit());

        Connectors *cn = core->connectors();
        QVERIFY(cn->installedBrowsers().contains("chrome"));
        QSignalSpy spy(cn, &Connectors::browserReady);
        cn->fetchBrowser("chrome");
        QVERIFY(!spy.isEmpty() || spy.wait(30000));

        QCOMPARE(spy.first().at(0).toString(), QString("chrome"));
        QCOMPARE(spy.first().at(2).toString(), QString());
        const QVariantList list = spy.first().at(1).toList();
        QCOMPARE(list.size(), 3); // the javascript: bookmark is dropped; the profile folder is read
        QCOMPARE(list[0].toMap()["target"].toString(), QString("https://qt.io"));
        QCOMPARE(list[0].toMap()["sub"].toString(), QString("Default / Bookmarks bar"));
        QCOMPARE(list[1].toMap()["sub"].toString(), QString("Default / Bookmarks bar / Dev"));
        QCOMPARE(list[2].toMap()["target"].toString(), QString("https://work.example"));
        QCOMPARE(list[2].toMap()["sub"].toString(), QString("Work / Bookmarks bar"));
        QCOMPARE(spy.first().at(3).toInt(), 0);
        QCOMPARE(core->connectors()->addEntries(list), 3);
    }

    void userPluginsAreOffByDefaultAndStayInTheDataFolder()
    {
        QVERIFY(!core->settings()->boolean("pluginsEnabled"));
        QCOMPARE(PyHelper::pluginsFolder(QStringLiteral("C:/data/Dockly")), QString("C:/data/Dockly/plugins"));
        QCOMPARE(PyHelper::pluginsFolder(QString()), QString());

        // Gate: with the setting off nothing is started and the answer is immediate.
        QString gateError;
        bool gateCalled = false;
        PyHelper::runPlugin(this, QStringLiteral("C:/data/Dockly"), false, QStringLiteral("demo"),
                            [&](const PyHelper::Result &r) { gateCalled = true; gateError = r.error; });
        QVERIFY(gateCalled);
        QVERIFY(gateError.contains("turned off"));

        // Names are checked before anything runs, so "../" cannot reach another folder.
        for (const char *bad : {"../evil", "a/b", "", "Upper", ".hidden"}) {
            QString error;
            bool called = false;
            PyHelper::runPlugin(this, QStringLiteral("C:/data/Dockly"), true, QString::fromUtf8(bad),
                                [&](const PyHelper::Result &r) { called = true; error = r.error; });
            QVERIFY2(called, bad);
            QVERIFY2(error.contains("isn't valid"), bad);
        }
        QString noFolder;
        PyHelper::runPlugin(this, QString(), true, QStringLiteral("demo"),
                            [&](const PyHelper::Result &r) { noFolder = r.error; });
        QVERIFY(noFolder.contains("data folder"));

        // A real plugin from <data>/plugins runs through the helper, with the same JSON as the importers.
        if (PyHelper::interpreter().isEmpty())
            QSKIP("no Python on this machine");
        QTemporaryDir data;
        QVERIFY(QDir().mkpath(data.path() + "/plugins"));
        QFile plugin(data.path() + "/plugins/demo.py");
        QVERIFY(plugin.open(QIODevice::WriteOnly | QIODevice::Text));
        plugin.write("def entries():\n"
                     "    return [{'name': 'Qt', 'target': 'https://qt.io', 'sub': 'Plugin'},\n"
                     "            {'name': 'Js', 'target': 'javascript:alert(1)'}]\n");
        plugin.close();

        QEventLoop loop;
        PyHelper::Result got;
        bool finished = false;
        PyHelper::runPlugin(this, data.path(), true, QStringLiteral("demo"), [&](const PyHelper::Result &r) {
            got = r;
            finished = true;
            loop.quit();
        });
        if (!finished)
            QTimer::singleShot(30000, &loop, &QEventLoop::quit);
        loop.exec();
        QVERIFY(finished);
        QVERIFY2(got.error.isEmpty(), qPrintable(got.error));
        QCOMPARE(got.entries.size(), 1);
        QCOMPARE(got.entries[0].toMap()["target"].toString(), QString("https://qt.io"));
        QCOMPARE(got.entries[0].toMap()["sub"].toString(), QString("Plugin"));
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

    void hotkeyCheckRepliesAreValidated()
    {
        const auto ok = PyHelper::parseHotkeyCheck(
            "{\"v\":1,\"ok\":true,\"status\":\"CONFLICT\",\"local\":\"conflict\",\"shared\":\"not_checked\","
            "\"message\":\"Local check: CONFLICT\"}");
        QVERIFY(ok.ok);
        QCOMPARE(ok.status, QString("CONFLICT"));
        QVERIFY(ok.message.contains("CONFLICT"));
        // an unknown status, an empty message, another protocol version or junk is refused
        QVERIFY(!PyHelper::parseHotkeyCheck("{\"v\":1,\"ok\":true,\"status\":\"OWNED\",\"message\":\"x\"}").ok);
        QVERIFY(!PyHelper::parseHotkeyCheck("{\"v\":1,\"ok\":true,\"status\":\"AVAILABLE\",\"message\":\"\"}").ok);
        QVERIFY(!PyHelper::parseHotkeyCheck("{\"v\":2,\"ok\":true,\"status\":\"AVAILABLE\",\"message\":\"x\"}").ok);
        QVERIFY(!PyHelper::parseHotkeyCheck("not json").ok);
        QCOMPARE(PyHelper::parseHotkeyCheck("{\"v\":1,\"ok\":false,\"error\":\"Nope\"}").error, QString("Nope"));
        // an overlong message is cut, not rejected
        const auto cut = PyHelper::parseHotkeyCheck(QByteArray("{\"v\":1,\"ok\":true,\"status\":\"UNKNOWN\",\"message\":\"")
                                                    + QByteArray(900, 'm') + "\"}");
        QVERIFY(cut.ok);
        QCOMPARE(cut.message.size(), 600);
    }

    // The real helper: Dockly's Python runs components/hotkey_guard (local check only) and returns its verdict.
    void hotkeyCheckRunsTheLocalGuard()
    {
        if (PyHelper::interpreter().isEmpty())
            QSKIP("no Python on this machine (set DOCKLY_PYTHON)");
        QVERIFY(!PyHelper::scriptNamed("dockly_hotkey.py").isEmpty());

        QObject owner;
        QEventLoop loop;
        PyHelper::HotkeyCheck got;
        bool called = false;
        PyHelper::checkHotkey(&owner, "Ctrl+Alt+Shift+F12", [&](const PyHelper::HotkeyCheck &r) {
            got = r;
            called = true;
            loop.quit();
        });
        QTimer::singleShot(40000, &loop, &QEventLoop::quit);
        loop.exec();
        QVERIFY2(called, "the hotkey check never answered");
        QVERIFY2(got.ok, qPrintable(got.error));
        QVERIFY(got.status == "AVAILABLE" || got.status == "CONFLICT" || got.status == "SYSTEM_RESERVED"
                || got.status == "POTENTIAL_CONFLICT" || got.status == "UNKNOWN");
        // the shared registry is off by default: the answer says so, apart from the local verdict
        QVERIFY(got.message.contains("Shared registry: not checked (off by default)."));
        QVERIFY(got.message.contains("Local check:"));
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

    // 20000 long Hindi titles once made a reply over the size limit, so nothing was listed at all
    void aHugeFirefoxImportIsNotRefused()
    {
        if (PyHelper::interpreter().isEmpty())
            QSKIP("no Python on this machine");

        QTemporaryDir appData;
        const QString root = appData.path() + "/Mozilla/Firefox";
        QVERIFY(QDir().mkpath(root + "/Profiles/big.default"));
        QFile ini(root + "/profiles.ini");
        QVERIFY(ini.open(QIODevice::WriteOnly));
        ini.write("[Profile0]\nName=default\nIsRelative=1\nPath=Profiles/big.default\n");
        ini.close();

        constexpr int kCount = 20000;
        const QString title(280, QChar(0x0939)); // Devanagari letter ha
        {
            QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "ff_big");
            db.setDatabaseName(root + "/Profiles/big.default/places.sqlite");
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec("CREATE TABLE moz_places (id INTEGER PRIMARY KEY, url TEXT)"));
            QVERIFY(q.exec("CREATE TABLE moz_bookmarks (id INTEGER PRIMARY KEY, type INTEGER, fk INTEGER,"
                           " parent INTEGER, position INTEGER, title TEXT, guid TEXT)"));
            QVERIFY(db.transaction());
            QVERIFY(q.exec("INSERT INTO moz_bookmarks VALUES (1,2,NULL,0,0,'','root________'),"
                           "(2,2,NULL,1,0,'toolbar','toolbar_____')"));
            QSqlQuery place(db), mark(db);
            QVERIFY(place.prepare("INSERT INTO moz_places VALUES (?,?)"));
            QVERIFY(mark.prepare("INSERT INTO moz_bookmarks VALUES (?,1,?,2,?,?,?)"));
            for (int i = 0; i < kCount; ++i) {
                place.addBindValue(i + 1);
                place.addBindValue(QString("https://big.example/%1/%2").arg(i).arg(QString(190, 'p')));
                QVERIFY(place.exec());
                mark.addBindValue(i + 3);
                mark.addBindValue(i + 1);
                mark.addBindValue(i);
                mark.addBindValue(title);
                mark.addBindValue(QString("g%1").arg(i));
                QVERIFY(mark.exec());
            }
            QVERIFY(db.commit());
            db.close();
        }
        QSqlDatabase::removeDatabase("ff_big");

        const QByteArray before = qgetenv("APPDATA");
        const auto restore = qScopeGuard([before] { qputenv("APPDATA", before); });
        qputenv("APPDATA", appData.path().toLocal8Bit());
        Connectors *cn = core->connectors();
        QSignalSpy spy(cn, &Connectors::firefoxReady);
        cn->fetchFirefox();
        QVERIFY(!spy.isEmpty() || spy.wait(30000));

        QCOMPARE(spy.first().at(1).toString(), QString());
        const QVariantList list = spy.first().at(0).toList();
        QCOMPARE(list.size(), kCount);
        QCOMPARE(list.last().toMap()["name"].toString(), title);
    }

    void importMessagesCountOnlyNewCards()
    {
        Connectors *cn = core->connectors();
        QSignalSpy spy(core, &AppCore::message);
        const auto link = [](const char *url) { return QVariant(QVariantMap{{"name", "n"}, {"target", url}}); };
        const auto said = [&] {
            const QString text = spy.isEmpty() ? QString() : spy.last().at(0).toString();
            spy.clear();
            return text;
        };

        const QVariantList two{link("https://count.example/a"), link("https://count.example/b")};
        QCOMPARE(cn->addEntries(two), 2);
        QCOMPARE(said(), QString("Added 2 shortcut(s)."));
        QCOMPARE(cn->addEntries(two), 2); // the return value still counts every link that has a card
        QCOMPARE(said(), QString("Nothing new: 2 link(s) already in Dockly."));
        QCOMPARE(cn->addEntries({two[0], link("https://count.example/c"), link("https://count.example/c")}), 2);
        QCOMPARE(said(), QString("Added 1 shortcut(s); 1 already saved."));

        QCOMPARE(cn->addEntriesToNewCollection({link("https://count.example/d")}, "Counted"), 1);
        QCOMPARE(said(), QString("Added 1 repo(s) to \"Counted\"."));
        QCOMPARE(cn->addEntriesToNewCollection(two, "Counted"), 2);
        QCOMPARE(said(), QString("Nothing new: 2 link(s) already saved, now in \"Counted\"."));
        QCOMPARE(cn->addEntriesToNewCollection({two[0], link("https://count.example/e")}, "Counted"), 2);
        QCOMPARE(said(), QString("Added 1 new repo(s) to \"Counted\"; 1 already saved, also put there."));
    }

    void siteGroupsAndSearchKeepTheirResults()
    {
        // Batched group lookups must match the per-collection rules: only a non-user collection whose links
        // all belong to one site is a site group; a user's own collection, a mixed one, and a plain link never are.
        Sites *s = core->sites();
        QVERIFY(s->saveSite({{"name", "Batch PA"}, {"hosts", "batch-pa.example"}, {"groupBy", "none"}}));
        QString siteId;
        for (const QVariant &v : s->list())
            if (v.toMap()["name"].toString() == "Batch PA")
                siteId = v.toMap()["id"].toString();
        QVERIFY(!siteId.isEmpty());
        const int idx = siteIndex(s, siteId);

        const QString a = core->addItem(LH::Web, "batch a", "https://batch-pa.example/a");
        const QString b = core->addItem(LH::Web, "batch b", "https://batch-pa.example/b");
        const QString plain = core->addItem(LH::Web, "batch loose", "https://plain-batch.example/x");
        const QString own = core->createCollection("Batch own");
        core->addToCollection(own, {a, b});
        const QString mixed = core->createCollection("Batch mixed");
        core->addToCollection(mixed, {a, plain});
        const QString group = core->createSiteGroup("Batch group");
        core->addToCollection(group, {b});
        const QString empty = core->createCollection("Batch empty");

        QVERIFY(s->isSiteGroup(group));
        QVERIFY(!s->isSiteGroup(own));   // the user's collection, even though its links are one site's
        QVERIFY(!s->isSiteGroup(mixed)); // links of two kinds
        QVERIFY(!s->isSiteGroup(empty));
        QVERIFY(!s->isSiteGroup(a));     // a link is never a group
        const QSet<QString> groups = s->siteGroupIds();
        QVERIFY(groups.contains(group));
        QVERIFY(!groups.contains(own) && !groups.contains(mixed) && !groups.contains(empty) && !groups.contains(a));

        // the Collections list hides site groups only; the site view and the list counts see the same groups
        const QStringList collectionIds = core->queryIds(LH::ModeCategory, LH::Collection, {}, {});
        QVERIFY(collectionIds.contains(own) && collectionIds.contains(mixed) && collectionIds.contains(empty));
        QVERIFY(!collectionIds.contains(group));
        QCOMPARE(s->viewIds(idx, {}).size(), 2); // a and b, each once
        for (const QVariant &v : s->list())
            if (v.toMap()["id"].toString() == siteId) {
                // "Batch PA" is the site's own automatic group (a and b were filed there on add), plus "Batch own" and "Batch group"
                QCOMPARE(v.toMap()["groups"].toInt(), 3);
                QCOMPARE(v.toMap()["links"].toInt(), 5); // a, b in "Batch PA"; a, b in "Batch own"; b in "Batch group"
            }
        QVERIFY(s->dockEntries().size() >= 1);

        // quick search: the site group is left out, the user's collection is still found
        QStringList hits;
        for (const QVariant &v : core->quickSearch("batch", 50))
            hits << v.toMap()["id"].toString();
        QVERIFY(!hits.contains(group));
        QVERIFY(hits.contains(own));
        QVERIFY(hits.contains(a));

        s->removeSite(siteId);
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

    void siteHostsBelongToOneSiteOnly()
    {
        // a host covered by two rules would file its links into the first one only, so both the new
        // and the edit path refuse a host that another site already covers
        Sites *s = core->sites();
        auto idOf = [s](const QString &name) {
            for (const QVariant &v : s->list())
                if (v.toMap()["name"].toString() == name)
                    return v.toMap()["id"].toString();
            return QString();
        };
        QVERIFY(s->saveSite({{"name", "Alpha"}, {"hosts", "alpha-rule.example"}}));
        QVERIFY(s->saveSite({{"name", "Beta"}, {"hosts", "beta-rule.example"}}));
        const QString alpha = idOf("Alpha"), beta = idOf("Beta");
        QVERIFY(!alpha.isEmpty() && !beta.isEmpty());

        // add path
        QVERIFY(!s->saveSite({{"name", "Gamma"}, {"hosts", "alpha-rule.example"}}));
        QCOMPARE(idOf("Gamma"), QString());
        QCOMPARE(s->hostConflict("alpha-rule.example", QString()), QString("Alpha"));

        // edit path: Beta may not take Alpha's host, and keeps its own hosts unchanged
        QVERIFY(!s->saveSite({{"id", beta}, {"name", "Beta"}, {"hosts", "alpha-rule.example, beta-rule.example"}}));
        QCOMPARE(s->hostConflict("alpha-rule.example", beta), QString("Alpha"));
        for (const QVariant &v : s->list())
            if (v.toMap()["id"].toString() == beta)
                QCOMPARE(v.toMap()["hostsText"].toString(), QString("beta-rule.example"));

        // a site can still be edited and keep its own host
        QVERIFY(s->saveSite({{"id", alpha}, {"name", "Alpha"}, {"hosts", "alpha-rule.example"}}));
        QCOMPARE(s->hostConflict("alpha-rule.example", alpha), QString());

        s->removeSite(alpha);
        s->removeSite(beta);
    }

    void removingASiteRefreshesTheModels()
    {
        // R-24: removing a rule turns its group into an ordinary collection, so the item model must rebuild too
        Sites *s = core->sites();
        QVERIFY(s->saveSite({{"name", "Delta"}, {"hosts", "delta-rule.example"}}));
        QString delta;
        for (const QVariant &v : s->list())
            if (v.toMap()["name"].toString() == "Delta")
                delta = v.toMap()["id"].toString();
        QVERIFY(!delta.isEmpty());

        QSignalSpy sitesSpy(s, &Sites::changed);
        QSignalSpy itemsSpy(core, &AppCore::itemsChanged);
        s->removeSite(delta);
        QCOMPARE(sitesSpy.count(), 1);
        QVERIFY(itemsSpy.count() >= 1);
        for (const QVariant &v : s->list())
            QVERIFY(v.toMap()["id"].toString() != delta);
    }

    void importersAreSafeToCall()
    {
        Connectors *cn = core->connectors();
        QSignalSpy browserSpy(cn, &Connectors::browserReady);
        cn->fetchBrowser("nope");       // unknown browser: answered at once, no helper started
        QCOMPARE(browserSpy.count(), 1);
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

    void soundRulesDecideWhatIsHeard()
    {
        AppSettings settings; // defaults
        QCOMPARE(settings.integer("soundVolume"), 35);
        SoundManager sound(&settings);
        QList<int> heard;
        qint64 now = 1000;
        bool busy = false;
        sound.setSink([&](SoundManager::Cue c, qreal) { heard << c; });
        sound.setClock([&] { return now; });
        sound.setQuietCheck([&] { return busy; });

        sound.play(SoundManager::Tick); // interaction sounds are off by default
        QVERIFY(heard.isEmpty());
        sound.play(SoundManager::Success);
        sound.play(SoundManager::Success); // same moment: once
        now += 100;
        sound.play(SoundManager::Failure); // worse news gets through
        sound.play(SoundManager::Attention); // lighter news does not
        QCOMPARE(heard, QList<int>({SoundManager::Success, SoundManager::Failure}));

        heard.clear();
        now += 1000;
        busy = true; // full-screen app or presentation
        sound.play(SoundManager::Failure);
        busy = false;
        sound.setMuted(true);
        sound.play(SoundManager::Failure);
        sound.setMuted(false);
        settings.set("soundEnabled", false);
        sound.play(SoundManager::Failure);
        QVERIFY(heard.isEmpty());
        sound.test(); // asked for by hand
        QCOMPARE(heard.size(), 1);

        heard.clear();
        now += 1000;
        settings.set("soundEnabled", true);
        settings.set("soundVolume", 500);
        QCOMPARE(settings.integer("soundVolume"), 100);
        settings.set("soundVolume", 0);
        sound.play(SoundManager::Failure);
        QVERIFY(heard.isEmpty());
        settings.set("soundVolume", 35);
        settings.set("soundInteractions", true);
        sound.play(SoundManager::Tick);
        QCOMPARE(heard, QList<int>({SoundManager::Tick}));
    }

    void reportsReachTheSoundRules()
    {
        SoundManager sound(core->settings());
        QList<int> heard;
        qint64 now = 0;
        sound.setSink([&](SoundManager::Cue c, qreal) { heard << c; });
        sound.setClock([&] { return now += 1000; });
        sound.setQuietCheck([] { return false; });
        sound.attach(core);

        core->message("plain");
        QVERIFY(heard.isEmpty());
        core->message("ok", LH::SuccessMessage);
        core->message("long job", LH::DoneMessage);
        core->message("hm", LH::AttentionMessage);
        core->message("no", LH::FailureMessage);
        QCOMPARE(heard, QList<int>({SoundManager::Success, SoundManager::Done, SoundManager::Attention, SoundManager::Failure}));

        // a card whose target is gone: reported, and heard without any message
        heard.clear();
        const QString gone = core->addItem(LH::Document, "sound gone", m_dir.path() + "/sound-missing.pdf");
        QSignalSpy result(core, &AppCore::launchResult);
        QCOMPARE(core->launch(gone), int(LH::TargetMissing));
        QCOMPARE(result.size(), 1);
        QCOMPARE(result.first().at(0).toString(), gone);
        QCOMPARE(result.first().at(1).toInt(), int(LH::TargetMissing));
        QCOMPARE(result.first().at(2).toBool(), false);
        QCOMPARE(heard, QList<int>({SoundManager::Attention}));

        // pinning is reported once, not on every repeat
        QSignalSpy pinned(core, &AppCore::favorited);
        core->setFavorite(gone, true);
        core->setFavorite(gone, true);
        QCOMPARE(pinned.size(), 1);
        core->removeItem(gone);
    }

    // Item 9: the normalised paths computed once per card must give the same signals as before.
    void procPathNormalisationIsUnchanged()
    {
        using namespace ProcInspect;
        CardRef a{"a", "Acme", "D:\\Acme\\acme.exe", "D:\\Acme\\", "Acme Inc", {}}; // folder with a trailing separator
        CardRef b{"b", "Beta", "E:\\Beta\\beta.exe", {}, "Beta Ltd", {}};
        auto r = attribute({P(30, 1, 100, "d:\\acme\\bin\\x.exe"),        // under a's folder, other spelling
                            P(31, 1, 101, "D:/Acme/ACME.EXE", true),      // same file as a's exe, other spelling
                            P(32, 1, 102, "E:\\BETA\\BETA.EXE"),          // same file as b's exe
                            P(33, 1, 103, "D:\\Acme2\\x.exe")},           // a sibling folder that only shares the prefix
                           {a, b}, pub("Acme Inc"));
        QVERIFY(V(r, 30).evidence.join(QLatin1Char('\n')).contains(QStringLiteral("Runs from the card's install folder")));
        QVERIFY(V(r, 31).evidence.join(QLatin1Char('\n')).contains(QStringLiteral("Executable path equals")));
        QVERIFY(V(r, 32).evidence.join(QLatin1Char('\n')).contains(QStringLiteral("Executable path equals")));
        QVERIFY(!V(r, 33).evidence.join(QLatin1Char('\n')).contains(QStringLiteral("Runs from the card's install folder")));
    }

    // Item 7: the poll's matching of items to windows is a pure function and must keep the same answers.
    void runningAppsMatchIsUnchanged()
    {
        const QHash<QString, QString> keys{{"x", "d:\\apps\\a.exe"}, {"y", "d:\\apps\\b.exe"}, {"z", QString()}};
        const RunningApps::WindowsOfExe windows{{"d:\\apps\\a.exe", {1, 2}}, {"d:\\other\\c.exe", {3}}};
        const RunningApps::Match m = RunningApps::matchWindows(keys, windows);
        QCOMPARE(m.running, QSet<QString>{"x"});
        QCOMPARE(m.windows.size(), 1);
        QCOMPARE(m.windows.value("x"), (QList<quintptr>{1, 2}));
        QVERIFY(RunningApps::matchWindows({}, windows).running.isEmpty());
    }

    // Item 5: collectors run concurrently but are joined in a fixed order: two scans must agree exactly.
    void softwareScanIsDeterministic()
    {
        const ScanReport a = scanInstalledSoftwareReport();
        const ScanReport b = scanInstalledSoftwareReport();
        QCOMPARE(a.apps.size(), b.apps.size());
        for (int i = 0; i < a.apps.size(); ++i) {
            QCOMPARE(a.apps[i].name, b.apps[i].name);
            QCOMPARE(a.apps[i].target, b.apps[i].target);
            QCOMPARE(a.apps[i].version, b.apps[i].version);
            QCOMPARE(a.apps[i].sources, b.apps[i].sources);
        }
        QCOMPARE(a.rejected.size(), b.rejected.size());
        QCOMPARE(a.shellEntries, b.shellEntries);
        QCOMPARE(a.seenBySource, b.seenBySource);
    }

    void soundFilesAreShortAndQuiet()
    {
        for (const char *name : {"tick", "success", "done", "attention", "error"}) {
            QFile f(QFINDTESTDATA(QStringLiteral("../Sounds/%1.wav").arg(QLatin1String(name))));
            QVERIFY2(f.open(QIODevice::ReadOnly), name);
            const QByteArray data = f.readAll();
            QVERIFY(data.startsWith("RIFF"));
            QVERIFY(data.size() <= 44 + 48000 * 2 * 3 / 10); // at most 300 ms of 48 kHz mono
        }
    }

    void quitStopsSoftwareScanAtOnce()
    {
        // quit arms the cancel flag: the scan returns at its first step with an empty (discarded) report
        setSoftwareScanCancelled(true);
        const ScanReport rep = scanInstalledSoftwareReport();
        setSoftwareScanCancelled(false);
        QVERIFY(rep.apps.isEmpty());
        QCOMPARE(rep.shellEntries, 0);
        QCOMPARE(rep.rejected.size(), 0);
    }
    // VS Code projects have their own category, whether they arrive as a link or a picked folder.
    void vsCodeProjectsGetTheirOwnCategory()
    {
        QTemporaryDir dir;
        const QString link = "vscode://file/" + QDir::fromNativeSeparators(dir.path());
        const QString id = core->addItem(LH::Web, "proj", link); // what the Connectors import sends
        QVERIFY(core->queryIds(LH::ModeCategory, LH::VSCode, {}, {}).contains(id));
        QVERIFY(!core->queryIds(LH::ModeCategory, LH::Web, {}, {}).contains(id));
        QCOMPARE(core->addItem(LH::VSCode, {}, dir.path()), id); // picking the same folder is the same card
        QCOMPARE(core->findWeb(link), id);
        QVERIFY(core->updateItem(id, "renamed", link));
        QCOMPARE(core->itemInfo(id).value("target").toString(), link);
        core->removeItem(id);
        QCOMPARE(Item::categoryFromKey(Item::categoryKey(LH::VSCode)), LH::VSCode);
    }
    // Folders have a category (and tab) of their own; files stay documents.
    void foldersGetTheirOwnCategory()
    {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkdir("pics"));
        QFile file(dir.filePath("note.txt"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        core->addDropped({dir.filePath("pics"), file.fileName()}, -1);
        const QStringList folders = core->queryIds(LH::ModeCategory, LH::Folder, {}, {});
        QVERIFY(folders.size() >= 1);
        // a plain folder shows Dockly's art, and the resource made it into the binary
        const QImage art(QStringLiteral(":/lh/folder.png"));
        QVERIFY(!art.isNull());
        QCOMPARE(core->pixmapForNew(LH::Folder, dir.filePath("pics"), "pics", 64).toImage(),
                 QPixmap::fromImage(art).scaled(64, 64, Qt::KeepAspectRatio, Qt::SmoothTransformation).toImage());
        QCOMPARE(core->pixmapForNew(LH::Collection, {}, "group", 64).toImage(),
                 core->pixmapForNew(LH::Folder, dir.filePath("pics"), "pics", 64).toImage());
        QCOMPARE(core->addItem(LH::Document, {}, dir.filePath("pics")),
                 core->addItem(LH::Folder, {}, dir.filePath("pics")));
        const QString doc = core->addItem(LH::Document, {}, file.fileName());
        QVERIFY(core->queryIds(LH::ModeCategory, LH::Document, {}, {}).contains(doc));
        QVERIFY(!folders.contains(doc));
        for (const QString &id : core->queryIds(LH::ModeCategory, LH::Folder, {}, {}) + QStringList{doc})
            core->removeItem(id);
        QCOMPARE(Item::categoryFromKey(Item::categoryKey(LH::Folder)), LH::Folder);
    }
};

QTEST_MAIN(CoreTest)
#include "core_test.moc"
