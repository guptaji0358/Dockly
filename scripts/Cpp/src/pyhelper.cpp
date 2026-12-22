#include "pyhelper.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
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
    return firstExisting({"/resources/connectors/python/dockly_import.py", "/connectors/python/dockly_import.py",
                          "/../connectors/python/dockly_import.py", "/../../connectors/python/dockly_import.py"});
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
        const bool usable = target.size() <= kMaxUrl && url.isValid() && !url.host().isEmpty()
                            && (scheme == "http" || scheme == "https");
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

void run(QObject *owner, const QString &source, std::function<void(const Result &)> done, const QJsonObject &args)
{
    const QString python = interpreter();
    if (python.isEmpty()) {
        done(failure(QStringLiteral("Dockly's Python folder is missing, so this import can't run.")));
        return;
    }
    const QString helper = script();
    if (helper.isEmpty()) {
        done(failure(QStringLiteral("The import helper wasn't found next to Dockly.")));
        return;
    }

    auto *process = new QProcess(owner);
    auto finished = std::make_shared<bool>(false);
    const auto finish = [process, finished, done](const Result &result) {
        if (*finished)
            return;
        *finished = true;
        process->deleteLater();
        done(result);
    };

    QObject::connect(process, &QProcess::errorOccurred, owner, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) // other errors are followed by finished()
            finish(failure(QStringLiteral("Python couldn't be started.")));
    });
    QObject::connect(process, &QProcess::finished, owner, [process, finish](int code, QProcess::ExitStatus status) {
        if (status != QProcess::NormalExit || code != 0)
            finish(failure(QStringLiteral("The import helper stopped unexpectedly.")));
        else
            finish(parse(process->readAllStandardOutput()));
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

} // namespace PyHelper
