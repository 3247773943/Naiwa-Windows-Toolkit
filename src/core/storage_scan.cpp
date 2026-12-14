#include "core/storage_scan.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHash>
#include <QStorageInfo>

#include <algorithm>
#include <atomic>
#include <queue>
#include <thread>
#include <vector>

#include <windows.h>

namespace storage_scan {

namespace {

QString rootLabel(const QString& path) {
    const QFileInfo info(path);
    if (info.isRoot()) {
        return info.absoluteFilePath();
    }
    return info.fileName();
}

QString longPath(const QString& path)
{
    const QString native = QDir::toNativeSeparators(path);
    if (native.startsWith(QStringLiteral("\\\\?\\"))) {
        return native;
    }
    if (native.startsWith(QStringLiteral("\\\\"))) {
        return QStringLiteral("\\\\?\\UNC\\") + native.mid(2);
    }
    return QStringLiteral("\\\\?\\") + native;
}

// 提醒（Qt）：QDirIterator 在 Windows 上会把 junction（Application Data、All Users 这类）
// 当成普通目录再走一遍，既慢又重复计量；这里改用 FindFirstFileExW，遇到重解析点直接跳过。
struct MeasureState {
    qint64 total = 0;
    qint64 count = 0;
    qint64 pending = 0;
};

bool walkDir(const QString& dir, MeasureState* state, const QDateTime& deadline,
             std::atomic<qint64>* bytesScanned, const std::function<bool()>& cancel,
             bool* truncated, std::atomic<bool>* cancelled)
{
    const QString pattern = longPath(dir + QStringLiteral("\\*"));
    WIN32_FIND_DATAW data;
    HANDLE handle = FindFirstFileExW(reinterpret_cast<LPCWSTR>(pattern.utf16()),
                                     FindExInfoBasic, &data, FindExSearchNameMatch,
                                     nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (handle == INVALID_HANDLE_VALUE) {
        return true;
    }

    const auto stop = [&]() {
        if (bytesScanned != nullptr && state->pending > 0) {
            bytesScanned->fetch_add(state->pending);
            state->pending = 0;
        }
        if (cancel && cancel()) {
            if (cancelled != nullptr) {
                cancelled->store(true);
            }
            return true;
        }
        if (QDateTime::currentDateTime() > deadline) {
            if (truncated != nullptr) {
                *truncated = true;
            }
            return true;
        }
        return false;
    };

    do {
        const wchar_t* name = data.cFileName;
        if (wcscmp(name, L".") == 0 || wcscmp(name, L"..") == 0) {
            continue;
        }
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            continue;
        }
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            const QString child = dir + QLatin1Char('\\') + QString::fromWCharArray(name);
            if (!walkDir(child, state, deadline, bytesScanned, cancel, truncated, cancelled)) {
                FindClose(handle);
                return false;
            }
            continue;
        }
        const qint64 size = (static_cast<qint64>(data.nFileSizeHigh) << 32)
                            | static_cast<qint64>(data.nFileSizeLow);
        state->total += size;
        state->pending += size;
        ++state->count;
        if ((state->count & 0x3FF) == 0 && stop()) {
            FindClose(handle);
            return false;
        }
    } while (FindNextFileW(handle, &data));

    FindClose(handle);
    return !stop();
}

qint64 measure(const QString& path, qint64* files, const QDateTime& deadline, bool* truncated,
               std::atomic<qint64>* bytesScanned,
               const std::function<bool()>& cancel = std::function<bool()>(),
               std::atomic<bool>* cancelled = nullptr)
{
    MeasureState state;
    walkDir(path, &state, deadline, bytesScanned, cancel, truncated, cancelled);
    if (bytesScanned != nullptr && state.pending > 0) {
        bytesScanned->fetch_add(state.pending);
        state.pending = 0;
    }
    if (files != nullptr) {
        *files = state.count;
    }
    return state.total;
}

}  // namespace

QString humanSize(qint64 bytes) {
    if (bytes < 1024) {
        return QStringLiteral("%1 B").arg(bytes);
    }
    const double kb = static_cast<double>(bytes) / 1024.0;
    if (kb < 1024.0) {
        return kb < 100.0 ? QStringLiteral("%1 KB").arg(kb, 0, 'f', 1) : QStringLiteral("%1 KB").arg(qRound(kb));
    }
    const double mb = kb / 1024.0;
    if (mb < 1024.0) {
        return mb < 100.0 ? QStringLiteral("%1 MB").arg(mb, 0, 'f', 1) : QStringLiteral("%1 MB").arg(qRound(mb));
    }
    const double gb = mb / 1024.0;
    return gb < 100.0 ? QStringLiteral("%1 GB").arg(gb, 0, 'f', 1) : QStringLiteral("%1 GB").arg(qRound(gb));
}

VolumeInfo volumeInfo(const QString& path) {
    VolumeInfo info;
    ULARGE_INTEGER freeBytes{};
    ULARGE_INTEGER totalBytes{};
    ULARGE_INTEGER totalFree{};
    const QString native = QDir::toNativeSeparators(path);
    if (GetDiskFreeSpaceExW(reinterpret_cast<const wchar_t*>(native.utf16()), &freeBytes, &totalBytes, &totalFree)) {
        info.valid = true;
        info.total = static_cast<qint64>(totalBytes.QuadPart);
        info.free = static_cast<qint64>(freeBytes.QuadPart);
        info.used = info.total - info.free;
        info.usedPercent = info.total > 0 ? static_cast<int>(qRound(100.0 * info.used / info.total)) : 0;
    }
    return info;
}

QString ownershipOf(const QString& path) {
    static const QHash<QString, QString> known = {
        {QStringLiteral("windows"), QStringLiteral("Windows 系统")},
        {QStringLiteral("program files"), QStringLiteral("系统与已装软件")},
        {QStringLiteral("program files (x86)"), QStringLiteral("系统与已装软件")},
        {QStringLiteral("programdata"), QStringLiteral("软件共享数据")},
        {QStringLiteral("users"), QStringLiteral("用户数据")},
        {QStringLiteral("$recycle.bin"), QStringLiteral("回收站")},
        {QStringLiteral("system volume information"), QStringLiteral("系统还原 / 卷信息")},
        {QStringLiteral("perflogs"), QStringLiteral("系统性能日志")},
        {QStringLiteral("recovery"), QStringLiteral("系统恢复")},
    };
    const QFileInfo info(path);
    const QString name = info.fileName().toLower();
    if (known.contains(name)) {
        return known.value(name);
    }
    const QString full = QDir::fromNativeSeparators(info.absoluteFilePath()).toLower();
    if (full.contains(QStringLiteral("/program files"))) {
        return QStringLiteral("已装软件");
    }
    if (full.contains(QStringLiteral("/users/"))) {
        return QStringLiteral("用户数据");
    }
    return QStringLiteral("—");
}

StorageReport analyze(const QString& rootPath, int budgetMs, std::function<bool()> cancel, ProgressFn progress,
                      std::atomic<qint64>* bytesScanned) {
    StorageReport report;
    report.root = QDir::cleanPath(rootPath);
    report.volume = volumeInfo(report.root);
    const QDateTime started = QDateTime::currentDateTime();
    const QDateTime deadline = started.addMSecs(budgetMs);

    const QDir root(report.root);
    const QFileInfoList entries =
        root.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);

    // 先把顶层目录和盘根文件分开：进度条的 total 要一开始就确定，否则百分比会乱跳
    QVector<QString> dirs;
    qint64 rootFilesBytes = 0;
    qint64 rootFilesCount = 0;
    for (const QFileInfo& entry : entries) {
        if (entry.isSymLink() || entry.isJunction()) {
            continue;
        }
        if (!entry.isDir()) {
            rootFilesBytes += entry.size();
            ++rootFilesCount;
        } else {
            dirs << QDir::cleanPath(entry.absoluteFilePath());
        }
    }

    // 大目录先量：C 盘按字母序 Windows / Users 排最后，90 秒很容易只量到 Program Files。
    // 这里按「通常最占地方」排序，时间不够时表格也能先给出 Windows / 用户数据。
    const auto weight = [](const QString& path) {
        const QString name = QFileInfo(path).fileName().toLower();
        if (name == QLatin1String("windows.old")) return 100;
        if (name == QLatin1String("windows")) return 95;
        if (name == QLatin1String("users")) return 90;
        if (name == QLatin1String("program files")) return 80;
        if (name == QLatin1String("programdata")) return 70;
        if (name == QLatin1String("program files (x86)")) return 60;
        if (name == QLatin1String("$recycle.bin")) return 50;
        if (name == QLatin1String("recovery")) return 40;
        return 10;
    };
    std::sort(dirs.begin(), dirs.end(), [&weight](const QString& a, const QString& b) {
        const int wa = weight(a);
        const int wb = weight(b);
        if (wa != wb) {
            return wa > wb;
        }
        return a.toLower() < b.toLower();
    });

    if (progress) {
        progress(0, static_cast<int>(dirs.size()), report.root);
    }

    // 提醒（数据结构）：每个线程只写自己下标的槽位，互不加锁；共享的只有原子计数和进度回调。
    const int totalDirs = static_cast<int>(dirs.size());
    QVector<DirUsage> measured(totalDirs);
    std::atomic<int> nextIndex{0};
    std::atomic<int> finished{0};
    std::atomic<bool> timedOut{false};
    std::atomic<bool> cancelled{false};

    const auto worker = [&]() {
        for (;;) {
            const int i = nextIndex.fetch_add(1);
            if (i >= totalDirs) {
                break;
            }
            if (cancel && cancel()) {
                cancelled = true;
                break;
            }
            if (QDateTime::currentDateTime() > deadline) {
                timedOut = true;
                break;
            }
            DirUsage usage;
            usage.path = dirs.at(i);
            qint64 files = 0;
            bool localTimeout = false;
            usage.size = measure(usage.path, &files, deadline, &localTimeout, bytesScanned, cancel, &cancelled);
            usage.files = files;
            measured[i] = usage;
            const int done = finished.fetch_add(1) + 1;
            if (progress) {
                progress(done, totalDirs, usage.path);
            }
            if (localTimeout) {
                timedOut = true;
            }
        }
    };

    // 并发量顶层目录：Windows / Users 各自很大，串行 90 秒只够量一个，表格就会看起来「全是系统」。
    const int workers = qBound(1, static_cast<int>(std::thread::hardware_concurrency()), 6);
    std::vector<std::thread> pool;
    pool.reserve(static_cast<size_t>(workers));
    for (int i = 0; i < workers; ++i) {
        pool.emplace_back(worker);
    }
    for (std::thread& thread : pool) {
        thread.join();
    }

    report.cancelled = cancelled.load();
    report.truncated = timedOut.load() || (finished.load() < totalDirs && !report.cancelled);
    for (int i = 0; i < totalDirs; ++i) {
        const DirUsage& usage = measured.at(i);
        if (usage.size <= 0 && usage.files <= 0) {
            continue;
        }
        DirUsage copy = usage;
        copy.ownership = ownershipOf(copy.path);
        report.topDirs << copy;
        report.scannedBytes += copy.size;
        report.scannedFiles += copy.files;
    }

    if (rootFilesBytes > 0) {
        DirUsage usage;
        usage.path = report.root;
        usage.size = rootFilesBytes;
        usage.files = rootFilesCount;
        usage.ownership = QStringLiteral("盘根目录下的文件");
        report.scannedBytes += rootFilesBytes;
        report.scannedFiles += rootFilesCount;
        report.topDirs << usage;
    }

    std::sort(report.topDirs.begin(), report.topDirs.end(),
              [](const DirUsage& a, const DirUsage& b) { return a.size > b.size; });
    if (report.topDirs.size() > 8) {
        report.topDirs.resize(8);
    }

    report.scanned = true;
    report.elapsedMs = started.msecsTo(QDateTime::currentDateTime());

    if (report.volume.valid) {
        report.insights << QStringLiteral("C 盘已用 %1 / %2（%3%），剩余 %4。")
                               .arg(humanSize(report.volume.used), humanSize(report.volume.total))
                               .arg(report.volume.usedPercent)
                               .arg(humanSize(report.volume.free));
    }
    if (!report.topDirs.isEmpty()) {
        const DirUsage& top = report.topDirs.first();
        report.insights << QStringLiteral("占用最多的是 %1（%2）。").arg(rootLabel(top.path), humanSize(top.size));
    }
    if (report.volume.valid && report.volume.used > 0) {
        const int coverage = qBound(0, static_cast<int>(report.scannedBytes * 100 / report.volume.used), 100);
        report.insights << QStringLiteral("本次实际量到 %1 / 已用 %2（约 %3%）%4")
                               .arg(humanSize(report.scannedBytes), humanSize(report.volume.used))
                               .arg(coverage)
                               .arg(report.truncated ? QStringLiteral("；到时间上限了，没量到的目录不会算进上面的占比。")
                                                     : QStringLiteral("；其余多为系统保护目录或权限不足，读不到。"));
    }
    if (report.truncated) {
        report.insights << QStringLiteral("本次统计达到时间上限，部分目录只算了一部分；再点一次「重新扫描」会重新从头量。");
    }
    return report;
}

LargeFileReport scanLargeFiles(const QString& rootPath, qint64 minBytes, int limit, int budgetMs,
                               std::function<bool()> cancel, ProgressFn progress) {
    LargeFileReport report;
    report.root = QDir::cleanPath(rootPath);
    const QDateTime started = QDateTime::currentDateTime();
    const QDateTime deadline = started.addMSecs(budgetMs);
    const int keep = qBound(1, limit, 200);

    struct SmallerFirst {
        bool operator()(const LargeFile& a, const LargeFile& b) const { return a.size > b.size; }
    };
    std::priority_queue<LargeFile, std::vector<LargeFile>, SmallerFirst> heap;
    qint64 seen = 0;

    const auto skipDir = [](const QString& path) {
        const QString name = QFileInfo(path).fileName().toLower();
        if (name == QLatin1String("$recycle.bin") || name == QLatin1String("system volume information")) {
            return true;
        }
        const QString lower = QDir::fromNativeSeparators(path).toLower();
        return lower.endsWith(QStringLiteral("/windows/winsxs"));
    };

    std::function<bool(const QString&)> walk = [&](const QString& dirPath) {
        if (cancel && cancel()) {
            report.cancelled = true;
            return false;
        }
        if (QDateTime::currentDateTime() > deadline) {
            report.truncated = true;
            return false;
        }
        QDir dir(dirPath);
        const QFileInfoList entries = dir.entryInfoList(
            QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
        if (entries.isEmpty() && !dir.exists()) {
            ++report.permissionErrors;
            return true;
        }
        for (const QFileInfo& entry : entries) {
            if (cancel && cancel()) {
                report.cancelled = true;
                return false;
            }
            if (QDateTime::currentDateTime() > deadline) {
                report.truncated = true;
                return false;
            }
            if (entry.isSymLink() || entry.isJunction()) continue;
            if (entry.isDir()) {
                if (skipDir(entry.absoluteFilePath())) continue;
                if (!walk(entry.absoluteFilePath())) return false;
                continue;
            }
            ++seen;
            if ((seen & 0x1FF) == 0 && progress) {
                progress(static_cast<int>(seen & 0x7FFFFFFF), 0, entry.absolutePath());
            }
            if (entry.size() < minBytes) continue;
            LargeFile file;
            file.path = QDir::cleanPath(entry.absoluteFilePath());
            file.size = entry.size();
            file.modified = entry.lastModified();
            heap.push(file);
            if (static_cast<int>(heap.size()) > keep) heap.pop();
        }
        return true;
    };

    walk(report.root);
    report.files.reserve(static_cast<int>(heap.size()));
    while (!heap.empty()) {
        report.files.append(heap.top());
        heap.pop();
    }
    std::sort(report.files.begin(), report.files.end(),
              [](const LargeFile& a, const LargeFile& b) { return a.size > b.size; });
    report.scanned = true;
    report.elapsedMs = started.msecsTo(QDateTime::currentDateTime());
    return report;
}

}  // namespace storage_scan
