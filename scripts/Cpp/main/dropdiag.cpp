#include "dropdiag.h"
#include "appcore.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QQuickWindow>
#include <QSaveFile>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <qpa/qplatformdrag.h> // the QPlatform*QtResponse types
#include <qpa/qwindowsysteminterface.h>

#include <memory>

namespace {
class DropDiag : public QObject
{
public:
    DropDiag(AppCore *core, QQuickWindow *mainWin, QQuickWindow *dockWin, const QJsonObject &script,
             const QString &reportPath)
        : QObject(qApp), m_core(core), m_main(mainWin), m_dock(dockWin), m_steps(script["steps"].toArray()),
          m_report(reportPath)
    {
        connect(core, &AppCore::message, this, [this](const QString &text, int kind) {
            m_messages.append(QJsonObject{{"text", text}, {"kind", kind}});
        });
        connect(mainWin, &QWindow::visibleChanged, this, [this](bool on) { m_mainShown = m_mainShown || on; });
        // never idles for ever: a stuck run ends with exit code 3
        QTimer::singleShot(script["timeoutMs"].toInt(60000), this, [this] { finish(false, 3); });
        QTimer::singleShot(1500, this, [this] { next(); });
    }

private:
    QSet<QString> ids() const
    {
        const QStringList all = m_core->queryIds(LH::ModeCategory, LH::AllCategories, {}, {});
        return QSet<QString>(all.begin(), all.end());
    }

    void next()
    {
        if (m_index >= m_steps.size()) {
            finish(true, 0);
            return;
        }
        const QJsonObject step = m_steps.at(m_index++).toObject();
        if (step.contains("waitFor")) {
            waitFor(step["waitFor"].toString(), step["waitMs"].toInt(20000));
            return;
        }
        QMetaObject::invokeMethod(m_dock, "reveal");
        QTimer::singleShot(step["settleMs"].toInt(250), this, [this, step] {
            run(step);
            QTimer::singleShot(30, this, [this] { next(); });
        });
    }

    // lets the test do something from outside while the app stays up
    void waitFor(const QString &path, int budgetMs)
    {
        write(false);
        auto clock = std::make_shared<QElapsedTimer>();
        clock->start();
        auto *poll = new QTimer(this);
        connect(poll, &QTimer::timeout, this, [this, poll, path, budgetMs, clock] {
            if (!QFileInfo::exists(path) && clock->elapsed() < budgetMs)
                return;
            poll->deleteLater();
            m_results.append(QJsonObject{{"id", "wait"}, {"signalled", QFileInfo::exists(path)},
                                         {"mainVisible", m_main->isVisible()}});
            next();
        });
        poll->start(50);
    }

    void run(const QJsonObject &step)
    {
        const QSet<QString> before = ids();
        m_messages = {};
        QJsonObject out{{"id", step["id"].toString()}};
        QElapsedTimer clock;
        clock.start();

        if (step.contains("picked")) { // what the dock does with the answer of its file / folder dialog
            const bool called = QMetaObject::invokeMethod(m_dock, "takePicked",
                                                          Q_ARG(QVariant, step["picked"].toArray().toVariantList()));
            out["called"] = called;
        } else {
            QMimeData mime;
            if (step.contains("urls")) {
                QList<QUrl> urls;
                for (const QJsonValue &v : step["urls"].toArray())
                    urls << QUrl(v.toString());
                mime.setUrls(urls);
            }
            if (step.contains("text"))
                mime.setText(step["text"].toString());
            if (step.contains("mime"))
                mime.setData(step["mime"].toString(), "x");

            const QPoint at(m_dock->width() / 2, m_dock->height() / 2);
            const Qt::DropActions offered = Qt::CopyAction | Qt::MoveAction | Qt::LinkAction;
            const auto drag = QWindowSystemInterface::handleDrag(m_dock, &mime, at, offered, Qt::LeftButton,
                                                                 Qt::NoModifier);
            out["dragAccepted"] = drag.isAccepted();
            if (drag.isAccepted()) {
                const auto drop = QWindowSystemInterface::handleDrop(m_dock, &mime, at, offered, Qt::NoButton,
                                                                     Qt::NoModifier);
                out["dropAccepted"] = drop.isAccepted();
                out["dropAction"] = int(drop.acceptedAction());
            } else { // a drag without data = it left the window
                QWindowSystemInterface::handleDrag(m_dock, nullptr, QPoint(), Qt::IgnoreAction, Qt::NoButton,
                                                   Qt::NoModifier);
            }
        }

        out["ms"] = double(clock.nsecsElapsed()) / 1e6;
        QJsonArray added;
        QSet<QString> fresh = ids();
        fresh.subtract(before);
        for (const QString &id : std::as_const(fresh))
            added.append(QJsonObject::fromVariantMap(m_core->itemInfo(id)));
        out["added"] = added;
        out["messages"] = m_messages;
        out["mainVisible"] = m_main->isVisible();
        out["dockShown"] = m_dock->property("shown").toBool();
        m_results.append(out);
    }

    void write(bool complete)
    {
        QJsonArray items;
        for (const QString &id : ids())
            items.append(QJsonObject::fromVariantMap(m_core->itemInfo(id)));
        const QJsonObject all{{"complete", complete}, {"steps", m_results}, {"items", items},
                              {"mainEverVisible", m_mainShown}};
        QSaveFile f(m_report);
        if (f.open(QIODevice::WriteOnly)) {
            f.write(QJsonDocument(all).toJson());
            f.commit();
        }
    }

    void finish(bool complete, int code)
    {
        if (m_done)
            return;
        m_done = true;
        write(complete);
        QCoreApplication::exit(code);
    }

    AppCore *m_core;
    QQuickWindow *m_main;
    QQuickWindow *m_dock;
    QJsonArray m_steps, m_results, m_messages;
    QString m_report;
    int m_index = 0;
    bool m_mainShown = false;
    bool m_done = false;
};
} // namespace

void startDropDiag(AppCore *core, QQuickWindow *mainWin, QQuickWindow *dockWin, const QString &scriptPath,
                   const QString &reportPath)
{
    QFile f(scriptPath);
    QJsonObject script;
    if (f.open(QIODevice::ReadOnly))
        script = QJsonDocument::fromJson(f.readAll()).object();
    if (script.isEmpty() || reportPath.isEmpty()) {
        qCritical() << "dropscript: no readable script or no report path";
        QTimer::singleShot(0, qApp, [] { QCoreApplication::exit(2); });
        return;
    }
    new DropDiag(core, mainWin, dockWin, script, reportPath); // owned by the application
}
