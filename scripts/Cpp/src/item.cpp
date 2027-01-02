#include "item.h"

#include "rusttext.h"

#include <QDir>
#include <QJsonArray>

QString Item::categoryKey(LH::Category c)
{
    switch (c) {
    case LH::Software: return QStringLiteral("software");
    case LH::Document: return QStringLiteral("document");
    case LH::Entertainment: return QStringLiteral("entertainment");
    case LH::Web: return QStringLiteral("web");
    case LH::Collection: return QStringLiteral("collection");
    case LH::Browser: return QStringLiteral("browser");
    case LH::Folder: return QStringLiteral("folder");
    case LH::VSCode: return QStringLiteral("vscode");
    default: return QStringLiteral("software");
    }
}

LH::Category Item::categoryFromKey(const QString &key)
{
    if (key == QLatin1String("document")) return LH::Document;
    if (key == QLatin1String("entertainment")) return LH::Entertainment;
    if (key == QLatin1String("web")) return LH::Web;
    if (key == QLatin1String("collection")) return LH::Collection;
    if (key == QLatin1String("browser")) return LH::Browser;
    if (key == QLatin1String("folder")) return LH::Folder;
    if (key == QLatin1String("vscode")) return LH::VSCode;
    return LH::Software;
}

QString Item::categoryLabel(LH::Category c)
{
    switch (c) {
    case LH::Software: return QStringLiteral("Software");
    case LH::Document: return QStringLiteral("Document");
    case LH::Entertainment: return QStringLiteral("Entertainment");
    case LH::Web: return QStringLiteral("Web");
    case LH::Collection: return QStringLiteral("Collection");
    case LH::Browser: return QStringLiteral("Browser");
    case LH::Folder: return QStringLiteral("Folder");
    case LH::VSCode: return QStringLiteral("VS Code");
    default: return QString();
    }
}

namespace {

// What the Rust key functions expect: trimmed, and a file path (not a link) cleaned by Qt.
QString prepared(const QString &target)
{
    const QString t = target.trimmed();
    return t.contains(QLatin1String("://")) ? t : QDir::cleanPath(t);
}

}

QString Item::normalizedTarget(const QString &target)
{
    const QString t = prepared(target);
    return Rust::text([&](uint16_t *out, uint32_t capacity, uint32_t *count) {
        return dn_item_normalized_target(Rust::units(t), uint32_t(t.size()), out, capacity, count);
    });
}

QString Item::normalizedLaunch(const QString &target, const QString &args)
{
    const QString t = prepared(target);
    return Rust::text([&](uint16_t *out, uint32_t capacity, uint32_t *count) {
        return dn_item_normalized_launch(Rust::units(t), uint32_t(t.size()),
                                         Rust::units(args), uint32_t(args.size()), out, capacity, count);
    });
}

QStringList Item::parseTags(const QString &text)
{
    return Rust::text([&](uint16_t *out, uint32_t capacity, uint32_t *count) {
        return dn_item_parse_tags(Rust::units(text), uint32_t(text.size()), out, capacity, count);
    }).split(QLatin1Char(','), Qt::SkipEmptyParts);
}

QJsonObject Item::toJson() const
{
    QJsonObject o;
    o["id"] = id;
    o["category"] = categoryKey(category);
    o["name"] = name;
    o["target"] = target;
    o["favorite"] = favorite;
    if (ownList)
        o["own"] = true;
    if (!guard)
        o["guard"] = false; // written only when switched off; a missing key means on
    if (!args.isEmpty())
        o["args"] = args;
    if (!icon.isEmpty())
        o["icon"] = icon;
    if (!tags.isEmpty())
        o["tags"] = QJsonArray::fromStringList(tags);
    if (lastOpened.isValid())
        o["lastOpened"] = lastOpened.toString(Qt::ISODate);
    if (!browserType.isEmpty())
        o["browserType"] = browserType;
    if (category == LH::Collection)
        o["members"] = QJsonArray::fromStringList(members);
    return o;
}

Item Item::fromJson(const QJsonObject &o)
{
    Item it;
    it.id = o["id"].toString();
    it.category = categoryFromKey(o["category"].toString());
    it.name = o["name"].toString();
    it.target = o["target"].toString();
    if (it.category == LH::Web && it.target.startsWith(QLatin1String("vscode://file/")))
        it.category = LH::VSCode; // backups written before VS Code had its own category
    it.favorite = o["favorite"].toBool();
    it.guard = o["guard"].toBool(true); // older backups have no key: on
    it.ownList = o["own"].toBool(false);
    it.args = o["args"].toString();
    it.icon = o["icon"].toString();
    it.browserType = o["browserType"].toString();
    for (const QJsonValue &v : o["tags"].toArray())
        it.tags << v.toString();
    it.tags = parseTags(it.tags.join(QLatin1Char(',')));
    it.lastOpened = QDateTime::fromString(o["lastOpened"].toString(), Qt::ISODate);
    for (const QJsonValue &v : o["members"].toArray())
        it.members << v.toString();
    return it;
}
