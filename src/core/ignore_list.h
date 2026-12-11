// 备忘：忽略名单只影响显示和默认勾选，不改变安全通道，别把它当白名单用。
#pragma once

#include <QString>
#include <QVector>

namespace ignore_list {

struct Entry {
    QString key;
    QString path;
    QString name;
    QString at;
};

QVector<Entry> load();
bool save(const QVector<Entry>& entries);
QString fileName();

bool matches(const QVector<Entry>& entries, const QString& key, const QString& path);
bool isIgnored(const QString& key, const QString& path);
bool add(const QString& key, const QString& path, const QString& name);
int removeMatching(const QString& key, const QString& path);
void clear();
int count();

}  // namespace ignore_list
