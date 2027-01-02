#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

// "Locate Again": where did a moved card go? Reads only the file system, so it runs on a worker thread.
namespace Relocate {

// An installed program as the catalog or a Start menu shortcut reports it.
struct App {
    QString name;
    QString target; // exe path, or shell:AppsFolder\<id>
    QString installDir;
};

struct Request {
    QString name;      // the card's name
    QString oldTarget; // where it used to be
    bool program = false;
    bool folder = false;
    QVector<App> apps;      // catalog entries; programs only
    QStringList shortcutDirs; // Start menu folders to read; programs only
    QStringList roots;      // searched in this order, all of them level by level
    int budgetMs = 10000;
};

struct Result {
    QStringList paths;    // best first, at most five
    bool certain = false; // paths[0] can be used without asking
};

Result find(const Request &r);

// The usual places for a card of this kind, including the other local drives.
QStringList searchRoots(const QString &oldTarget, bool program);

} // namespace Relocate
