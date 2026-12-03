#pragma once

// The C++ that native/src/{add_item,filter}.rs replaced, kept only as the reference for the
// differential tests in core_test.

#include <QSet>
#include <QStringList>
#include <QVector>

#include "lhtypes.h"

namespace Ref {

inline QString completeUrl(const QString &raw)
{
    QString t = raw.trimmed();
    if (t.isEmpty())
        return t;
    if (!t.contains(QLatin1String("://")) && !t.startsWith(QLatin1String("mailto:")))
        t.prepend(QStringLiteral("https://"));
    return t;
}

inline QString webName(QString host, const QString &target)
{
    if (host.startsWith(QLatin1String("www.")))
        host.remove(0, 4);
    return host.isEmpty() ? target : host;
}

inline int dropCategory(const QString &ext, int hintCategory)
{
    static const QSet<QString> programs = {"exe", "lnk", "bat", "cmd"};
    static const QSet<QString> media = {"mp4", "mkv", "avi", "mov", "webm", "mp3", "wav", "flac", "ogg", "m4a",
                                        "png", "jpg", "jpeg", "gif", "bmp", "webp", "svg"};
    int cat = LH::Document;
    if (programs.contains(ext))
        cat = LH::Software;
    else if (media.contains(ext))
        cat = LH::Entertainment;
    else if (hintCategory >= 0 && hintCategory != LH::Collection && hintCategory != LH::Web)
        cat = hintCategory;
    return cat;
}

struct Filter {
    QString word;
    bool picked = false;
    QString needle;
};

inline Filter parseFilter(const QString &query)
{
    QString lead = query;
    while (lead.startsWith(QLatin1Char(' ')))
        lead.remove(0, 1);
    const QString body = lead.mid(1);
    const int sp = body.indexOf(QLatin1Char(' '));
    Filter f;
    f.word = body.left(sp < 0 ? -1 : sp).toLower();
    f.picked = sp >= 0;
    if (f.picked)
        f.needle = body.mid(sp + 1).trimmed();
    return f;
}

inline bool filterOffers(const QString &word, const QString &name, const QString &alias)
{
    return word.isEmpty() || name.startsWith(word) || alias.startsWith(word);
}

// categories are (name, alias) pairs; the answer is a category index, categories.size() + a tag
// index, or -1
inline int chooseFilter(const QString &word, const QVector<QPair<QString, QString>> &categories,
                        const QStringList &tags)
{
    int chosen = -1;
    auto category = [&](bool exact) {
        for (int i = 0; i < categories.size(); ++i)
            if (exact ? (word == categories[i].first || word == categories[i].second)
                      : (categories[i].first.startsWith(word) || categories[i].second.startsWith(word))) {
                chosen = i;
                return true;
            }
        return false;
    };
    auto tagNamed = [&](bool exact) {
        for (int i = 0; i < tags.size(); ++i)
            if (exact ? tags[i] == word : tags[i].startsWith(word)) {
                chosen = int(categories.size()) + i;
                return true;
            }
        return false;
    };
    if (!category(true) && !tagNamed(true) && !category(false) && !tagNamed(false))
        return -1;
    return chosen;
}

} // namespace Ref
