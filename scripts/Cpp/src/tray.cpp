#include "tray.h"
#include "appcore.h"

#include <QAction>
#include <QMenu>
#include <QSystemTrayIcon>

TrayController::TrayController(AppCore *core, QObject *parent)
    : QObject(parent), m_core(core), m_icon(new QSystemTrayIcon(AppCore::appIcon(), this))
{
    m_icon->setToolTip(QStringLiteral("Dockly"));

    auto *menu = new QMenu();
    QAction *launcher = menu->addAction(QStringLiteral("Quick launcher"), m_core, &AppCore::showLauncher);
    QAction *dock = menu->addAction(QStringLiteral("Show dock"), this, &TrayController::dockRequested);
    menu->addAction(QStringLiteral("Manage Dockly..."), this, &TrayController::showRequested);
    menu->addSeparator();
    menu->addAction(QStringLiteral("Quit"), this, &TrayController::quitRequested);
    m_icon->setContextMenu(menu);
    menu->setParent(nullptr);
    connect(this, &QObject::destroyed, menu, &QObject::deleteLater);

    // Text after a tab goes in the menu's shortcut column. Not setShortcut(): the keys are
    // system-wide hotkeys already, a second binding on the action would only duplicate them.
    auto label = [this, launcher, dock] {
        auto withKey = [](const char *text, const QString &key) {
            return key.isEmpty() ? QString::fromLatin1(text) : QString::fromLatin1(text) + QLatin1Char('\t') + key;
        };
        launcher->setText(withKey("Quick launcher", m_core->launcherShortcut()));
        dock->setText(withKey("Show dock", m_core->dockShortcut()));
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
