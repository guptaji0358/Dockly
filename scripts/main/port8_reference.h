#pragma once

// The C++ that native/src/{search,sites,dock,naming}.rs replaced, kept only as the reference for
// the differential tests in core_test.

#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QVector>

#include "softwarescanner.h"

namespace Ref {

inline int searchRank(const QString &name, const QString &needle, bool favorite)
{
    const QString n = name.toLower(), q = needle.toLower();
    int r = n == q ? 0 : n.startsWith(q) ? 1 : n.contains(' ' + q) ? 2 : n.contains(q) ? 3 : 4;
    return r * 2 + (favorite ? 0 : 1);
}

inline QString normalizeHost(const QString &sIn)
{
    QString s = sIn.trimmed().toLower();
    const int scheme = s.indexOf(QStringLiteral("://"));
    if (scheme >= 0)
        s.remove(0, scheme + 3);
    const int slash = s.indexOf('/');
    if (slash >= 0)
        s.truncate(slash);
    if (s.startsWith(QLatin1String("www.")))
        s.remove(0, 4);
    return s;
}

inline bool hostMatches(const QString &host, const QString &h)
{
    return host == h || host.endsWith(QLatin1Char('.') + h);
}

// host and path as QUrl reports them, host in lower case
inline QString groupName(const QString &groupBy, const QString &site, QString host, const QString &matched,
                         const QString &path)
{
    if (groupBy == QLatin1String("path")) {
        const QStringList seg = path.split('/', Qt::SkipEmptyParts);
        return seg.size() >= 2 ? site + QStringLiteral(" · ") + seg.first() : QString();
    }
    if (groupBy == QLatin1String("subdomain")) {
        if (host.startsWith(QLatin1String("www.")))
            host.remove(0, 4);
        if (host.size() > matched.size() + 1)
            return site + QStringLiteral(" · ") + host.left(host.size() - matched.size() - 1);
    }
    return site;
}

inline QString label(const QString &host)
{
    const QStringList parts = host.split('.');
    return parts.size() >= 2 ? parts[parts.size() - 2] : host;
}

// returns "open now"; score is updated in place
inline bool dockIntent(double &score, double speed, bool inEdge, bool held, bool wall, bool calm)
{
    constexpr int kTickMs = 100;
    if (!inEdge || held) {
        score = qMax(0.0, score - 2 * kTickMs);
        return false;
    }
    double gain = kTickMs;
    if (speed > 900)
        gain = -kTickMs;
    else if (speed > 250)
        gain = kTickMs / 3.0;
    else if (wall)
        gain = 2.0 * kTickMs;
    score = qMax(0.0, score + gain);
    if (score < (calm ? 700.0 : 300.0))
        return false;
    score = 0;
    return true;
}

// 0 stay, 1 hide, 2 keep timing; awayMs < 0 = clock not running
inline int dockLeave(bool onDock, bool held, bool approaching, double dist, double speed, qint64 awayMs)
{
    if (onDock || (!held && approaching && dist < 160))
        return 0;
    if (held && dist > 90)
        return 1;
    if (awayMs < 0)
        return 2;
    return awayMs >= (speed > 700 || dist > 350 ? 150 : 500) ? 1 : 2;
}

inline QString squash(QString s)
{
    s = s.toLower().trimmed();
    if (s.endsWith(QLatin1String(".exe")))
        s.chop(4);
    QString out;
    for (const QChar c : s)
        if (c.isLetterOrNumber())
            out += c;
    return out;
}

inline int nameQuality(const QString &nameIn, const QString &exePath)
{
    const QString name = nameIn.trimmed();
    if (name.isEmpty())
        return -1000;
    int q = 0;
    bool upper = false, lower = false;
    for (const QChar c : name) {
        upper = upper || c.isUpper();
        lower = lower || c.isLower();
    }
    const bool humanFormatted = name.contains(' ') || (upper && lower);
    if (name.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive)
        || (!humanFormatted && !exePath.isEmpty() && looksLikeExecutableName(name, exePath)))
        q -= 100;
    if (name.contains('\\') || name.contains('/') || name.contains(QLatin1String("://")))
        q -= 60;
    if (name.size() < 2)
        q -= 40;
    if (name.size() > 64)
        q -= 30;
    static const QRegularExpression versionish(QStringLiteral("\\d+\\.\\d+\\.\\d+|\\b(x64|x86|amd64|arm64|64-bit|32-bit)\\b"),
                                               QRegularExpression::CaseInsensitiveOption);
    if (versionish.match(name).hasMatch())
        q -= 25;
    if (name.contains(QLatin1String("operating system"), Qt::CaseInsensitive))
        q -= 30;
    static const QRegularExpression guid(QStringLiteral("^\\{?[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-"));
    if (guid.match(name).hasMatch())
        q -= 100;
    if (humanFormatted)
        q += 4;
    else if (lower && !upper)
        q -= 10;
    return q;
}

inline QString rankNames(const QVector<NameCandidate> &cands, const QString &exePath)
{
    int bestScore = -100000;
    QString best;
    for (int i = 0; i < cands.size(); ++i) {
        const QString text = cands[i].text.trimmed();
        if (text.isEmpty())
            continue;
        const QString sq = squash(stripVersionDecoration(text));
        int score = cands[i].prior + Ref::nameQuality(text, exePath);
        for (int j = 0; j < cands.size(); ++j) {
            if (i == j)
                continue;
            const QString other = squash(stripVersionDecoration(cands[j].text));
            if (sq.size() >= 3 && other.size() >= 3 && (sq == other || sq.contains(other) || other.contains(sq)))
                score += 15;
        }
        if (score > bestScore) {
            bestScore = score;
            best = text;
        }
    }
    return Ref::nameQuality(best, exePath) <= -50 ? QString() : best;
}

// all arguments already squashed
inline int exeScore(const QString &app, const QString &pub, const QString &b, const QString &desc, bool nested)
{
    static const QStringList auxiliary = {"update", "crash", "helper", "redist", "repair", "service", "agent", "report",
                                          "launcherhelper", "elevate", "notifier"};
    if (b.isEmpty())
        return 0;
    int score = 0;
    if (!app.isEmpty() && b == app)
        score = 1000;
    else if (!app.isEmpty() && b.size() >= 3 && (app.contains(b) || b.contains(app)))
        score = 200 + int(b.size());
    if (!app.isEmpty() && !desc.isEmpty() && (desc == app || (desc.size() >= 4 && (app.contains(desc) || desc.contains(app)))))
        score += 300;
    if (score == 0 && !pub.isEmpty() && b == pub)
        score = 50;
    if (score == 0)
        return 0;
    for (const QString &w : auxiliary)
        if (b.contains(w))
            score /= 4;
    if (nested)
        score -= 20;
    return score;
}

struct Entry {
    QString name, args; // name already simplified and lower-cased
    bool packaged = false;
    QString dir;        // empty when packaged
};

// for each entry, the earlier one it is folded into, or -1
inline QVector<int> mergePlan(const QVector<Entry> &e)
{
    auto nested = [](const QString &x, const QString &y) {
        return !x.isEmpty() && !y.isEmpty() && (x == y || x.startsWith(y + '/') || y.startsWith(x + '/'));
    };
    QHash<QString, int> aumidsByName;
    for (const Entry &a : e)
        if (a.packaged && a.args.isEmpty())
            aumidsByName[a.name]++;
    QVector<int> into(e.size(), -1);
    QVector<QStringList> dirs;
    for (const Entry &a : e)
        dirs.append(QStringList{a.dir});
    QSet<int> paired;
    for (int j = 1; j < e.size(); ++j) {
        for (int i = 0; i < j && into[j] < 0; ++i) {
            if (into[i] >= 0 || e[i].name != e[j].name)
                continue;
            const bool mixed = e[i].packaged != e[j].packaged;
            if (!mixed && e[i].args != e[j].args)
                continue;
            const bool pair = mixed && !paired.contains(i) && !paired.contains(j) && aumidsByName.value(e[i].name) == 1;
            bool closeBy = false;
            for (const QString &di : std::as_const(dirs[i]))
                closeBy = closeBy || nested(di, e[j].dir);
            if (!pair && !closeBy)
                continue;
            if (mixed && aumidsByName.value(e[i].name) != 1)
                continue;
            if (mixed)
                paired.insert(i), paired.insert(j);
            dirs[i] += dirs[j];
            into[j] = i;
        }
    }
    return into;
}

} // namespace Ref
