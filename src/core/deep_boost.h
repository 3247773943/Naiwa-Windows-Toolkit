// 备忘：深度加速是「系统级」清理，只有服务进程（LocalSystem）能做成；GUI 永远走管道请求。
// 提醒（数据结构）：DeepStep 的 ok 只看单步 NTSTATUS，整体成功 = 任意一步成功（和 Python 版一致）。
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

struct DeepStep {
    QString name;
    QString status;
    bool ok = false;
};

struct DeepBoostResult {
    bool elevated = false;
    QHash<QString, bool> privileges;
    quint64 availBeforeMB = 0;
    quint64 availAfterMB = 0;
    int percentBefore = 0;
    int percentAfter = 0;
    int cacheBeforeMB = -1;
    int cacheAfterMB = -1;
    QVector<DeepStep> steps;
    int costMs = 0;
    QString strength = QStringLiteral("standard");
    QString error;

    quint64 freedMB() const;
    int cacheFreedMB() const;
    bool ok() const;
    QString describe() const;
    QJsonObject toJson() const;
    static DeepBoostResult fromJson(const QJsonObject& object);
};

namespace deep_boost {

QString defaultStrength();
QStringList strengths();
QVector<QPair<QString, int>> planFor(const QString& strength);
QString statusText(quint32 status);
bool isElevated();
QHash<QString, bool> enablePrivileges(const QStringList& names = QStringList());
int systemCacheMB();
DeepBoostResult deepBoost(const QString& strength = QStringLiteral("standard"));

}  // namespace deep_boost
