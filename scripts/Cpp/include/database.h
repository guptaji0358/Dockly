#pragma once

#include "item.h"
#include "sites.h"
#include "softwarescanner.h"
#include <functional>

#include <QHash>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QVariantList>

// Two SQLite files, queried on demand so nothing large lives in RAM:
//   library.db - the user's cards, collection membership, recents
//   catalog.db - hidden catalog of detected software (only filled on request)
class Database
{
public:
    ~Database();
    void close(); // safe to call more than once
    bool open(const QString &dir);
    bool libraryIsNew() const { return m_libraryIsNew; }

    // --- library: items --------------------------------------------------
    bool getItem(const QString &id, Item &out) const;
    // hidePlaced: UI listings leave out items placed in a custom Deck tab (only when the search is empty)
    QStringList queryIds(int mode, int category, const QString &search, const QString &collectionId,
                         int recentLimit, const QString &tag = {}, bool hidePlaced = false) const;
    bool isOpen() const { return m_open; }
    bool insertItem(const Item &it);
    void setTags(const QString &id, const QStringList &tags);
    QVariantList tagCounts(int category) const; // [{tag, count}], most used first
    bool updateItem(const Item &it);
    void setIcon(const QString &id, const QString &icon);
    void setFavorite(const QString &id, bool favorite);
    void setGuard(const QString &id, bool on); // Background Process Guard switch of a program card
    void setLastOpened(const QString &id);
    void deleteItem(const QString &id);
    QString findByNorm(int category, const QString &norm) const;
    int itemCount() const;

    // --- library: collections / recents ----------------------------------
    QStringList members(const QString &collectionId) const;
    int memberCount(const QString &collectionId) const;
    bool addMember(const QString &collectionId, const QString &itemId);
    void removeMember(const QString &collectionId, const QString &itemId);
    void moveMember(const QString &collectionId, const QString &itemId, int toRow);
    QVariantList collections() const;
    QVariantList allMembers() const; // every membership row at once: [{collection, id, name, target}]
    QStringList placedItemIds() const; // ids placed in any Deck tab, one query
    QVariantList addable(const QString &collectionId, int limit) const;
    void touchRecent(const QString &id);
    void trimRecents(int cap);

    // --- custom Deck tabs (placement tables; the item itself is never copied or changed) ------
    QVariantList deckTabs() const;                                  // [{id,name,icon,pos,types}] by pos
    QString addDeckTab(const QString &name, const QString &icon, int types);
    bool updateDeckTab(const QString &id, const QString &name, const QString &icon, int types);
    bool reorderDeckTabs(const QStringList &order);
    void deleteDeckTab(const QString &id);                          // placements go, resources stay
    bool placeItem(const QString &itemId, const QString &tabId);    // assign or move (one statement)
    void unplaceItem(const QString &itemId);
    QString placementTab(const QString &itemId) const;              // "" when not placed
    QStringList placedIn(const QString &tabId) const;               // item ids in tab order
    // Site-grouped web links are placeable only when their site has placeLinks on (see setSiteRules)
    bool isPlaceable(const QString &itemId) const;
    // site rule of a URL, supplied by the owner (AppCore/Sites); without one no site matches
    void setSiteRules(std::function<SiteRule(const QString &url)> rules) { m_siteRules = std::move(rules); }
    // picker rows: [{id,name,cat (built-in list to return to),grouped,tabId,site,siteId}] for Software, Browser and Web.
    // grouped: a site-group link that cannot be placed; site/siteId: the site of a site-group link ("" otherwise)
    QVariantList placementCandidates() const;

    // --- validation -------------------------------------------------------
    QVector<Item> checkRows() const;                  // id/category/target/status only
    bool applyStatuses(const QHash<QString, int> &s); // returns true if anything changed

    // --- catalog ------------------------------------------------------------
    int replaceCatalog(const QVector<ScannedApp> &apps);
    QVariantList catalog(const QString &search, int limit) const;
    int catalogCount() const;
    int pruneCatalog(const std::function<bool(const QString &target)> &exists); // drops rows whose program is gone; library.db untouched

    // --- backup -------------------------------------------------------------
    QJsonObject exportAll() const;
    bool importAll(const QJsonObject &data); // replaces library contents

    // names of browsers this open moved from the Software list to the Browsers tab (empty when none)
    QStringList movedBrowsers() const { return m_movedBrowsers; }

private:
    QSqlDatabase lib() const { return QSqlDatabase::database(m_libConn); }
    QSqlDatabase cat() const { return QSqlDatabase::database(m_catConn); }
    static QString globText(const QString &s);
    static QVariantList runCatalogQuery(QSqlQuery &q);

    // one connection pair per instance, so several databases (e.g. tests) never share a connection name
    QString m_libConn = QStringLiteral("lh_library_%1").arg(quintptr(this), 0, 16);
    QString m_catConn = QStringLiteral("lh_catalog_%1").arg(quintptr(this), 0, 16);
    std::function<SiteRule(const QString &)> m_siteRules;
    SiteRule siteRuleOf(const QString &url) const { return m_siteRules ? m_siteRules(url) : SiteRule{}; }
    bool m_libraryIsNew = false;
    bool m_open = false;
    QStringList m_movedBrowsers;
};
