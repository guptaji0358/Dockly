#pragma once

#include <QString>

// Recognises web browser entries in the software catalog. Discovery itself is the software catalog
// (Scan this PC); this only tells which catalog entries are browsers and what kind of engine they use.
//
// Entries from the Apps folder (Store-style shortcuts such as Chrome and Edge) carry a
// "shell:AppsFolder\..." target instead of an .exe path, so the engine is also looked up in the
// entry's install directory.
class BrowserDiscovery
{
public:
    // "chromium" | "gecko" | "other" for a known executable name; "other" when not recognised.
    static QString browserTypeFor(const QString &exe);
    static bool isKnownExe(const QString &exe);

    // Engine of a catalog entry: from its target, or from a known browser executable in installDir.
    static QString engineFor(const QString &target, const QString &installDir);
    static bool isKnownEntry(const QString &target, const QString &installDir);
};
