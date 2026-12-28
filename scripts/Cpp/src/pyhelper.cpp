#include "pyhelper.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <memory>

namespace {
constexpr int kProtocol = 1;
constexpr int kTimeoutMs = 30000;
constexpr qint64 kMaxReply = 32 * 1024 * 1024;
constexpr int kMaxEntries = 20000;
constexpr int kMaxText = 300;
constexpr int kMaxUrl = 8192;

QString firstExisting(const QStringList &relative)
{
    const QString app = QCoreApplication::applicationDirPath();
    for (const QString &rel : relative) {
        const QString p = QDir::cleanPath(app + rel);
        if (QFile::exists(p))
            return p;
    }
    return {};
}

PyHelper::Result failure(const QString &text) { return {{}, text}; }
} // namespace

namespace PyHelper {

QString interpreter()
{
    const QString chosen = qEnvironmentVariable("DOCKLY_PYTHON");
    if (!chosen.isEmpty())
        return chosen;
    // the copy deployed next to the app, then the project's own (build folder). Never an installed one.
    return firstExisting({"/resources/python/python.exe", "/python/python.exe", "/../third_party/python/python.exe",
                          "/../../third_party/python/python.exe"});
}

QString script()
{
    return scriptNamed(QStringLiteral("dockly_import.py"));
}

QString scriptNamed(const QString &file)
{
    return firstExisting({"/resources/connectors/python/" + file, "/connectors/python/" + file,
                          "/../connectors/python/" + file, "/../../connectors/python/" + file});
}

Result parse(const QByteArray &reply)
{
    const QString broken = QStringLiteral("The import helper sent an answer Dockly couldn't read.");
    if (reply.size() > kMaxReply)
        return failure(broken);
    const QJsonObject root = QJsonDocument::fromJson(reply).object();
    if (root.value("v").toInt() != kProtocol)
        return failure(broken);
    if (!root.value("ok").toBool()) {
        const QString error = root.value("error").toString().left(kMaxText);
        return failure(error.isEmpty() ? broken : error);
    }
    if (!root.value("entries").isArray())
        return failure(broken);

    Result out;
    out.skipped = root.value("skipped").toInt(); // the helper's own count of entries it left out
    QSet<QString> seen;
    for (const QJsonValue &v : root.value("entries").toArray()) {
        const QJsonObject e = v.toObject();
        const QString target = e.value("target").toString();
        const QUrl url(target, QUrl::StrictMode);
        const QString scheme = url.scheme().toLower();
        // web pages (http/https) and VS Code folders (vscode://file/...) are the two kinds the helpers emit
        const bool vscodeFolder = scheme == "vscode" && url.host() == "file" && url.path().size() > 1;
        const bool usable = target.size() <= kMaxUrl && url.isValid()
                            && ((!url.host().isEmpty() && (scheme == "http" || scheme == "https")) || vscodeFolder);
        if (seen.contains(target))
            continue; // a duplicate is not an entry the user would lose, so it is not counted
        seen.insert(target);
        if (out.entries.size() >= kMaxEntries) {
            // past the limit every new entry is counted, even one this side would reject anyway,
            // so nothing leaves the list without a count
            ++out.skipped;
            continue;
        }
        if (!usable)
            continue;
        out.entries.append(QVariantMap{{"name", e.value("name").toString().left(kMaxText)},
                                       {"target", target},
                                       {"sub", e.value("sub").toString().left(kMaxText)}});
    }
    return out;
}

namespace {
// Runs one helper script: request JSON on stdin, reply on stdout. `done(ok, reply, error)` is called once;
// on failure `error` is the text for the user and `reply` is empty.
using RawDone = std::function<void(bool ok, const QByteArray &reply, const QString &error)>;

void runHelper(QObject *owner, const QString &helper, const QString &source, const QJsonObject &args, RawDone done)
{
    const QString python = PyHelper::interpreter();
    if (python.isEmpty()) {
        done(false, {}, QStringLiteral("Dockly's Python folder is missing, so this can't run."));
        return;
    }
    if (helper.isEmpty()) {
        done(false, {}, QStringLiteral("The helper script wasn't found next to Dockly."));
        return;
    }

    auto *process = new QProcess(owner);
    auto finished = std::make_shared<bool>(false);
    const auto finish = [process, finished, done](bool ok, const QByteArray &reply, const QString &error) {
        if (*finished)
            return;
        *finished = true;
        process->deleteLater();
        done(ok, reply, error);
    };

    QObject::connect(process, &QProcess::errorOccurred, owner, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) // other errors are followed by finished()
            finish(false, {}, QStringLiteral("Python couldn't be started."));
    });
    QObject::connect(process, &QProcess::finished, owner, [process, finish](int code, QProcess::ExitStatus status) {
        if (status != QProcess::NormalExit || code != 0)
            finish(false, {}, QStringLiteral("The helper stopped unexpectedly."));
        else
            finish(true, process->readAllStandardOutput(), {});
    });
    QObject::connect(process, &QProcess::readyReadStandardOutput, owner, [process] {
        if (process->bytesAvailable() > kMaxReply)
            process->kill();
    });
    QTimer::singleShot(kTimeoutMs, process, [process] { process->kill(); });

    // -I: no PYTHON* variables, user site-packages or current folder on the import path. -B: no .pyc files.
    process->setStandardErrorFile(QProcess::nullDevice());
    process->start(python, {"-I", "-B", helper});
    process->write(QJsonDocument(QJsonObject{{"v", kProtocol}, {"source", source}, {"args", args}})
                       .toJson(QJsonDocument::Compact));
    process->closeWriteChannel();
}
} // namespace

void run(QObject *owner, const QString &source, std::function<void(const Result &)> done, const QJsonObject &args)
{
    runHelper(owner, script(), source, args, [done](bool ok, const QByteArray &reply, const QString &error) {
        done(ok ? parse(reply) : failure(error.isEmpty() ? QStringLiteral("The import helper stopped unexpectedly.")
                                                         : error));
    });
}

HotkeyCheck parseHotkeyCheck(const QByteArray &reply)
{
    const QString broken = QStringLiteral("The hotkey check sent an answer Dockly couldn't read.");
    HotkeyCheck out;
    if (reply.size() > kMaxReply)
        return {false, {}, {}, broken};
    const QJsonObject root = QJsonDocument::fromJson(reply).object();
    if (root.value("v").toInt() != kProtocol)
        return {false, {}, {}, broken};
    if (!root.value("ok").toBool()) {
        const QString error = root.value("error").toString().left(kMaxText);
        return {false, {}, {}, error.isEmpty() ? broken : error};
    }
    static const QSet<QString> statuses{"AVAILABLE", "CONFLICT", "SYSTEM_RESERVED", "POTENTIAL_CONFLICT", "UNKNOWN"};
    const QString status = root.value("status").toString();
    const QString message = root.value("message").toString();
    if (!statuses.contains(status) || message.isEmpty())
        return {false, {}, {}, broken};
    out.ok = true;
    out.status = status;
    out.message = message.left(600);
    return out;
}

void checkHotkey(QObject *owner, const QString &shortcut, std::function<void(const HotkeyCheck &)> done)
{
    runHelper(owner, scriptNamed(QStringLiteral("dockly_hotkey.py")), QStringLiteral("hotkey_check"),
              QJsonObject{{"shortcut", shortcut}}, [done](bool ok, const QByteArray &reply, const QString &error) {
                  if (!ok) {
                      HotkeyCheck failed;
                      failed.error = error.isEmpty() ? QStringLiteral("The hotkey check couldn't run.") : error;
                      done(failed);
                      return;
                  }
                  done(parseHotkeyCheck(reply));
              });
}

QString pluginsFolder(const QString &dataFolder)
{
    if (dataFolder.isEmpty())
        return {};
    return QDir(QDir::cleanPath(dataFolder)).absoluteFilePath(QStringLiteral("plugins"));
}

void runPlugin(QObject *owner, const QString &dataFolder, bool enabled, const QString &name,
               std::function<void(const Result &)> done)
{
    if (!enabled) {
        done(failure(QStringLiteral("User plugins are turned off. Turn them on in Dockly's settings first.")));
        return;
    }
    static const QRegularExpression rule(QStringLiteral("^[a-z0-9][a-z0-9_-]{0,39}$"));
    const QString folder = pluginsFolder(dataFolder);
    if (folder.isEmpty()) {
        done(failure(QStringLiteral("Dockly's data folder is not known, so plugins can't run.")));
        return;
    }
    if (!rule.match(name).hasMatch()) {
        done(failure(QStringLiteral("That plugin name isn't valid. Use lower-case letters, digits, - and _.")));
        return;
    }
    // The helper checks the same rules again; the request carries the switch so it can refuse on its own too.
    run(owner, QStringLiteral("plugin"), std::move(done),
        QJsonObject{{"enabled", true}, {"dir", folder}, {"name", name}});
}

} // namespace PyHelper
