#include "soundmanager.h"

#include "appcore.h"
#include "lhtypes.h"

#include <QSoundEffect>
#include <QUrl>

#ifdef Q_OS_WIN
#include <windows.h>
#include <shellapi.h>
#endif

namespace {
constexpr int kGapMs = 150; // closer together than this, only a more severe cue is let through
}

SoundManager::SoundManager(AppSettings *settings, QObject *parent)
    : QObject(parent), m_settings(settings)
{
    m_uptime.start();
    m_rest.setSingleShot(true);
    m_rest.setInterval(5000);
    connect(&m_rest, &QTimer::timeout, this, &SoundManager::release);
    m_clock = [this] { return m_uptime.elapsed(); };
    m_quiet = &SoundManager::systemWantsQuiet;
    m_sink = [this](Cue cue, qreal v) { output(cue, v); };
}

int SoundManager::severity(Cue cue)
{
    switch (cue) {
    case Failure: return 3;
    case Attention: return 2;
    case Success:
    case Done: return 1;
    case Tick: break;
    }
    return 0;
}

void SoundManager::attach(AppCore *core)
{
    connect(core, &AppCore::message, this, [this](const QString &, int kind) {
        switch (kind) {
        case LH::SuccessMessage: play(Success); break;
        case LH::DoneMessage: play(Done); break;
        case LH::AttentionMessage: play(Attention); break;
        case LH::FailureMessage: play(Failure); break;
        default: break; // plain information is silent
        }
    });
    connect(core, &AppCore::launchResult, this, [this](const QString &, int result, bool inWorkspace) {
        if (result == LH::TargetMissing)
            play(Attention); // the recovery dialog opens without a message
        else if (result == LH::Launched && !inWorkspace)
            play(Tick); // a failed launch is heard through its message
    });
    connect(core, &AppCore::favorited, this, [this] { play(Tick); });
    connect(core, &AppCore::guardActions, this, [this](const QString &, const QVariantList &records) {
        for (const QVariant &r : records)
            if (r.toMap().value("acted").toBool()) {
                play(Done);
                return;
            }
        if (!records.isEmpty())
            play(Attention);
    });
}

void SoundManager::play(Cue cue)
{
    if (m_muted || !m_settings->boolean("soundEnabled"))
        return;
    if (cue == Tick && !m_settings->boolean("soundInteractions"))
        return;
    const qreal v = volume();
    if (v <= 0)
        return;
    const qint64 now = m_clock();
    const bool crowded = m_lastAt >= 0 && now - m_lastAt < kGapMs;
    if (crowded && severity(cue) <= m_lastSeverity)
        return;
    if (m_quiet())
        return;
    if (crowded) // the worse news replaces the cue that has only just started
        if (QSoundEffect *previous = m_effects.value(m_lastCue))
            previous->stop();
    m_lastAt = now;
    m_lastSeverity = severity(cue);
    m_lastCue = cue;
    m_sink(cue, v);
}

void SoundManager::test()
{
    m_lastAt = -1;
    const qreal v = volume();
    if (!m_muted && v > 0)
        m_sink(Success, v); // asked for by hand: heard even when sounds are off or Windows is busy
}

qreal SoundManager::volume() const
{
    return m_settings->integer("soundVolume") / 100.0;
}

void SoundManager::output(Cue cue, qreal v)
{
    QSoundEffect *&effect = m_effects[cue];
    if (!effect) {
        static const char *const names[] = {"tick", "success", "done", "attention", "error"};
        effect = new QSoundEffect(this);
        effect->setSource(QUrl(QStringLiteral("qrc:/dockly/sounds/%1.wav").arg(QLatin1String(names[cue]))));
        connect(effect, &QSoundEffect::statusChanged, this, [effect] {
            if (effect->status() == QSoundEffect::Error)
                qWarning() << "sound could not be loaded:" << effect->source();
        });
    }
    effect->setVolume(float(v));
    effect->play();
    m_rest.start();
}

void SoundManager::release()
{
    for (QSoundEffect *effect : std::as_const(m_effects)) {
        if (effect)
            effect->deleteLater();
    }
    m_effects.clear();
}

// Full-screen programs, games, presentations and a locked session get no sound from Dockly.
// Windows' Do Not Disturb switch is not reported by this call.
bool SoundManager::systemWantsQuiet()
{
#ifdef Q_OS_WIN
    QUERY_USER_NOTIFICATION_STATE state;
    if (SUCCEEDED(SHQueryUserNotificationState(&state)))
        return state == QUNS_NOT_PRESENT || state == QUNS_BUSY || state == QUNS_RUNNING_D3D_FULL_SCREEN
               || state == QUNS_PRESENTATION_MODE || state == QUNS_QUIET_TIME;
#endif
    return false;
}
