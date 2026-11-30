#pragma once

#include "lhtypes.h"

#include <QDateTime>
#include <QJsonObject>
#include <QString>
#include <QStringList>

struct Item {
    QString id;
    LH::Category category = LH::Software;
    QString name;
    QString target; // file path, or URL for web shortcuts
    QString args; // command-line arguments kept from a shortcut (programs only); empty = none
    QString icon; // optional user-chosen icon image (a copy kept in the data folder); empty = automatic
    bool favorite = false;
    bool guard = true; // Background Process Guard switch for programs; on by default, only meaningful for Software cards
    bool ownList = false; // collections only: made by the user, so never treated as a hidden site group
    QStringList tags; // user labels, lowercase, no spaces or commas
    LH::Status status = LH::Normal; // runtime only, recomputed by validation
    QDateTime lastOpened;
    QString browserType; // browser cards only: chromium | gecko | other; empty = none
    QStringList members; // collections only; filled for backup export, otherwise queried from the DB
    int memberCount = 0; // runtime: number of members (collections)

    QJsonObject toJson() const;
    static Item fromJson(const QJsonObject &o);

    static QString categoryKey(LH::Category c);
    static LH::Category categoryFromKey(const QString &key);
    static QString categoryLabel(LH::Category c);
    static QString normalizedTarget(const QString &target);
    // identity of a program card: target plus shortcut arguments (same exe, other arguments = another card)
    static QString normalizedLaunch(const QString &target, const QString &args);
    // "Work, #Design  side-project" -> {"work", "design", "side-project"} (unique, sorted, max 12)
    static QStringList parseTags(const QString &text);
};
