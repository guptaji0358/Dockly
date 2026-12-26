#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVector>

class AppCore;

// What the site rules say about one URL, for the Deck tab picker and placement checks.
struct SiteRule
{
    QString id, name;          // empty when no site matches
    bool placeLinks = false;   // the site's links may be placed in Deck tabs
};

// A "site" is a user-editable rule: a name, the hosts it covers (chatgpt.com, github.com, ...), and how
// its links are grouped. Web shortcuts that match a site are filed into that site's groups
// automatically, and each site gets its own page and dock icon. GitHub is just one preset.
// Rules live in sites.json next to the databases.
class Sites : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList list READ list NOTIFY changed)

public:
    explicit Sites(AppCore *core);

    void load(const QString &dir); // reads sites.json, seeding the presets on first run
    void autoFile(const QString &itemId); // called for every newly added web shortcut

    // dock / page view of one site: the links of every group, ordered by group name
    QStringList viewIds(int siteIndex, const QString &search) const;
    bool isSiteGroup(const QString &collectionId) const; // a collection holding only links of one site
    QSet<QString> siteGroupIds() const;                  // all such collections, computed in one pass
    SiteRule ruleFor(const QString &url) const;            // the site a URL belongs to, if any

    QVariantList list() const;
    QString findOrCreateGroup(const QString &name);
    QVariantMap match(const QString &url) const;   // {exists, host, site?, group?, autoFile?} for the browser extension
    QVariantList overview() const;                 // [{id, name, hosts, groupBy, autoFile, groups: [{id, name, links: [{name, url}]}]}]
    Q_INVOKABLE QVariantList groups(int siteIndex) const; // [{id, name, links: [{id, name, path}]}]
    Q_INVOKABLE QVariantList dockEntries() const;         // sites that have groups: [{name, cat, icon, col}]

    // {id?, name, hosts, groupBy, autoFile, placeLinks, icon, color, pickedImage? (file to copy in), removeImage?}
    Q_INVOKABLE bool saveSite(const QVariantMap &site);
    Q_INVOKABLE void removeSite(const QString &id);
    // name of another site that already covers one of these hosts ("" when none); selfId is the site being edited
    Q_INVOKABLE QString hostConflict(const QVariant &hosts, const QString &selfId) const;

    // loose web links that match a site but sit in no group yet, and a one-click tidy-up
    Q_INVOKABLE int looseCount() const;
    Q_INVOKABLE int organizeAll();

    // hosts you have many loose links on but no site for yet: [{host, name, count}]
    Q_INVOKABLE QVariantList suggestions() const;
    Q_INVOKABLE bool acceptSuggestion(const QString &host);
    Q_INVOKABLE void dismissSuggestion(const QString &host);

signals:
    void changed();

private:
    struct Site
    {
        QString id, name, groupBy, icon, color;
        QString image; // optional picture of the user's own, shown instead of the icon
        QStringList hosts;
        bool autoFile = true;
        bool placeLinks = false; // its links can be placed in custom Deck tabs
    };

    void save() const;
    QStringList parseHosts(const QVariant &hosts) const; // typed text or list -> normalized, unique hosts
    void applyImage(Site &s, const QVariantMap &in) const;
    void seedPresets();
    int siteForUrl(const QString &url, QString *matchedHost = nullptr) const;
    QString groupNameFor(const Site &s, const QString &url, const QString &matchedHost) const;
    struct Member
    {
        QString id, name, target;
    };
    // Everything the group views need, read with three queries however many sites and collections there are
    struct Snapshot
    {
        QVariantList collections;                       // collectionsList(): {id, name, own}
        QHash<QString, int> site;                       // collection id -> its site index, -1 when none
        QHash<QString, QVector<Member>> members;        // collection id -> members in order
        QSet<QString> placed;                           // items shown in a Deck tab
    };
    struct Group
    {
        QString id, name;
        QVector<Member> links; // the links that are not placed in a Deck tab
    };
    Snapshot snapshot() const;
    int siteOfMembers(const QVector<Member> &links) const;
    QVector<Group> groupsOf(const Snapshot &snap, int siteIndex) const;
    QVariantList groupVariants(const QVector<Group> &groups, int siteIndex) const;
    QMultiMap<QString, QString> looseByGroup() const; // group name -> item ids
    static QString normalizeHost(const QString &s);

    AppCore *m_core;
    QString m_path;
    QString m_dir;
    QVector<Site> m_sites;
    QSet<QString> m_dismissed;
};
