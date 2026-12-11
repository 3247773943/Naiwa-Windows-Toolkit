// 备忘：C 盘统计只看顶层目录，递归到每个文件太慢，用户要的是「哪里最占地方」而不是清单。
// 提醒（Qt）：卷容量走 GetDiskFreeSpaceExW，qint64 存字节，别用 double 以免 100G 以上精度丢。
#pragma once

#include <QString>
#include <QVector>
#include <atomic>
#include <functional>

namespace storage_scan {

QString humanSize(qint64 bytes);

struct VolumeInfo {
    bool valid = false;
    qint64 total = 0;
    qint64 free = 0;
    qint64 used = 0;
    int usedPercent = 0;
};

VolumeInfo volumeInfo(const QString& path);

// 提醒（数据结构）：DirUsage 是「占用最大的目录」表格的数据源，ownership 是那一列「这目录是谁的」。
struct DirUsage {
    QString path;
    qint64 size = 0;
    qint64 files = 0;
    QString ownership;
};

struct StorageReport {
    QString root;
    VolumeInfo volume;
    bool scanned = false;
    bool cancelled = false;
    bool truncated = false;
    qint64 scannedBytes = 0;
    qint64 scannedFiles = 0;
    qint64 elapsedMs = 0;
    QVector<DirUsage> topDirs;
    QStringList insights;
};

// 进度回调：done/total 是「已量完的顶层目录 / 顶层目录总数」，path 是当前正在量的目录。
using ProgressFn = std::function<void(int done, int total, const QString& path)>;

// bytesScanned 可选：并行量目录时持续累加「已量到多少字节」，界面用它算真实百分比。
StorageReport analyze(const QString& root, int budgetMs = 90000, std::function<bool()> cancel = std::function<bool()>(),
                      ProgressFn progress = ProgressFn(), std::atomic<qint64>* bytesScanned = nullptr);

QString ownershipOf(const QString& path);

}  // namespace storage_scan
