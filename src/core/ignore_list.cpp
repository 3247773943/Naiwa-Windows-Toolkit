#include "core/ignore_list.h"

#include "core/paths.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace ignore_list {

namespace {

QString norm(const QString& path) {
    QString value = QDir::cleanPath(QDir::fromNativeSeparators(path));
    while (value.size() > 3 && value.endsWith(QLatin1Char('/'))) {
        value.chop(1);
    }
    return value.toLower();
}

bool isPrefix(const QString& base, const QString& target) {
    if (base.isEmpty() || target.isEmpty()) {
        return false;
    }
    if (base == target) {
        return true;
    }
    return target.startsWith(base + QLatin1Char('/')) || target.startsWith(base + QLatin1Char('\\'));
}

}  // namespace

QString fileName() { return QDir(paths::configDir()).filePath(QStringLiteral("ignore_list.json")); }

QVector<Entry> load() {
    QVector<Entry> entries;
    QFile file(fileName());
    if (!file.open(QIODevice::ReadOnly)) {
        return entries;
    }
    const QByteArray raw = file.readAll();
    file.close();
    const QJsonObject root = QJsonDocument::fromJson(raw).object();
    const QJsonArray list = root.value(QStringLiteral("items")).toArray();
    for (const QJsonValue& value : list) {
        const QJsonObject object = value.toObject();
        Entry entry;
        entry.key = object.value(QStringLiteral("key")).toString();
        entry.path = object.value(QStringLiteral("path")).toString();
        entry.name = object.value(QStringLiteral("name")).toString();
        entry.at = object.value(QStringLiteral("at")).toString();
        if (!entry.key.isEmpty() || !entry.path.isEmpty()) {
            entries << entry;
        }
    }
    return entries;
}

bool save(const QVector<Entry>& entries) {
    QJsonArray list;
    for (const Entry& entry : entries) {
        QJsonObject object;
        object.insert(QStringLiteral("key"), entry.key);
        object.insert(QStringLiteral("path"), entry.path);
        object.insert(QStringLiteral("name"), entry.name);
        object.insert(QStringLiteral("at"), entry.at);
        list.append(object);
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("items"), list);

    QSaveFile file(fileName());
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return file.commit();
}

bool matches(const QVector<Entry>& entries, const QString& key, const QString& path) {
    const QString target = norm(path);
    for (const Entry& entry : entries) {
        if (!key.isEmpty() && entry.key == key) {
            return true;
        }
        if (!entry.path.isEmpty() && (isPrefix(norm(entry.path), target) || isPrefix(target, norm(entry.path)))) {
            return true;
        }
    }
    return false;
}

bool isIgnored(const QString& key, const QString& path) { return matches(load(), key, path); }

bool add(const QString& key, const QString& path, const QString& name) {
    QVector<Entry> entries = load();
    for (const Entry& entry : entries) {
        if (entry.key == key && !key.isEmpty()) {
            return true;
        }
    }
    Entry entry;
    entry.key = key;
    entry.path = QDir::cleanPath(path);
    entry.name = name;
    entry.at = QDateTime::currentDateTime().toString(Qt::ISODate);
    entries << entry;
    return save(entries);
}

int removeMatching(const QString& key, const QString& path) {
    const QVector<Entry> entries = load();
    QVector<Entry> kept;
    const QString target = norm(path);
    int removed = 0;
    for (const Entry& entry : entries) {
        const bool sameKey = !key.isEmpty() && entry.key == key;
        const bool covers = !entry.path.isEmpty() && isPrefix(norm(entry.path), target);
        if (sameKey || covers) {
            ++removed;
            continue;
        }
        kept << entry;
    }
    if (removed > 0) {
        save(kept);
    }
    return removed;
}

void clear() { save(QVector<Entry>()); }

int count() { return load().size(); }

}  // namespace ignore_list
