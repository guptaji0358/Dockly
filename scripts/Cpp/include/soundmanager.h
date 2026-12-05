#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QTimer>
#include <functional>

class AppCore;
class AppSettings;
class QSoundEffect;

// The one place that makes sound. It turns what the app reports (messages, launch results, Guard runs)
// into a few short cues and decides whether one is heard at all.
class SoundManager : public QObject
{
    Q_OBJECT

public:
    enum Cue { Tick = 0, Success, Done, Attention, Failure };
    Q_ENUM(Cue)

    explicit SoundManager(AppSettings *settings, QObject *parent = nullptr);

    void attach(AppCore *core); // listen to the app's reports
    void play(Cue cue);
    Q_INVOKABLE void test();    // Settings: hear the current volume
    void release();             // give the loaded sounds back (memory trim)
    void setMuted(bool muted) { m_muted = muted; } // diagnostic runs make no noise

    static int severity(Cue cue);

    // replaced by the tests
    void setSink(std::function<void(Cue, qreal)> sink) { m_sink = std::move(sink); }
    void setClock(std::function<qint64()> clock) { m_clock = std::move(clock); }
    void setQuietCheck(std::function<bool()> quiet) { m_quiet = std::move(quiet); }

private:
    static bool systemWantsQuiet();
    qreal volume() const;
    void output(Cue cue, qreal volume);

    AppSettings *m_settings;
    std::function<void(Cue, qreal)> m_sink;
    std::function<qint64()> m_clock;
    std::function<bool()> m_quiet;
    QHash<int, QSoundEffect *> m_effects; // created on first use
    QElapsedTimer m_uptime;
    QTimer m_rest; // a loaded sound keeps the audio device busy: let go shortly after the last cue
    qint64 m_lastAt = -1;
    int m_lastSeverity = 0;
    Cue m_lastCue = Tick;
    bool m_muted = false;
};
