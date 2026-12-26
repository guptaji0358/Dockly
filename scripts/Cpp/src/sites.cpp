#include "sites.h"

#include "appcore.h"
#include "lhtypes.h"
#include "rusttext.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrl>
#include <QUuid>
#include <algorithm>

namespace {
constexpr int kSuggestMin = 5; // loose links on one host before we offer to make it a site

QString fileUrl(const QString &path)
{
    return path.isEmpty() ? QString() : QUrl::fromLocalFile(path).toString();
}

struct Preset
{
    const char *id, *name, *hosts, *groupBy, *icon, *color;
};
const Preset kPresets[] = {
    {"github", "GitHub", "github.com", "path", "github", "#E2E8F0"},
    {"chatgpt", "ChatGPT", "chatgpt.com,chat.openai.com", "none", "web", "#10A37F"},
    {"claude", "Claude", "claude.ai", "none", "web", "#D97757"},
    {"gemini", "Gemini", "gemini.google.com", "none", "web", "#8AB4F8"},
    {"youtube", "YouTube", "youtube.com,youtu.be", "none", "web", "#FF4D4D"},
};

const char *const kPalette[] = {"#4C8DFF", "#FFA94D", "#F06595", "#3DDC97", "#A78BFA", "#22D3EE", "#FACC15", "#FB7185"};
// "docs.example.com" -> "Example"
QString siteLabel(const QString &host)
{
    QString label = Rust::text([&](uint16_t *out, uint32_t capacity, uint32_t *count) {
        return dn_site_label(Rust::units(host), Rust::length(host), out, capacity, count);
    });
    if (!label.isEmpty())
        label[0] = label[0].toUpper();
    return label;
}
} // namespace

Sites::Sites(AppCore *core)
    : QObject(core)
    , m_core(core)
{
}

// The matching rules live in native/src/sites.rs; QUrl does the URL parsing here.
QString Sites::normalizeHost(const QString &s)
{
    return Rust::text([&](uint16_t *out, uint32_t capacity, uint32_t *count) {
        return dn_site_normalize_host(Rust::units(s), Rust::length(s), out, capacity, count);
    });
}

// ---------------------------------------------------------------------------
// Storage
// ---------------------------------------------------------------------------

void Sites::seedPresets()
{
    for (const Preset &p : kPresets) {
        const QString id = QString::fromLatin1(p.id);
        Site s;
        s.id = id;
        s.name = QString::fromLatin1(p.name);
        s.hosts = QString::fromLatin1(p.hosts).split(',');
        s.groupBy = QString::fromLatin1(p.groupBy);
        s.icon = QString::fromLatin1(p.icon);
        s.color = QString::fromLatin1(p.color);
        m_sites.append(s);
    }
}

void Sites::load(const QString &dir)
{
    m_dir = dir;
    m_path = dir + QStringLiteral("/sites.json");
    m_sites.clear();
    m_dismissed.clear();

    QFile f(m_path);
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
        f.close();
        for (const QJsonValue &v : root["sites"].toArray()) {
            const QJsonObject o = v.toObject();
            Site s;
            s.id = o["id"].toString();
            s.name = o["name"].toString();
            s.groupBy = o["groupBy"].toString(QStringLiteral("none"));
            s.icon = o["icon"].toString(QStringLiteral("web"));
            s.color = o["color"].toString(QStringLiteral("#4C8DFF"));
            s.autoFile = o["autoFile"].toBool(true);
            s.placeLinks = o["placeLinks"].toBool(false);
            s.image = o["image"].toString();
            if (!s.image.isEmpty() && !QFile::exists(s.image))
                s.image.clear();
            for (const QJsonValue &h : o["hosts"].toArray())
                s.hosts << normalizeHost(h.toString());
            s.hosts.removeAll(QString());
            if (!s.id.isEmpty() && !s.name.isEmpty() && !s.hosts.isEmpty())
                m_sites.append(s);
        }
        for (const QJsonValue &d : root["dismissed"].toArray())
            m_dismissed.insert(d.toString());
        if (root.contains("sites"))
            return;
        // damaged or truncated: keep it, the presets are about to be written over it
        QFile::remove(m_path + QStringLiteral(".bad"));
        QFile::copy(m_path, m_path + QStringLiteral(".bad"));
        qWarning("sites.json could not be read; a copy was kept as sites.json.bad");
    }
    seedPresets();
    save();
}

void Sites::save() const
{
    if (m_path.isEmpty())
        return;
    QJsonArray arr;
    for (const Site &s : m_sites) {
        QJsonObject o;
        o["id"] = s.id;
        o["name"] = s.name;
        o["hosts"] = QJsonArray::fromStringList(s.hosts);
        o["groupBy"] = s.groupBy;
        o["icon"] = s.icon;
        o["color"] = s.color;
        o["autoFile"] = s.autoFile;
        o["placeLinks"] = s.placeLinks;
        o["image"] = s.image;
        arr.append(o);
    }
    QJsonObject root;
    root["sites"] = arr;
    root["dismissed"] = QJsonArray::fromStringList(QStringList(m_dismissed.cbegin(), m_dismissed.cend()));
    QSaveFile f(m_path); // never leaves a half-written file behind
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        f.commit();
    }
}

// ---------------------------------------------------------------------------
// Matching
// ---------------------------------------------------------------------------

int Sites::siteForUrl(const QString &url, QString *matchedHost) const
{
    const QUrl u(url);
    const QString scheme = u.scheme().toLower();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
        return -1;
    QString host = u.host().toLower();
    if (host.startsWith(QLatin1String("www.")))
        host.remove(0, 4);
    if (host.isEmpty())
        return -1;
    for (int i = 0; i < m_sites.size(); ++i)
        for (const QString &h : m_sites[i].hosts)
            if (dn_site_host_matches(Rust::units(host), Rust::length(host), Rust::units(h), Rust::length(h)) == 1) {
                if (matchedHost)
                    *matchedHost = h;
                return i;
            }
    return -1;
}

// "" when the link can't be placed in a group (e.g. github.com/someone has no repo part)
QString Sites::groupNameFor(const Site &s, const QString &url, const QString &matchedHost) const
{
    const QUrl u(url);
    const QString host = u.host().toLower(), path = u.path();
    const uint32_t by = s.groupBy == QLatin1String("path") ? DN_GROUP_BY_PATH
                        : s.groupBy == QLatin1String("subdomain") ? DN_GROUP_BY_SUBDOMAIN
                                                                  : 0u;
    return Rust::text([&](uint16_t *out, uint32_t capacity, uint32_t *count) {
        return dn_site_group_name(by, Rust::units(s.name), Rust::length(s.name), Rust::units(host), Rust::length(host),
                                  Rust::units(matchedHost), Rust::length(matchedHost), Rust::units(path),
                                  Rust::length(path), out, capacity, count);
    });
}

QString Sites::findOrCreateGroup(const QString &name)
{
    for (const QVariant &cv : m_core->collectionsList()) {
        const QVariantMap c = cv.toMap();
        if (c.value("name").toString().compare(name, Qt::CaseInsensitive) == 0)
            return c.value("id").toString();
    }
    return m_core->createSiteGroup(name);
}

void Sites::autoFile(const QString &itemId)
{
    const Item it = m_core->item(itemId);
    if (it.id.isEmpty() || it.category != LH::Web)
        return;
    QString host;
    const int idx = siteForUrl(it.target, &host);
    if (idx < 0 || !m_sites[idx].autoFile)
        return;
    const QString name = groupNameFor(m_sites[idx], it.target, host);
    if (name.isEmpty())
        return;
    const QString col = findOrCreateGroup(name);
    if (!col.isEmpty())
        m_core->addToCollection(col, {itemId});
}

// ---------------------------------------------------------------------------
// Groups
// ---------------------------------------------------------------------------

Sites::Snapshot Sites::snapshot() const
{
    Snapshot snap;
    snap.collections = m_core->collectionsList();
    for (const QVariant &rv : m_core->membershipRows()) {
        const QVariantMap r = rv.toMap();
        snap.members[r.value("collection").toString()].append(
            {r.value("id").toString(), r.value("name").toString(), r.value("target").toString()});
    }
    for (const QString &id : m_core->placedItemIds())
        snap.placed.insert(id);
    for (const QVariant &cv : snap.collections) {
        const QString cid = cv.toMap().value("id").toString();
        snap.site.insert(cid, siteOfMembers(snap.members.value(cid)));
    }
    return snap;
}

// The one site all these links belong to, or -1 when there are none or they mix sites
int Sites::siteOfMembers(const QVector<Member> &links) const
{
    int site = -1;
    for (const Member &m : links) {
        const int i = siteForUrl(m.target);
        if (i < 0 || (site >= 0 && i != site))
            return -1;
        site = i;
    }
    return site;
}

QSet<QString> Sites::siteGroupIds() const
{
    const Snapshot snap = snapshot();
    QSet<QString> out;
    for (const QVariant &cv : snap.collections) {
        const QVariantMap c = cv.toMap();
        const QString cid = c.value("id").toString();
        if (!c.value("own").toBool() && snap.site.value(cid, -1) >= 0)
            out.insert(cid);
    }
    return out;
}

bool Sites::isSiteGroup(const QString &collectionId) const
{
    if (m_core->item(collectionId).category != LH::Collection) // only collections can be groups: no member query
        return false;
    return siteGroupIds().contains(collectionId);
}

QVector<Sites::Group> Sites::groupsOf(const Snapshot &snap, int siteIndex) const
{
    QVector<Group> found;
    for (const QVariant &cv : snap.collections) {
        const QVariantMap c = cv.toMap();
        const QString cid = c.value("id").toString();
        if (snap.site.value(cid, -1) == siteIndex)
            found.append(Group{cid, c.value("name").toString(), {}});
    }
    std::sort(found.begin(), found.end(), [](const Group &a, const Group &b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    QVector<Group> out;
    for (Group &g : found) {
        for (const Member &m : snap.members.value(g.id))
            if (!snap.placed.contains(m.id)) // placed in a Deck tab: shown only there
                g.links.append(m);
        if (!g.links.isEmpty()) // every link of this group is in a Deck tab: the group disappears from the site
            out.append(g);
    }
    return out;
}

QVariantList Sites::groupVariants(const QVector<Group> &groups, int siteIndex) const
{
    const bool byPath = siteIndex >= 0 && siteIndex < m_sites.size() && m_sites[siteIndex].groupBy == QLatin1String("path");
    QVariantList out;
    for (const Group &g : groups) {
        QVariantList links;
        for (const Member &m : g.links) {
            const QUrl u(m.target);
            QString path = u.path();
            if (path.startsWith('/'))
                path.remove(0, 1);
            links.append(QVariantMap{{"id", m.id}, {"name", m.name}, {"path", byPath ? path : u.host() + u.path()}});
        }
        out.append(QVariantMap{{"id", g.id}, {"name", g.name}, {"links", links}});
    }
    return out;
}

QVariantList Sites::groups(int siteIndex) const
{
    return groupVariants(groupsOf(snapshot(), siteIndex), siteIndex);
}

QStringList Sites::viewIds(int siteIndex, const QString &search) const
{
    const QString needle = search.trimmed();
    QStringList out;
    QSet<QString> seen;
    for (const Group &g : groupsOf(snapshot(), siteIndex)) {
        for (const Member &m : g.links) {
            if (seen.contains(m.id))
                continue;
            seen.insert(m.id);
            if (!needle.isEmpty() && !m.name.contains(needle, Qt::CaseInsensitive) && !m.target.contains(needle, Qt::CaseInsensitive))
                continue;
            out << m.id;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Listing and editing rules
// ---------------------------------------------------------------------------

SiteRule Sites::ruleFor(const QString &url) const
{
    const int i = siteForUrl(url);
    if (i < 0)
        return {};
    return {m_sites[i].id, m_sites[i].name, m_sites[i].placeLinks};
}

QVariantList Sites::list() const
{
    const Snapshot snap = snapshot();
    QVariantList out;
    for (int i = 0; i < m_sites.size(); ++i) {
        const Site &s = m_sites[i];
        const QVector<Group> groups = groupsOf(snap, i);
        int linkCount = 0;
        for (const Group &g : groups)
            linkCount += g.links.size();
        out.append(QVariantMap{{"index", i}, {"id", s.id}, {"name", s.name}, {"hosts", s.hosts},
                               {"hostsText", s.hosts.join(QStringLiteral(", "))}, {"groupBy", s.groupBy},
                               {"autoFile", s.autoFile}, {"placeLinks", s.placeLinks}, {"icon", s.icon}, {"color", s.color},
                               {"image", fileUrl(s.image)}, {"groups", groups.size()}, {"links", linkCount}});
    }
    return out;
}

QVariantMap Sites::match(const QString &url) const
{
    QVariantMap out{{"exists", !m_core->findWeb(url).isEmpty()}, {"host", normalizeHost(QUrl(url).host())}};
    QString host;
    const int idx = siteForUrl(url, &host);
    if (idx >= 0) {
        out["site"] = m_sites[idx].name;
        out["autoFile"] = m_sites[idx].autoFile;
        out["group"] = m_sites[idx].autoFile ? groupNameFor(m_sites[idx], url, host) : QString();
    }
    return out;
}

QVariantList Sites::overview() const
{
    constexpr int kMaxLinks = 300; // per site, keeps /ping small
    const Snapshot snap = snapshot();
    QVariantList out;
    for (int i = 0; i < m_sites.size(); ++i) {
        const Site &s = m_sites[i];
        int budget = kMaxLinks;
        QVariantList groups;
        for (const Group &g : groupsOf(snap, i)) {
            QVariantList links;
            for (const Member &m : g.links) {
                if (budget-- <= 0)
                    break;
                links.append(QVariantMap{{"name", m.name}, {"url", m.target}});
            }
            groups.append(QVariantMap{{"id", g.id}, {"name", g.name}, {"links", links}});
        }
        out.append(QVariantMap{{"id", s.id}, {"name", s.name}, {"hosts", s.hosts}, {"groupBy", s.groupBy},
                               {"autoFile", s.autoFile}, {"groups", groups}});
    }
    return out;
}

QVariantList Sites::dockEntries() const
{
    const Snapshot snap = snapshot();
    QVariantList out;
    for (int i = 0; i < m_sites.size(); ++i)
        if (!groupsOf(snap, i).isEmpty())
            out.append(QVariantMap{{"name", m_sites[i].name}, {"cat", LH::SiteViewBase + i},
                                   {"icon", m_sites[i].icon}, {"col", m_sites[i].color},
                                   {"image", fileUrl(m_sites[i].image)}});
    return out;
}

// Copies a picked image into <data>/siteicons under a fresh name (so icon caches never show the old
// one), or drops the picture when removeImage is set.
void Sites::applyImage(Site &s, const QVariantMap &in) const
{
    if (in.value("removeImage").toBool())
        s.image.clear();
    const QString picked = in.value("pickedImage").toString();
    if (picked.isEmpty() || !QImageReader(picked).canRead())
        return;
    const QString dir = m_dir + QStringLiteral("/siteicons");
    QDir().mkpath(dir);
    const QString dest = QStringLiteral("%1/%2_%3.%4")
                             .arg(dir, s.id.isEmpty() ? QStringLiteral("new") : s.id)
                             .arg(QDateTime::currentMSecsSinceEpoch())
                             .arg(QFileInfo(picked).suffix().toLower());
    if (QFile::copy(picked, dest))
        s.image = dest;
}

QStringList Sites::parseHosts(const QVariant &h) const
{
    const QStringList raw = h.typeId() == QMetaType::QString ? h.toString().split(QRegularExpression("[,;\\s]+"), Qt::SkipEmptyParts)
                                                              : h.toStringList();
    QStringList out;
    for (const QString &x : raw) {
        const QString n = normalizeHost(x);
        if (!n.isEmpty() && !out.contains(n))
            out << n;
    }
    return out;
}

QString Sites::hostConflict(const QVariant &hosts, const QString &selfId) const
{
    const QStringList mine = parseHosts(hosts);
    for (const Site &other : m_sites) {
        if (!selfId.isEmpty() && other.id == selfId)
            continue;
        for (const QString &theirs : other.hosts)
            for (const QString &h : mine)
                // same rule as siteForUrl: a host covers its subdomains, so either one covering the other clashes
                if (dn_site_host_matches(Rust::units(h), Rust::length(h), Rust::units(theirs), Rust::length(theirs)) == 1
                    || dn_site_host_matches(Rust::units(theirs), Rust::length(theirs), Rust::units(h), Rust::length(h)) == 1)
                    return other.name;
    }
    return {};
}

bool Sites::saveSite(const QVariantMap &in)
{
    Site s;
    s.name = in.value("name").toString().trimmed();
    s.hosts = parseHosts(in.value("hosts"));
    if (s.name.isEmpty() || s.hosts.isEmpty())
        return false;
    s.id = in.value("id").toString();
    if (!hostConflict(QVariant::fromValue(s.hosts), s.id).isEmpty())
        return false; // the dialog shows which site already has the host
    const QString gb = in.value("groupBy").toString();
    s.groupBy = (gb == QLatin1String("path") || gb == QLatin1String("subdomain")) ? gb : QStringLiteral("none");
    s.autoFile = in.value("autoFile", true).toBool();
    s.placeLinks = in.value("placeLinks", false).toBool();
    s.icon = in.value("icon", QStringLiteral("web")).toString();
    if (s.icon.isEmpty())
        s.icon = QStringLiteral("web");
    s.color = in.value("color", QStringLiteral("#4C8DFF")).toString();

    bool replaced = false;
    for (Site &old : m_sites)
        if (!s.id.isEmpty() && old.id == s.id) {
            s.image = old.image; // keeps the current picture unless changed below
            replaced = true;
            applyImage(s, in);
            if (s.image != old.image && !old.image.isEmpty())
                QFile::remove(old.image);
            old = s;
        }
    if (!replaced) {
        s.id = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
        applyImage(s, in);
        m_sites.append(s);
    }
    save();
    emit changed();
    return true;
}

void Sites::removeSite(const QString &id)
{
    for (int i = 0; i < m_sites.size(); ++i)
        if (m_sites[i].id == id) {
            if (!m_sites[i].image.isEmpty())
                QFile::remove(m_sites[i].image);
            m_sites.removeAt(i);
            break;
        }
    save();
    m_core->notifyItemsChanged(); // its group is an ordinary collection now: the item model must rebuild
    emit changed();
}

// ---------------------------------------------------------------------------
// Tidy-up of links that were added before a site existed
// ---------------------------------------------------------------------------

QMultiMap<QString, QString> Sites::looseByGroup() const
{
    QMultiMap<QString, QString> out;
    for (const QString &id : m_core->queryIds(LH::ModeCategory, LH::Web, QString(), QString())) {
        const Item it = m_core->item(id);
        QString host;
        const int idx = siteForUrl(it.target, &host);
        if (idx < 0 || !m_sites[idx].autoFile)
            continue;
        const QString name = groupNameFor(m_sites[idx], it.target, host);
        if (!name.isEmpty())
            out.insert(name, id);
    }
    return out;
}

int Sites::looseCount() const { return looseByGroup().size(); }

int Sites::organizeAll()
{
    const QMultiMap<QString, QString> loose = looseByGroup();
    int moved = 0;
    for (const QString &name : loose.uniqueKeys()) {
        const QString col = findOrCreateGroup(name);
        if (col.isEmpty())
            continue;
        const QStringList ids = loose.values(name);
        m_core->addToCollection(col, ids);
        moved += ids.size();
    }
    if (moved)
        m_core->message(QStringLiteral("Organized %1 link(s) into their sites.").arg(moved));
    return moved;
}

// ---------------------------------------------------------------------------
// Suggestions
// ---------------------------------------------------------------------------

QVariantList Sites::suggestions() const
{
    QMap<QString, int> counts;
    for (const QString &id : m_core->queryIds(LH::ModeCategory, LH::Web, QString(), QString())) {
        const QString target = m_core->item(id).target;
        if (siteForUrl(target) >= 0)
            continue;
        const QUrl u(target);
        if (u.scheme() != QLatin1String("http") && u.scheme() != QLatin1String("https"))
            continue;
        const QString host = normalizeHost(u.host());
        if (!host.isEmpty() && !m_dismissed.contains(host))
            counts[host]++;
    }
    QVector<QPair<int, QString>> ranked;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
        if (it.value() >= kSuggestMin)
            ranked.append({it.value(), it.key()});
    std::sort(ranked.begin(), ranked.end(), [](const auto &a, const auto &b) { return a.first > b.first; });

    QVariantList out;
    for (const auto &r : ranked.mid(0, 3)) {
        const QString label = siteLabel(r.second);
        out.append(QVariantMap{{"host", r.second}, {"name", label}, {"count", r.first}});
    }
    return out;
}

bool Sites::acceptSuggestion(const QString &host)
{
    const QString h = normalizeHost(host);
    const QString label = siteLabel(h);
    const int n = int(sizeof(kPalette) / sizeof(kPalette[0]));
    if (!saveSite({{"name", label}, {"hosts", h}, {"groupBy", "none"}, {"icon", "web"},
                   {"color", QString::fromLatin1(kPalette[qHash(h) % n])}, {"autoFile", true}}))
        return false;
    organizeAll();
    return true;
}

void Sites::dismissSuggestion(const QString &host)
{
    m_dismissed.insert(normalizeHost(host));
    save();
    emit changed();
}
