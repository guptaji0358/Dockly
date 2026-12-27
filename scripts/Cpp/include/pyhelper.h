#pragma once

#include <QJsonObject>
#include <QString>
#include <QVariantList>
#include <functional>

class QObject;

// Runs the Python import helper (connectors/python/dockly_import.py) as a separate process:
// one JSON request on stdin, one JSON reply on stdout. What it prints is untrusted until parse() has
// checked it.
namespace PyHelper {

struct Result {
    QVariantList entries; // {name, target, sub}
    QString error;        // empty on success
    int skipped = 0;      // entries the helper or this side left out (over the entry limit); reported, not silent
};

// DOCKLY_PYTHON, else Dockly's own copy (scripts/get-python.ps1); Python installed on the PC is not used.
QString interpreter();
QString script();                 // connectors/python/dockly_import.py
QString scriptNamed(const QString &file); // any helper script in connectors/python

// Keeps only http(s) entries, drops duplicates and cuts over-long text. Entries past the limit are
// counted in Result::skipped.
Result parse(const QByteArray &reply);

// Starts the helper; `args` is sent as the request's "args" object (for example {"user": "..."}).
// `done` is called exactly once on `owner`'s thread (not if `owner` dies first).
void run(QObject *owner, const QString &source, std::function<void(const Result &)> done,
         const QJsonObject &args = {});

// Shortcut conflict check (connectors/python/dockly_hotkey.py, which wraps components/hotkey_guard).
// Only the local check runs; the shared registry is off. `message` is ready to show the user.
struct HotkeyCheck {
    bool ok = false;
    QString status;   // AVAILABLE, CONFLICT, SYSTEM_RESERVED, POTENTIAL_CONFLICT or UNKNOWN
    QString message;  // local and shared verdicts, one per line
    QString error;    // set when ok is false
};
HotkeyCheck parseHotkeyCheck(const QByteArray &reply);
void checkHotkey(QObject *owner, const QString &shortcut, std::function<void(const HotkeyCheck &)> done);

// User plugins: <dataFolder>/plugins/<name>.py, each defining entries() (see dockly_import.py).
// Runs only when `enabled` (the user's "pluginsEnabled" setting) is true; otherwise `done` is called
// at once with an error and nothing is started. The helper gets the folder from here and never reads
// the working directory. Errors (bad name, missing file, exception, timeout) come back in Result::error.
QString pluginsFolder(const QString &dataFolder);
void runPlugin(QObject *owner, const QString &dataFolder, bool enabled, const QString &name,
               std::function<void(const Result &)> done);

} // namespace PyHelper
