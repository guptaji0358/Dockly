#include "tray.h"
#include "appcore.h"

#include <QAction>
#include <QKeyEvent>
#include <QMenu>
#include <QSystemTrayIcon>

TrayController::TrayController(AppCore *core, QObject *parent)
    : QObject(parent), m_core(core), m_icon(new QSystemTrayIcon(AppCore::appIcon(), this))
{
    m_icon->setToolTip(QStringLiteral("Dockly"));

    auto *menu = new QMenu();
    QAction *launcher = menu->addAction(QStringLiteral("Quick launcher"), m_core, &AppCore::showLauncher);
    QAction *dock = menu->addAction(QStringLiteral("Show dock"), this, &TrayController::dockRequested);
    QAction *manage = menu->addAction(QString(), this, &TrayController::showRequested);
    menu->addSeparator();
    QAction *quit = menu->addAction(QString(), this, &TrayController::quitRequested);
    // the key of each row while the menu is open; the same letters as the same actions in the dock menu
    launcher->setData(int(Qt::Key_Q));
    dock->setData(int(Qt::Key_D));
    manage->setData(int(Qt::Key_O));
    quit->setData(int(Qt::Key_X));
    menu->installEventFilter(this);
    m_icon->setContextMenu(menu);
    menu->setParent(nullptr);
    connect(this, &QObject::destroyed, menu, &QObject::deleteLater);

    // Text after a tab goes in the menu's shortcut column. Not setShortcut(): that would register
    // application-wide bindings, and the system-wide ones are hotkeys already.
    auto label = [this, launcher, dock, manage, quit] {
        auto withKeys = [](const char *text, const QAction *a, const QString &global = QString()) {
            QString keys = QStringLiteral("Alt+") + QChar(ushort(a->data().toInt()));
            if (!global.isEmpty())
                keys = global + QStringLiteral("  \u00b7  ") + keys;
            return QString::fromLatin1(text) + QLatin1Char('\t') + keys;
        };
        launcher->setText(withKeys("Quick launcher", launcher, m_core->launcherShortcut()));
        dock->setText(withKeys("Show dock", dock, m_core->dockShortcut()));
        manage->setText(withKeys("Manage Dockly...", manage));
        quit->setText(withKeys("Quit", quit));
    };
    connect(m_core, &AppCore::shortcutsChanged, this, label);
    label();

    connect(m_icon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick) {
            if (m_core->settings()->boolean("dockEnabled"))
                emit dockRequested();
            else
                emit showRequested();
        }
    });

    auto sync = [this] {
        // the dock has no window of its own to find again, so the tray icon must exist while it is on
        // always present: with "Run it" OFF nothing else shows, so the tray icon is the way back in
        const bool on = QSystemTrayIcon::isSystemTrayAvailable();
        m_icon->setVisible(on);
        emit activeChanged();
    };
    connect(m_core->settings(), &AppSettings::changed, this, [sync](const QString &k) {
        if (k == QLatin1String("minimizeToTray") || k == QLatin1String("dockEnabled"))
            sync();
    });
    sync();
}

bool TrayController::isActive() const
{
    return m_icon->isVisible();
}

bool TrayController::eventFilter(QObject *watched, QEvent *event)
{
    auto *menu = qobject_cast<QMenu *>(watched);
    if (!menu || (event->type() != QEvent::KeyPress && event->type() != QEvent::ShortcutOverride))
        return QObject::eventFilter(watched, event);
    auto *key = static_cast<QKeyEvent *>(event);
    if (key->key() == Qt::Key_Alt) { // QMenu would close on Alt alone
        key->accept();
        return true;
    }
    if (key->modifiers() != Qt::AltModifier)
        return QObject::eventFilter(watched, event);
    for (QAction *a : menu->actions()) {
        if (a->data().toInt() != key->key() || !a->isEnabled() || !a->isVisible())
            continue;
        key->accept();
        if (event->type() == QEvent::KeyPress && !key->isAutoRepeat()) {
            menu->close();
            a->trigger();
        }
        return true;
    }
    return QObject::eventFilter(watched, event);
}
