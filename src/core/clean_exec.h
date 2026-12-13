// 备忘：真正动手的地方只有这一个文件，扫出来的结果一律不信，执行前用规则重新判一次通道。
#pragma once

#include "core/clean_rules.h"

#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>

namespace clean_exec {

// 提醒（数据结构）：CleanItem 是扫描结果到执行器之间的唯一凭据，blocked 非空就一条都别碰。
struct CleanItem {
    QString ruleId;
    QString name;
    QString groupId;
    QString groupName;
    QString path;
    QString risk;
    QString channel;
    bool isDir = false;
    qint64 size = 0;
    qint64 files = 0;
    QString app;
    QString blocked;

    bool selectable() const { return blocked.isEmpty() && risk != clean_rules::RISK_RED; }
    double sizeMb() const { return static_cast<double>(size) / (1024.0 * 1024.0); }
};

struct CleanReport {
    int ok = 0;
    int failed = 0;
    qint64 bytesMoved = 0;
    qint64 bytesDeleted = 0;
    QStringList details;
    QStringList errors;

    qint64 freed() const { return bytesMoved + bytesDeleted; }
};

struct QuarantineEntry {
    QString batch;
    QString entryId;
    QString original;
    QString stored;
    qint64 size = 0;
    bool isDir = false;
    QString movedAt;
};

using ProgressFn = std::function<void(int done, int total, const QString& label)>;
using CancelFn = std::function<bool()>;

QVector<CleanItem> scan(const QVector<clean_rules::RuleGroup>& groups, ProgressFn progress = ProgressFn(),
                        CancelFn cancel = CancelFn());

CleanReport run(const QVector<CleanItem>& items, const QString& quarantineDir, ProgressFn progress = ProgressFn(),
                bool dryRun = false, CancelFn cancel = CancelFn());

qint64 pathSize(const QString& path, qint64* files = nullptr);

// 成功返回 (true, "")，失败返回 (false, 系统说明)
QPair<bool, QString> sendToRecycleBin(const QString& path);

QVector<QuarantineEntry> quarantineEntries(const QString& quarantineDir);
qint64 quarantineSize(const QString& quarantineDir, int* count = nullptr);
bool restoreEntry(const QString& quarantineDir, const QuarantineEntry& entry, QString* error);
int purgeQuarantine(const QString& quarantineDir, qint64* bytes = nullptr);

}  // namespace clean_exec
