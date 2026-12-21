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
QString script();

// Keeps only http(s) entries, drops duplicates and cuts over-long text. Entries past the limit are
// counted in Result::skipped.
Result parse(const QByteArray &reply);

// Starts the helper; `args` is sent as the request's "args" object (for example {"user": "..."}).
// `done` is called exactly once on `owner`'s thread (not if `owner` dies first).
void run(QObject *owner, const QString &source, std::function<void(const Result &)> done,
         const QJsonObject &args = {});

} // namespace PyHelper
