#include "database.h"

#include <QFileInfo>
#include "browserdiscovery.h"

#include <algorithm>

#include <QRegularExpression>
#include <QFile>
#include <QJsonArray>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QVariantMap>

Database::~Database() { close(); }

void Database::close()
{
    if (!m_open)
        return; // also avoids touching QtSql after QCoreApplication is gone
    m_open = false;
    for (const QString &name : {m_libConn, m_catConn}) {
        {
            QSqlDatabase db = QSqlDatabase::database(name, false);
            if (db.isValid())
                db.close();
        }
        QSqlDatabase::removeDatabase(name);
    }
}

bool Database::open(const QString &dir)
{
    const QString libPath = dir + "/library.db";
    m_libraryIsNew = !QFile::exists(libPath);

    QSqlDatabase l = QSqlDatabase::addDatabase("QSQLITE", m_libConn);
    l.setDatabaseName(libPath);
    QSqlDatabase c = QSqlDatabase::addDatabase("QSQLITE", m_catConn);
    c.setDatabaseName(dir + "/catalog.db");
    if (!l.open() || !c.open())
        return false;
    m_open = true;

    QSqlQuery q(l);
    q.exec("PRAGMA journal_mode=WAL");
    q.exec("PRAGMA synchronous=NORMAL");
    q.exec("PRAGMA foreign_keys=ON");
    q.exec("CREATE TABLE IF NOT EXISTS items ("
           " id TEXT PRIMARY KEY, category INTEGER NOT NULL, name TEXT NOT NULL, target TEXT NOT NULL DEFAULT '',"
           " norm TEXT NOT NULL DEFAULT '', favorite INTEGER NOT NULL DEFAULT 0,"
           " last_opened TEXT, status INTEGER NOT NULL DEFAULT 0)");
    q.exec("ALTER TABLE items ADD COLUMN icon TEXT NOT NULL DEFAULT ''"); // fails harmlessly when it exists
    q.exec("ALTER TABLE items ADD COLUMN tags TEXT NOT NULL DEFAULT ''"); // comma-separated, fails harmlessly when it exists
    q.exec("ALTER TABLE items ADD COLUMN args TEXT NOT NULL DEFAULT ''"); // shortcut arguments; fails harmlessly when it exists
    q.exec("ALTER TABLE items ADD COLUMN guard INTEGER NOT NULL DEFAULT 1"); // Background Process Guard switch (1 = on); existing cards get 1; fails harmlessly when it exists
    q.exec("ALTER TABLE items ADD COLUMN browser_type TEXT NOT NULL DEFAULT ''"); // Browser cards: chromium | gecko | other; fails harmlessly when it exists
    q.exec("ALTER TABLE items ADD COLUMN own INTEGER NOT NULL DEFAULT 0"); // collection made by the user; fails harmlessly when it exists
    // Browsers saved as regular software before the Browsers tab existed: mark them (rows are kept,
    // only browser_type is set) so the Software tab can leave them out. Runs on every open; cheap.
    {
        QSqlQuery scan(l);
        QVector<std::pair<QString, QString>> found; // id, engine
        m_movedBrowsers.clear();
        if (scan.exec("SELECT id,target,name FROM items WHERE category=0 AND browser_type=''")) {
            while (scan.next()) {
                const QString engine = BrowserDiscovery::engineFor(scan.value(1).toString(), QString());
                if (engine != QLatin1String("other")) {
                    found.append({scan.value(0).toString(), engine});
                    m_movedBrowsers.append(scan.value(2).toString());
                }
            }
        }
        QSqlQuery mark(l);
        mark.prepare("UPDATE items SET browser_type=? WHERE id=?");
        for (const auto &[id, engine] : found) {
            mark.addBindValue(engine);
            mark.addBindValue(id);
            mark.exec();
        }
    }
    // Folders saved as documents before the Folders tab existed move there (1 = Document, 6 = Folder).
    // Network paths are left alone so that opening the library never waits on a share.
    {
        QSqlQuery scan(l);
        QStringList found;
        if (scan.exec("SELECT id,target FROM items WHERE category=1")) {
            while (scan.next()) {
                const QString target = scan.value(1).toString();
                if (target.startsWith(QLatin1String("\\\\")))
                    continue;
                const QFileInfo fi(target);
                if (fi.isDir() && !fi.isShortcut())
                    found << scan.value(0).toString();
            }
        }
        QSqlQuery move(l);
        move.prepare("UPDATE items SET category=6 WHERE id=?");
        for (const QString &id : std::as_const(found)) {
            move.addBindValue(id);
            move.exec();
        }
    }
    // VS Code projects saved as web shortcuts before they had their own tab move there (3 = Web, 7 = VSCode)
    q.exec("UPDATE items SET category=7 WHERE category=3 AND target LIKE 'vscode://file/%'");
    q.exec("CREATE INDEX IF NOT EXISTS idx_items_cat ON items(category, name COLLATE NOCASE)");
    q.exec("CREATE INDEX IF NOT EXISTS idx_items_norm ON items(category, norm)");
    q.exec("CREATE INDEX IF NOT EXISTS idx_items_fav ON items(favorite)");
    q.exec("CREATE TABLE IF NOT EXISTS members ("
           " collection_id TEXT NOT NULL REFERENCES items(id) ON DELETE CASCADE,"
           " item_id TEXT NOT NULL REFERENCES items(id) ON DELETE CASCADE,"
           " pos INTEGER NOT NULL, PRIMARY KEY(collection_id, item_id))");
    q.exec("CREATE TABLE IF NOT EXISTS recents ("
           " item_id TEXT PRIMARY KEY REFERENCES items(id) ON DELETE CASCADE, seq INTEGER NOT NULL)");
    // custom Deck tabs: a placement only names where an existing item is shown; the item is never changed
    q.exec("CREATE TABLE IF NOT EXISTS deck_tabs ("
           " id TEXT PRIMARY KEY, name TEXT NOT NULL, icon TEXT NOT NULL DEFAULT '',"
           " pos INTEGER NOT NULL, types INTEGER NOT NULL DEFAULT 0)");
    q.exec("CREATE TABLE IF NOT EXISTS deck_placements ("
           " item_id TEXT PRIMARY KEY REFERENCES items(id) ON DELETE CASCADE,"
           " tab_id TEXT NOT NULL REFERENCES deck_tabs(id) ON DELETE CASCADE, pos INTEGER NOT NULL)");
    // damaged or not a database: stay closed, so nothing pretends to save into it or back it up
    if (!q.exec("SELECT id,guard FROM items LIMIT 1")) {
        qWarning("library.db cannot be used: %s", qPrintable(q.lastError().text()));
        q.finish();
        m_open = false;
        return false;
    }

    // v1: duplicate keys of links keep the case of their path (older rows were lowercased as a whole)
    if (q.exec("PRAGMA user_version") && q.next() && q.value(0).toInt() < 1) {
        QVector<QPair<QString, QString>> keys;
        q.exec("SELECT id,target,args FROM items WHERE instr(target,'://')>0");
        while (q.next())
            keys.append({q.value(0).toString(), Item::normalizedLaunch(q.value(1).toString(), q.value(2).toString())});
        l.transaction();
        QSqlQuery up(l);
        up.prepare("UPDATE items SET norm=? WHERE id=?");
        bool ok = true;
        for (const auto &k : keys) {
            up.addBindValue(k.second);
            up.addBindValue(k.first);
            ok = up.exec() && ok;
        }
        if (ok && up.exec("PRAGMA user_version=1"))
            l.commit();
        else
            l.rollback();
    }
    if (q.exec("PRAGMA user_version") && q.next() && q.value(0).toInt() < 2)
        q.exec("PRAGMA user_version=2"); // v2: deck_tabs / deck_placements (tables above are CREATE IF NOT EXISTS)
    q.finish();

    QSqlQuery cq(c);
    cq.exec("PRAGMA journal_mode=WAL");
    // The catalog is a rebuildable cache, so a schema change just drops it (the next scan refills it).
    // v4: identity is target + shortcut arguments, so one exe can appear with different arguments.
    // v5: merge keys use canonical paths and cross-source duplicates are merged, so rows written by older
    //     scans (duplicates, stale spellings) are discarded. Only this cache is dropped, never library.db.
    if (cq.exec("PRAGMA user_version") && cq.next() && cq.value(0).toInt() < 5) {
        cq.exec("DROP TABLE IF EXISTS apps");
        cq.exec("PRAGMA user_version=5");
    }
    cq.exec("CREATE TABLE IF NOT EXISTS apps (target TEXT NOT NULL, name TEXT NOT NULL,"
            " publisher TEXT NOT NULL DEFAULT '', version TEXT NOT NULL DEFAULT '', install_dir TEXT NOT NULL DEFAULT '',"
            " sources INTEGER NOT NULL DEFAULT 0, args TEXT NOT NULL DEFAULT '', PRIMARY KEY(target, args))");
    cq.exec("CREATE INDEX IF NOT EXISTS idx_apps_name ON apps(name COLLATE NOCASE)");
    return true;
}

// SQLite's LIKE folds case for ASCII letters only, so "привет" never found "Привет". GLOB is case-sensitive
// but has character classes, so every letter with a case variant becomes "[xX]" and matches both cases.
// Returns the needle as a GLOB body with its wildcards escaped; callers add the surrounding '*'.
QString Database::globText(const QString &s)
{
    QString out;
    for (const QChar c : s) {
        if (c == QLatin1Char('*') || c == QLatin1Char('?') || c == QLatin1Char('[')) {
            out += QLatin1Char('[') + c + QLatin1Char(']');
            continue;
        }
        const QChar lo = c.toLower(), up = c.toUpper();
        if (lo == c && up == c) {
            out += c;
            continue;
        }
        QString cls;
        for (const QChar v : {c, lo, up})
            if (!cls.contains(v))
                cls += v;
        out += QLatin1Char('[') + cls + QLatin1Char(']');
    }
    return out;
}

// ---------------------------------------------------------------------------
// Items
// ---------------------------------------------------------------------------

static Item rowToItem(QSqlQuery &q)
{
    Item it;
    it.id = q.value(0).toString();
    it.category = LH::Category(q.value(1).toInt());
    it.name = q.value(2).toString();
    it.target = q.value(3).toString();
    it.favorite = q.value(4).toInt() != 0;
    it.lastOpened = QDateTime::fromString(q.value(5).toString(), Qt::ISODate);
    it.status = LH::Status(q.value(6).toInt());
    it.icon = q.value(7).toString();
    it.tags = Item::parseTags(q.value(8).toString());
    it.args = q.value(9).toString();
    it.guard = q.value(10).toInt() != 0;
    it.browserType = q.value(11).toString();
    it.ownList = q.value(12).toInt() != 0;
    return it;
}

bool Database::getItem(const QString &id, Item &out) const
{
    if (!m_open)
        return {};
    QSqlQuery q(lib());
    q.prepare("SELECT id,category,name,target,favorite,last_opened,status,icon,tags,args,guard,browser_type,own FROM items WHERE id=?");
    q.addBindValue(id);
    if (!q.exec() || !q.next())
        return false;
    out = rowToItem(q);
    return true;
}

QStringList Database::queryIds(int mode, int category, const QString &search, const QString &collectionId,
                               int recentLimit, const QString &tag, bool hidePlaced) const
{
    if (!m_open)
        return {};
    QString sql;
    QVariantList binds;
    QString where;
    const QString needle = search.trimmed();
    const QString wantTag = tag.trimmed().toLower();
    auto addSearch = [&](const QString &prefix) {
        if (!wantTag.isEmpty()) { // tags are stored as "a,b,c": match the whole tag between commas
            where += QStringLiteral(" AND (',' || %1tags || ',') GLOB ?").arg(prefix);
            binds << QStringLiteral("*,") + globText(wantTag) + QStringLiteral(",*");
        }
        if (needle.isEmpty())
            return;
        where += QStringLiteral(" AND (%1name GLOB ? OR %1target GLOB ? OR %1tags GLOB ?)").arg(prefix);
        const QString pat = QLatin1Char('*') + globText(needle) + QLatin1Char('*');
        binds << pat << pat << pat;
    };

    switch (mode) {
    case LH::ModeRecent:
        sql = "SELECT i.id FROM recents r JOIN items i ON i.id=r.item_id WHERE 1=1";
        addSearch("i.");
        sql += where + " ORDER BY r.seq DESC LIMIT " + QString::number(qMax(0, recentLimit));
        break;
    case LH::ModeMembers:
        sql = "SELECT i.id FROM members m JOIN items i ON i.id=m.item_id WHERE m.collection_id=?";
        binds.prepend(collectionId);
        addSearch("i.");
        sql += where + " ORDER BY m.pos";
        break;
    case LH::ModeDeckTab:
        sql = "SELECT i.id FROM deck_placements p JOIN items i ON i.id=p.item_id WHERE p.tab_id=?";
        binds.prepend(collectionId);
        addSearch("i.");
        sql += where + " ORDER BY p.pos";
        break;
    case LH::ModeFavorites:
        sql = "SELECT id FROM items WHERE favorite=1";
        addSearch(QString());
        sql += where + " ORDER BY name COLLATE NOCASE";
        break;
    default:
        sql = "SELECT id FROM items WHERE 1=1";
        // Browsers list = Browser cards plus browsers saved as software; the Software list leaves browsers out.
        // Nothing is moved or deleted: only the listing changes.
        if (category == LH::Browser) {
            sql += " AND (category=? OR (category=? AND browser_type<>''))";
            binds << int(LH::Browser) << int(LH::Software);
        } else if (category == LH::Software) {
            sql += " AND category=? AND browser_type=''";
            binds << category;
        } else if (category != LH::AllCategories) {
            sql += " AND category=?";
            binds << category;
        }
        // web shortcuts grouped into a collection (e.g. a site's links) live in that collection,
        // not in the loose Web list; searching still finds them.
        // (Site groups have their own page and dock icon: AppCore::queryIds drops them from the Collections list.)
        if (category == LH::Web && needle.isEmpty())
            sql += " AND id NOT IN (SELECT item_id FROM members)";
        // items placed in a custom Deck tab leave their built-in list; a search still finds them
        if (hidePlaced && needle.isEmpty())
            sql += " AND id NOT IN (SELECT item_id FROM deck_placements)";
        addSearch(QString());
        sql += where + " ORDER BY name COLLATE NOCASE";
        break;
    }

    QSqlQuery q(lib());
    q.prepare(sql);
    for (const QVariant &b : binds)
        q.addBindValue(b);
    QStringList ids;
    if (q.exec())
        while (q.next())
            ids << q.value(0).toString();
    return ids;
}

bool Database::insertItem(const Item &it)
{
    if (!m_open)
        return {};
    QSqlQuery q(lib());
    q.prepare("INSERT INTO items(id,category,name,target,norm,favorite,last_opened,status,icon,tags,args,guard,browser_type,own) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?)");
    q.addBindValue(it.id);
    q.addBindValue(int(it.category));
    q.addBindValue(it.name);
    q.addBindValue(it.target.isNull() ? QStringLiteral("") : it.target); // never bind NULL
    q.addBindValue(it.category == LH::Collection ? QStringLiteral("") : Item::normalizedLaunch(it.target, it.args));
    q.addBindValue(it.favorite ? 1 : 0);
    q.addBindValue(it.lastOpened.isValid() ? QVariant(it.lastOpened.toString(Qt::ISODate)) : QVariant(QMetaType(QMetaType::QString)));
    q.addBindValue(int(it.status));
    q.addBindValue(it.icon.isNull() ? QStringLiteral("") : it.icon); // never bind NULL
    q.addBindValue(it.tags.isEmpty() ? QStringLiteral("") : it.tags.join(QLatin1Char(','))); // never bind NULL
    q.addBindValue(it.args.isNull() ? QStringLiteral("") : it.args);
    q.addBindValue(it.guard ? 1 : 0);
    q.addBindValue(it.browserType.isNull() ? QStringLiteral("") : it.browserType); // never bind NULL
    q.addBindValue(it.ownList ? 1 : 0);
    return q.exec();
}

void Database::setTags(const QString &id, const QStringList &tags)
{
    if (!m_open)
        return;
    QSqlQuery q(lib());
    q.prepare("UPDATE items SET tags=? WHERE id=?");
    q.addBindValue(tags.isEmpty() ? QStringLiteral("") : tags.join(QLatin1Char(','))); // never bind NULL
    q.addBindValue(id);
    q.exec();
}

QVariantList Database::tagCounts(int category) const
{
    if (!m_open)
        return {};
    QSqlQuery q(lib());
    q.prepare(category == LH::AllCategories ? "SELECT tags FROM items WHERE tags<>''"
                                            : "SELECT tags FROM items WHERE tags<>'' AND category=?");
    if (category != LH::AllCategories)
        q.addBindValue(category);
    QHash<QString, int> count;
    if (q.exec())
        while (q.next())
            for (const QString &t : q.value(0).toString().split(',', Qt::SkipEmptyParts))
                ++count[t];
    QStringList names = count.keys();
    std::sort(names.begin(), names.end(), [&](const QString &a, const QString &b) {
        return count[a] != count[b] ? count[a] > count[b] : a < b;
    });
    QVariantList out;
    for (const QString &t : names)
        out.append(QVariantMap{{"tag", t}, {"count", count[t]}});
    return out;
}

bool Database::updateItem(const Item &it)
{
    if (!m_open)
        return {};
    QSqlQuery q(lib());
    q.prepare("UPDATE items SET name=?,target=?,norm=?,status=? WHERE id=?");
    q.addBindValue(it.name);
    q.addBindValue(it.target.isNull() ? QStringLiteral("") : it.target); // never bind NULL
    q.addBindValue(it.category == LH::Collection ? QStringLiteral("") : Item::normalizedLaunch(it.target, it.args));
    q.addBindValue(int(it.status));
    q.addBindValue(it.id);
    return q.exec();
}

void Database::setIcon(const QString &id, const QString &icon)
{
    if (!m_open)
        return;
    QSqlQuery q(lib());
    q.prepare("UPDATE items SET icon=? WHERE id=?");
    q.addBindValue(icon.isNull() ? QStringLiteral("") : icon); // never bind NULL
    q.addBindValue(id);
    q.exec();
}

void Database::setGuard(const QString &id, bool on)
{
    if (!m_open)
        return;
    QSqlQuery q(lib());
    q.prepare("UPDATE items SET guard=? WHERE id=?");
    q.addBindValue(on ? 1 : 0);
    q.addBindValue(id);
    q.exec();
}

void Database::setFavorite(const QString &id, bool favorite)
{
    if (!m_open)
        return;
    QSqlQuery q(lib());
    q.prepare("UPDATE items SET favorite=? WHERE id=?");
    q.addBindValue(favorite ? 1 : 0);
    q.addBindValue(id);
    q.exec();
}

void Database::setLastOpened(const QString &id)
{
    if (!m_open)
        return;
    QSqlQuery q(lib());
    q.prepare("UPDATE items SET last_opened=? WHERE id=?");
    q.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));
    q.addBindValue(id);
    q.exec();
}

void Database::deleteItem(const QString &id)
{
    if (!m_open)
        return;
    QSqlQuery q(lib());
    q.prepare("DELETE FROM items WHERE id=?"); // members / recents cascade
    q.addBindValue(id);
    q.exec();
}

QString Database::findByNorm(int category, const QString &norm) const
{
    if (!m_open)
        return {};
    QSqlQuery q(lib());
    q.prepare("SELECT id FROM items WHERE category=? AND norm=? LIMIT 1");
    q.addBindValue(category);
    q.addBindValue(norm);
    return q.exec() && q.next() ? q.value(0).toString() : QString();
}

int Database::itemCount() const
{
    if (!m_open)
        return {};
    QSqlQuery q(lib());
    return q.exec("SELECT COUNT(*) FROM items") && q.next() ? q.value(0).toInt() : 0;
}

// ---------------------------------------------------------------------------
// Collections / recents
// ---------------------------------------------------------------------------

QStringList Database::members(const QString &collectionId) const
{
    if (!m_open)
        return {};
    QSqlQuery q(lib());
    q.prepare("SELECT item_id FROM members WHERE collection_id=? ORDER BY pos");
    q.addBindValue(collectionId);
    QStringList out;
    if (q.exec())
        while (q.next())
            out << q.value(0).toString();
    return out;
}

int Database::memberCount(const QString &collectionId) const
{
    if (!m_open)
        return {};
    QSqlQuery q(lib());
    q.prepare("SELECT COUNT(*) FROM members WHERE collection_id=?");
    q.addBindValue(collectionId);
    return q.exec() && q.next() ? q.value(0).toInt() : 0;
}

bool Database::addMember(const QString &collectionId, const QString &itemId)
{
    if (!m_open)
        return {};
    QSqlQuery q(lib());
    q.prepare("INSERT OR IGNORE INTO members(collection_id,item_id,pos) "
              "VALUES(?,?,(SELECT COALESCE(MAX(pos),0)+1 FROM members WHERE collection_id=?))");
    q.addBindValue(collectionId);
    q.addBindValue(itemId);
    q.addBindValue(collectionId);
    const bool ok = q.exec();
    return ok && q.numRowsAffected() > 0;
}

void Database::removeMember(const QString &collectionId, const QString &itemId)
{
    if (!m_open)
        return;
    QSqlQuery q(lib());
    q.prepare("DELETE FROM members WHERE collection_id=? AND item_id=?");
    q.addBindValue(collectionId);
    q.addBindValue(itemId);
    q.exec();
}

void Database::moveMember(const QString &collectionId, const QString &itemId, int toRow)
{
    if (!m_open)
        return;
    QStringList order = members(collectionId);
    const int from = order.indexOf(itemId);
    if (from < 0)
        return;
    order.removeAt(from);
    order.insert(qBound(0, toRow, order.size()), itemId);

    QSqlDatabase db = lib();
    db.transaction();
    QSqlQuery q(db);
    q.prepare("UPDATE members SET pos=? WHERE collection_id=? AND item_id=?");
    for (int i = 0; i < order.size(); ++i) {
        q.addBindValue(i + 1);
        q.addBindValue(collectionId);
        q.addBindValue(order[i]);
        q.exec();
    }
    db.commit();
}

// Every membership row in one query, in each collection's order: [{collection, id, name, target}]
QVariantList Database::allMembers() const
{
    if (!m_open)
        return {};
    QSqlQuery q(lib());
    q.exec("SELECT m.collection_id,i.id,i.name,i.target FROM members m JOIN items i ON i.id=m.item_id ORDER BY m.collection_id,m.pos");
    QVariantList out;
    while (q.next())
        out.append(QVariantMap{{"collection", q.value(0)}, {"id", q.value(1)}, {"name", q.value(2)}, {"target", q.value(3)}});
    return out;
}

// ids of every item placed in a custom Deck tab, in one query
QStringList Database::placedItemIds() const
{
    if (!m_open)
        return {};
    QSqlQuery q(lib());
    QStringList out;
    if (q.exec("SELECT item_id FROM deck_placements"))
        while (q.next())
            out << q.value(0).toString();
    return out;
}

QVariantList Database::collections() const
{
    if (!m_open)
        return {};
    QSqlQuery q(lib());
    q.exec("SELECT id,name,own FROM items WHERE category=4 ORDER BY name COLLATE NOCASE");
    QVariantList out;
    while (q.next())
        out.append(QVariantMap{{"id", q.value(0)}, {"name", q.value(1)}, {"own", q.value(2).toInt() != 0}});
    return out;
}

QVariantList Database::addable(const QString &collectionId, int limit) const
{
    if (!m_open)
        return {};
    QSqlQuery q(lib());
    q.prepare("SELECT id,name,category FROM items WHERE category<>4 AND id NOT IN "
              "(SELECT item_id FROM members WHERE collection_id=?) ORDER BY name COLLATE NOCASE LIMIT ?");
    q.addBindValue(collectionId);
    q.addBindValue(limit);
    QVariantList out;
    if (q.exec())
        while (q.next())
            out.append(QVariantMap{{"id", q.value(0)},
                                   {"name", q.value(1)},
                                   {"category", Item::categoryLabel(LH::Category(q.value(2).toInt()))}});
    return out;
}

// ---------------------------------------------------------------------------
// Custom Deck tabs
// ---------------------------------------------------------------------------

QVariantList Database::deckTabs() const
{
    if (!m_open)
        return {};
    QSqlQuery q(lib());
    QVariantList out;
    if (q.exec("SELECT id,name,icon,pos,types FROM deck_tabs ORDER BY pos"))
        while (q.next())
            out.append(QVariantMap{{"id", q.value(0)}, {"name", q.value(1)}, {"icon", q.value(2)},
                                   {"pos", q.value(3)}, {"types", q.value(4)}});
    return out;
}

QString Database::addDeckTab(const QString &name, const QString &icon, int types)
{
    if (!m_open)
        return {};
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QSqlQuery q(lib());
    q.prepare("INSERT INTO deck_tabs(id,name,icon,pos,types) VALUES(?,?,?,"
              "(SELECT COALESCE(MAX(pos),0)+1 FROM deck_tabs),?)");
    q.addBindValue(id);
    q.addBindValue(name);
    q.addBindValue(icon.isNull() ? QStringLiteral("") : icon); // never bind NULL
    q.addBindValue(types);
    return q.exec() ? id : QString();
}

bool Database::updateDeckTab(const QString &id, const QString &name, const QString &icon, int types)
{
    if (!m_open)
        return false;
    QSqlQuery q(lib());
    q.prepare("UPDATE deck_tabs SET name=?,icon=?,types=? WHERE id=?");
    q.addBindValue(name);
    q.addBindValue(icon.isNull() ? QStringLiteral("") : icon); // never bind NULL
    q.addBindValue(types);
    q.addBindValue(id);
    return q.exec() && q.numRowsAffected() > 0;
}

bool Database::reorderDeckTabs(const QStringList &order)
{
    if (!m_open)
        return false;
    QSqlDatabase db = lib();
    if (!db.transaction())
        return false;
    QSqlQuery q(db);
    q.prepare("UPDATE deck_tabs SET pos=? WHERE id=?");
    bool ok = true;
    for (int i = 0; i < order.size() && ok; ++i) {
        q.addBindValue(i + 1);
        q.addBindValue(order[i]);
        ok = q.exec();
    }
    return ok ? db.commit() : (db.rollback(), false);
}

void Database::deleteDeckTab(const QString &id)
{
    if (!m_open)
        return;
    // placements go with the tab (ON DELETE CASCADE); the resources they point at are kept
    QSqlQuery q(lib());
    q.prepare("DELETE FROM deck_tabs WHERE id=?");
    q.addBindValue(id);
    q.exec();
}

bool Database::isPlaceable(const QString &itemId) const
{
    if (!m_open)
        return false;
    Item it;
    if (!getItem(itemId, it))
        return false;
    // only the built-in lists that custom tabs take resources from: Software, Browsers and Web
    if (it.category != LH::Software && it.category != LH::Browser && it.category != LH::Web
        && it.category != LH::VSCode)
        return false;
    if (it.category == LH::Web) { // a site-grouped link is placeable only when its site allows it
        QSqlQuery q(lib());
        q.prepare("SELECT COUNT(*) FROM members WHERE item_id=?");
        q.addBindValue(itemId);
        if (!q.exec() || !q.next())
            return false;
        if (q.value(0).toInt() > 0 && !siteRuleOf(it.target).placeLinks)
            return false;
    }
    return true;
}

bool Database::placeItem(const QString &itemId, const QString &tabId)
{
    if (!m_open || !isPlaceable(itemId))
        return false;
    QSqlDatabase db = lib();
    if (!db.transaction())
        return false;
    // assign (new row) or move (INSERT OR REPLACE on item_id): one statement, so a placement is never doubled
    QSqlQuery q(db);
    q.prepare("INSERT OR REPLACE INTO deck_placements(item_id,tab_id,pos) VALUES(?,?,"
              "(SELECT COALESCE(MAX(pos),0)+1 FROM deck_placements WHERE tab_id=?))");
    q.addBindValue(itemId);
    q.addBindValue(tabId);
    q.addBindValue(tabId);
    const bool ok = q.exec() && q.numRowsAffected() > 0;
    return ok ? db.commit() : (db.rollback(), false);
}

void Database::unplaceItem(const QString &itemId)
{
    if (!m_open)
        return;
    QSqlQuery q(lib());
    q.prepare("DELETE FROM deck_placements WHERE item_id=?");
    q.addBindValue(itemId);
    q.exec();
}

QString Database::placementTab(const QString &itemId) const
{
    if (!m_open)
        return {};
    QSqlQuery q(lib());
    q.prepare("SELECT tab_id FROM deck_placements WHERE item_id=?");
    q.addBindValue(itemId);
    return q.exec() && q.next() ? q.value(0).toString() : QString();
}

QVariantList Database::placementCandidates() const
{
    if (!m_open)
        return {};
    QSqlQuery q(lib());
    QVariantList out;
    if (!q.exec("SELECT i.id,i.name,i.category,i.browser_type,"
                " (SELECT p.tab_id FROM deck_placements p WHERE p.item_id=i.id),"
                " EXISTS(SELECT 1 FROM members m WHERE m.item_id=i.id), i.target"
                " FROM items i WHERE i.category IN (0,3,5,7) ORDER BY i.name COLLATE NOCASE"))
        return out;
    while (q.next()) {
        // a legacy browser saved as software (category 0 with browser_type) returns to the Browsers list
        const int cat = q.value(2).toInt();
        const bool browser = cat == LH::Browser || (cat == LH::Software && !q.value(3).toString().isEmpty());
        // a site-group link: greyed out unless its site allows placing its links; grouped under its site
        const bool member = q.value(5).toInt() != 0 && cat == LH::Web;
        const SiteRule rule = member ? siteRuleOf(q.value(6).toString()) : SiteRule{};
        out.append(QVariantMap{{"id", q.value(0)}, {"name", q.value(1)},
                               {"cat", browser ? int(LH::Browser) : cat == LH::Web || cat == LH::VSCode ? cat : int(LH::Software)},
                               {"grouped", member && !rule.placeLinks},
                               {"tabId", q.value(4).toString()},
                               {"site", member ? rule.name : QString()},
                               {"siteId", member ? rule.id : QString()}});
    }
    return out;
}

QStringList Database::placedIn(const QString &tabId) const
{
    if (!m_open)
        return {};
    QSqlQuery q(lib());
    q.prepare("SELECT item_id FROM deck_placements WHERE tab_id=? ORDER BY pos");
    q.addBindValue(tabId);
    QStringList out;
    if (q.exec())
        while (q.next())
            out << q.value(0).toString();
    return out;
}

void Database::touchRecent(const QString &id)
{
    if (!m_open)
        return;
    QSqlQuery q(lib());
    q.prepare("INSERT OR REPLACE INTO recents(item_id,seq) VALUES(?,(SELECT COALESCE(MAX(seq),0)+1 FROM recents))");
    q.addBindValue(id);
    q.exec();
}

void Database::trimRecents(int cap)
{
    if (!m_open)
        return;
    QSqlQuery q(lib());
    q.prepare("DELETE FROM recents WHERE item_id NOT IN (SELECT item_id FROM recents ORDER BY seq DESC LIMIT ?)");
    q.addBindValue(qMax(0, cap));
    q.exec();
}

// ---------------------------------------------------------------------------
// Validation
// ---------------------------------------------------------------------------

QVector<Item> Database::checkRows() const
{
    if (!m_open)
        return {};
    QVector<Item> out;
    QSqlQuery q(lib());
    q.exec("SELECT id,category,target,status FROM items WHERE category<>4");
    while (q.next()) {
        Item it;
        it.id = q.value(0).toString();
        it.category = LH::Category(q.value(1).toInt());
        it.target = q.value(2).toString();
        it.status = LH::Status(q.value(3).toInt());
        out.append(it);
    }
    return out;
}

bool Database::applyStatuses(const QHash<QString, int> &s)
{
    if (!m_open)
        return {};
    bool changed = false;
    QSqlDatabase db = lib();
    db.transaction();
    QSqlQuery q(db);
    q.prepare("UPDATE items SET status=? WHERE id=? AND status<>?");
    for (auto it = s.cbegin(); it != s.cend(); ++it) {
        q.addBindValue(it.value());
        q.addBindValue(it.key());
        q.addBindValue(it.value());
        q.exec();
        changed = changed || q.numRowsAffected() > 0;
    }
    db.commit();
    return changed;
}

// ---------------------------------------------------------------------------
// Catalog
// ---------------------------------------------------------------------------

int Database::replaceCatalog(const QVector<ScannedApp> &apps)
{
    if (!m_open)
        return {};
    QSqlDatabase db = cat();
    db.transaction();
    QSqlQuery q(db);
    // All-or-nothing: a failed refresh must leave the previous catalog intact, not a half-filled one.
    if (!q.exec("DELETE FROM apps")) {
        db.rollback();
        return catalogCount();
    }
    q.prepare("INSERT OR IGNORE INTO apps(target,name,publisher,version,install_dir,sources,args) VALUES(?,?,?,?,?,?,?)");
    for (const ScannedApp &a : apps) {
        q.addBindValue(a.target);
        q.addBindValue(a.name);
        // columns are NOT NULL: a null QString would bind as NULL and INSERT OR IGNORE would silently drop the row
        const auto text = [](const QString &s) { return s.isNull() ? QString(QLatin1String("")) : s; };
        q.addBindValue(text(a.publisher));
        q.addBindValue(text(a.version));
        q.addBindValue(text(a.installDir));
        q.addBindValue(a.sources);
        q.addBindValue(text(a.args));
        if (!q.exec()) {
            db.rollback();
            return catalogCount();
        }
    }
    db.commit();
    return catalogCount();
}

int Database::pruneCatalog(const std::function<bool(const QString &)> &exists)
{
    if (!m_open)
        return 0;
    QSqlDatabase db = cat();
    QVector<QPair<QString, QString>> gone;
    {
        QSqlQuery q(db);
        if (q.exec("SELECT target,args FROM apps"))
            while (q.next())
                if (!exists(q.value(0).toString()))
                    gone.append({q.value(0).toString(), q.value(1).toString()});
    }
    if (gone.isEmpty())
        return 0;
    db.transaction();
    QSqlQuery d(db);
    d.prepare("DELETE FROM apps WHERE target=? AND args=?");
    for (const auto &g : gone) {
        d.addBindValue(g.first);
        d.addBindValue(g.second);
        d.exec();
    }
    db.commit();
    return int(gone.size());
}

QVariantList Database::catalog(const QString &search, int limit) const
{
    if (!m_open)
        return {};
    QSqlQuery q(cat());
    const QString needle = search.trimmed();
    if (needle.isEmpty()) {
        q.prepare("SELECT name,target,publisher,version,install_dir,sources,args FROM apps ORDER BY name COLLATE NOCASE LIMIT ?");
    } else {
        q.prepare("SELECT name,target,publisher,version,install_dir,sources,args FROM apps"
                  " WHERE name GLOB ? OR publisher GLOB ? ORDER BY name COLLATE NOCASE LIMIT ?");
        const QString pat = QLatin1Char('*') + globText(needle) + QLatin1Char('*');
        q.addBindValue(pat);
        q.addBindValue(pat);
    }
    q.addBindValue(limit);
    return runCatalogQuery(q);
}

QVariantList Database::runCatalogQuery(QSqlQuery &q)
{
    QVariantList out;
    if (q.exec())
        while (q.next())
            out.append(QVariantMap{{"name", q.value(0)}, {"target", q.value(1)}, {"publisher", q.value(2)},
                                   {"version", q.value(3)}, {"installDir", q.value(4)}, {"sources", q.value(5)}, {"args", q.value(6)}});
    return out;
}

int Database::catalogCount() const
{
    if (!m_open)
        return {};
    QSqlQuery q(cat());
    return q.exec("SELECT COUNT(*) FROM apps") && q.next() ? q.value(0).toInt() : 0;
}

// ---------------------------------------------------------------------------
// Backup
// ---------------------------------------------------------------------------

QJsonObject Database::exportAll() const
{
    if (!m_open)
        return {};
    QJsonArray items;
    QSqlQuery q(lib());
    q.exec("SELECT id,category,name,target,favorite,last_opened,status,icon,tags,args,guard,browser_type,own FROM items ORDER BY rowid");
    while (q.next()) {
        Item it = rowToItem(q);
        if (it.category == LH::Collection)
            it.members = members(it.id);
        items.append(it.toJson());
    }
    QJsonArray recent;
    QSqlQuery r(lib());
    r.exec("SELECT item_id FROM recents ORDER BY seq DESC");
    while (r.next())
        recent.append(r.value(0).toString());
    // custom Deck tabs and their placements (item_id refers to an item of "items")
    QJsonArray tabs;
    QSqlQuery t(lib());
    t.exec("SELECT id,name,icon,pos,types FROM deck_tabs ORDER BY pos");
    while (t.next())
        tabs.append(QJsonObject{{"id", t.value(0).toString()}, {"name", t.value(1).toString()},
                                {"icon", t.value(2).toString()}, {"pos", t.value(3).toInt()},
                                {"types", t.value(4).toInt()}});
    QJsonArray placements;
    QSqlQuery p(lib());
    p.exec("SELECT item_id,tab_id,pos FROM deck_placements ORDER BY tab_id,pos");
    while (p.next())
        placements.append(QJsonObject{{"item", p.value(0).toString()}, {"tab", p.value(1).toString()},
                                      {"pos", p.value(2).toInt()}});
    QJsonObject deck;
    deck["tabs"] = tabs;
    deck["placements"] = placements;

    QJsonObject o;
    o["version"] = 3;
    o["items"] = items;
    o["recent"] = recent;
    o["deck"] = deck;
    return o;
}

bool Database::importAll(const QJsonObject &data)
{
    if (!m_open)
        return {};
    QSqlDatabase db = lib();
    if (!db.transaction())
        return false;
    // any failure rolls the whole import back: a half-restored library is worse than none
    auto fail = [&db] { db.rollback(); return false; };
    QSqlQuery q(db);
    if (!q.exec("DELETE FROM recents") || !q.exec("DELETE FROM members") || !q.exec("DELETE FROM deck_placements")
        || !q.exec("DELETE FROM deck_tabs") || !q.exec("DELETE FROM items"))
        return fail();

    QList<Item> collections;
    QSet<QString> ids;
    for (const QJsonValue &v : data["items"].toArray()) {
        Item it = Item::fromJson(v.toObject());
        // ids end up in file names (custom icons), so they may not carry a path
        static const QRegularExpression plainId(QStringLiteral("^[A-Za-z0-9_{}-]{1,64}$"));
        if (!plainId.match(it.id).hasMatch() || ids.contains(it.id))
            continue;
        // an icon on a network share would be contacted just by showing the card
        if (it.icon.startsWith(QLatin1String("//")) || it.icon.startsWith(QLatin1String("\\\\")))
            it.icon.clear();
        ids.insert(it.id);
        if (!insertItem(it))
            return fail();
        if (it.category == LH::Collection)
            collections.append(it);
    }
    for (const Item &c : collections)
        for (const QString &m : c.members)
            if (ids.contains(m))
                addMember(c.id, m);

    const QJsonArray recent = data["recent"].toArray();
    for (int i = recent.size() - 1; i >= 0; --i) // oldest first so seq order matches
        if (ids.contains(recent[i].toString()))
            touchRecent(recent[i].toString());

    // Deck tabs: a tab or placement whose item / tab is missing from the file is an orphan and is dropped
    // (older backups have no "deck" key: then there are no tabs at all)
    const QJsonObject deck = data["deck"].toObject();
    QSet<QString> tabIds;
    QSqlQuery tabIns(db);
    tabIns.prepare("INSERT OR IGNORE INTO deck_tabs(id,name,icon,pos,types) VALUES(?,?,?,?,?)");
    for (const QJsonValue &v : deck["tabs"].toArray()) {
        const QJsonObject t = v.toObject();
        static const QRegularExpression plainId(QStringLiteral("^[A-Za-z0-9_{}-]{1,64}$"));
        const QString id = t["id"].toString();
        if (!plainId.match(id).hasMatch() || tabIds.contains(id))
            continue;
        tabIds.insert(id);
        tabIns.addBindValue(id);
        tabIns.addBindValue(t["name"].toString());
        tabIns.addBindValue(t["icon"].toString());
        tabIns.addBindValue(t["pos"].toInt());
        tabIns.addBindValue(t["types"].toInt());
        if (!tabIns.exec())
            return fail();
    }
    QSet<QString> placed;
    QSqlQuery placeIns(db);
    placeIns.prepare("INSERT INTO deck_placements(item_id,tab_id,pos) VALUES(?,?,?)");
    for (const QJsonValue &v : deck["placements"].toArray()) {
        const QJsonObject pl = v.toObject();
        const QString item = pl["item"].toString();
        const QString tab = pl["tab"].toString();
        if (!ids.contains(item) || !tabIds.contains(tab) || placed.contains(item))
            continue;
        // same rule as placeItem (a site-group link needs its site's placeLinks flag)
        if (!isPlaceable(item))
            continue;
        placed.insert(item);
        placeIns.addBindValue(item);
        placeIns.addBindValue(tab);
        placeIns.addBindValue(pl["pos"].toInt());
        if (!placeIns.exec())
            return fail();
    }
    return db.commit() || fail();
}
