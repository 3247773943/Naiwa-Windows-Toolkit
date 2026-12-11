#include "core/clean_exec.h"

#include "core/log.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <windows.h>
#include <shellapi.h>

namespace clean_exec {

namespace {

QString uniqueBatchDir(const QString& root) {
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    QString candidate = QDir(root).filePath(stamp);
    int suffix = 2;
    while (QFileInfo::exists(candidate)) {
        candidate = QDir(root).filePath(QStringLiteral("%1-%2").arg(stamp).arg(suffix++));
    }
    return candidate;
}

bool movePath(const QString& from, const QString& to) {
    if (QFile::rename(from, to)) {
        return true;
    }
    const QFileInfo info(from);
    if (!info.isDir()) {
        return QFile::copy(from, to) && QFile::remove(from);
    }
    QDir source(from);
    if (!QDir().mkpath(to)) {
        return false;
    }
    bool ok = true;
    const QFileInfoList entries = source.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QFileInfo& entry : entries) {
        ok = movePath(entry.absoluteFilePath(), QDir(to).filePath(entry.fileName())) && ok;
    }
    if (ok) {
        QDir().rmdir(from);
    }
    return ok;
}

QStringList targetPaths(const CleanItem& item) {
    QStringList targets;
    if (!item.isDir) {
        targets << item.path;
        return targets;
    }
    const QDir dir(item.path);
    if (!dir.exists()) {
        return targets;
    }
    const QFileInfoList entries = dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QFileInfo& entry : entries) {
        targets << QDir::cleanPath(entry.absoluteFilePath());
    }
    return targets;
}

void writeManifest(const QString& batchDir, const QJsonArray& entries) {
    QJsonObject root;
    root.insert(QStringLiteral("created_at"), QDateTime::currentDateTime().toString(Qt::ISODate));
    root.insert(QStringLiteral("entries"), entries);
    QSaveFile file(QDir(batchDir).filePath(QStringLiteral("manifest.json")));
    if (!file.open(QIODevice::WriteOnly)) {
        logger::warn("clean", QStringLiteral("隔离区清单写入失败：%1").arg(file.errorString()));
        return;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    file.commit();
}

}  // namespace

qint64 pathSize(const QString& path, qint64* files) {
    const QFileInfo info(path);
    if (!info.exists()) {
        return 0;
    }
    if (!info.isDir()) {
        if (files) {
            *files = 1;
        }
        return info.size();
    }
    qint64 total = 0;
    qint64 count = 0;
    QDirIterator it(path, QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        total += it.fileInfo().size();
        ++count;
    }
    if (files) {
        *files = count;
    }
    return total;
}

QVector<CleanItem> scan(const QVector<clean_rules::RuleGroup>& groups, ProgressFn progress, CancelFn cancel) {
    QVector<CleanItem> result;
    int total = 0;
    for (const clean_rules::RuleGroup& group : groups) {
        for (const clean_rules::RuleItem& item : group.items) {
            ++total;
        }
    }
    int done = 0;
    for (const clean_rules::RuleGroup& group : groups) {
        for (const clean_rules::RuleItem& rule : group.items) {
            if (cancel && cancel()) {
                return result;
            }
            ++done;
            if (progress) {
                progress(done, total, rule.name);
            }
            QStringList expanded;
            for (const QString& pattern : rule.paths) {
                expanded << clean_rules::expandPaths(pattern);
            }
            for (const QString& raw : expanded) {
                const QFileInfo info(raw);
                if (!info.exists()) {
                    continue;
                }
                CleanItem item;
                item.ruleId = rule.id;
                item.name = rule.name;
                item.groupId = rule.groupId;
                item.groupName = rule.groupName;
                item.path = QDir::cleanPath(raw);
                item.risk = rule.risk;
                item.channel = rule.channel;
                item.isDir = info.isDir();
                item.app = rule.app;
                QString error;
                const QString channel = clean_rules::resolveChannel(item.path, rule, &error);
                if (channel.isEmpty()) {
                    item.blocked = error;
                    item.channel = rule.channel;
                } else {
                    item.channel = channel;
                    item.size = pathSize(item.path, &item.files);
                }
                result << item;
            }
        }
    }
    return result;
}

QPair<bool, QString> sendToRecycleBin(const QString& path) {
    QString from = QDir::toNativeSeparators(path);
    from.append(QChar(0)).append(QChar(0));
    SHFILEOPSTRUCTW op{};
    op.hwnd = nullptr;
    op.wFunc = FO_DELETE;
    op.pFrom = reinterpret_cast<PCZZWSTR>(from.utf16());
    op.pTo = nullptr;
    op.fFlags = FOF_SILENT | FOF_NOCONFIRMATION | FOF_ALLOWUNDO | FOF_NOERRORUI;
    const int result = SHFileOperationW(&op);
    if (result != 0) {
        return {false, QStringLiteral("回收站操作失败（代码 %1）").arg(result)};
    }
    if (op.fAnyOperationsAborted) {
        return {false, QStringLiteral("回收站操作被中断")};
    }
    return {true, QString()};
}

CleanReport run(const QVector<CleanItem>& items, const QString& quarantineDir, ProgressFn progress, bool dryRun,
                CancelFn cancel) {
    CleanReport report;
    const int total = items.size();
    int done = 0;
    QString batchDir;
    QJsonArray manifest;
    int entrySeq = 0;

    for (const CleanItem& item : items) {
        if (cancel && cancel()) {
            report.errors << QStringLiteral("已取消");
            break;
        }
        ++done;
        if (progress) {
            progress(done, total, item.name);
        }

        clean_rules::RuleItem rule;
        rule.id = item.ruleId;
        rule.name = item.name;
        rule.risk = item.risk;
        rule.channel = item.channel;
        QString error;
        const QString channel = clean_rules::resolveChannel(item.path, rule, &error);
        if (channel.isEmpty()) {
            ++report.failed;
            report.errors << QStringLiteral("%1：%2").arg(item.name, error);
            continue;
        }

        const QStringList targets = targetPaths(item);
        if (targets.isEmpty()) {
            ++report.failed;
            report.errors << QStringLiteral("%1：没有可清理的内容").arg(item.name);
            continue;
        }

        bool itemOk = true;
        for (const QString& target : targets) {
            if (cancel && cancel()) {
                break;
            }
            const QFileInfo info(target);
            const qint64 size = info.isDir() ? pathSize(target) : info.size();
            if (dryRun) {
                report.details << QStringLiteral("[演练] %1（%2）").arg(target).arg(clean_rules::riskLabel(item.risk));
                if (channel == clean_rules::CHANNEL_DELETABLE) {
                    report.bytesDeleted += size;
                } else {
                    report.bytesMoved += size;
                }
                continue;
            }
            if (channel == clean_rules::CHANNEL_DELETABLE) {
                QString hit;
                if (!clean_rules::isDeletablePath(target, &hit)) {
                    itemOk = false;
                    report.errors << QStringLiteral("%1：不在永久删除白名单（%2）").arg(target, hit);
                    continue;
                }
                const bool removed = info.isDir() ? QDir(target).removeRecursively() : QFile::remove(target);
                if (removed) {
                    report.bytesDeleted += size;
                } else {
                    itemOk = false;
                    report.errors << QStringLiteral("%1：删除失败").arg(target);
                }
                continue;
            }
            if (channel == clean_rules::CHANNEL_QUARANTINE) {
                QString hit;
                if (!clean_rules::isProgramFilesPath(target, &hit)) {
                    itemOk = false;
                    report.errors << QStringLiteral("%1：隔离区只收程序目录（%2）").arg(target, hit);
                    continue;
                }
                if (batchDir.isEmpty()) {
                    batchDir = uniqueBatchDir(quarantineDir);
                    QDir().mkpath(QDir(batchDir).filePath(QStringLiteral("files")));
                }
                const QString id = QStringLiteral("%1").arg(++entrySeq, 4, 10, QChar('0'));
                const QString stored = QStringLiteral("files/%1_%2").arg(id, info.fileName());
                if (movePath(target, QDir(batchDir).filePath(stored))) {
                    report.bytesMoved += size;
                    QJsonObject entry;
                    entry.insert(QStringLiteral("id"), id);
                    entry.insert(QStringLiteral("original"), target);
                    entry.insert(QStringLiteral("stored"), stored);
                    entry.insert(QStringLiteral("size"), static_cast<double>(size));
                    entry.insert(QStringLiteral("is_dir"), info.isDir());
                    manifest.append(entry);
                    writeManifest(batchDir, manifest);
                } else {
                    itemOk = false;
                    report.errors << QStringLiteral("%1：移入隔离区失败").arg(target);
                }
                continue;
            }
            const auto recycle = sendToRecycleBin(target);
            if (recycle.first) {
                report.bytesMoved += size;
            } else {
                itemOk = false;
                report.errors << QStringLiteral("%1：%2").arg(target, recycle.second);
            }
        }
        if (itemOk) {
            ++report.ok;
        } else {
            ++report.failed;
        }
    }

    logger::info("clean", QStringLiteral("清理完成：成功 %1、失败 %2、回收站/隔离区 %3 MB、永久删除 %4 MB")
                              .arg(report.ok)
                              .arg(report.failed)
                              .arg(report.bytesMoved / (1024 * 1024))
                              .arg(report.bytesDeleted / (1024 * 1024)));
    return report;
}

QVector<QuarantineEntry> quarantineEntries(const QString& quarantineDir) {
    QVector<QuarantineEntry> entries;
    const QDir root(quarantineDir);
    const QFileInfoList batches = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
    for (const QFileInfo& batch : batches) {
        QFile manifestFile(QDir(batch.absoluteFilePath()).filePath(QStringLiteral("manifest.json")));
        if (!manifestFile.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QByteArray raw = manifestFile.readAll();
        manifestFile.close();
        const QJsonObject object = QJsonDocument::fromJson(raw).object();
        const QString movedAt = object.value(QStringLiteral("created_at")).toString();
        const QJsonArray list = object.value(QStringLiteral("entries")).toArray();
        for (const QJsonValue& value : list) {
            const QJsonObject item = value.toObject();
            QuarantineEntry entry;
            entry.batch = batch.fileName();
            entry.entryId = item.value(QStringLiteral("id")).toString();
            entry.original = item.value(QStringLiteral("original")).toString();
            entry.stored = QDir(batch.absoluteFilePath()).filePath(item.value(QStringLiteral("stored")).toString());
            entry.size = static_cast<qint64>(item.value(QStringLiteral("size")).toDouble());
            entry.isDir = item.value(QStringLiteral("is_dir")).toBool();
            entry.movedAt = movedAt;
            entries << entry;
        }
    }
    return entries;
}

qint64 quarantineSize(const QString& quarantineDir, int* count) {
    int total = 0;
    qint64 bytes = 0;
    const QVector<QuarantineEntry> entries = quarantineEntries(quarantineDir);
    for (const QuarantineEntry& entry : entries) {
        ++total;
        bytes += QFileInfo::exists(entry.stored) ? pathSize(entry.stored) : entry.size;
    }
    if (count) {
        *count = total;
    }
    return bytes;
}

bool restoreEntry(const QString& quarantineDir, const QuarantineEntry& entry, QString* error) {
    Q_UNUSED(quarantineDir)
    if (QFileInfo::exists(entry.original)) {
        if (error) {
            *error = QStringLiteral("原位置已经有同名文件，先处理它：%1").arg(entry.original);
        }
        return false;
    }
    QDir().mkpath(QFileInfo(entry.original).absolutePath());
    if (!movePath(entry.stored, entry.original)) {
        if (error) {
            *error = QStringLiteral("还原失败：%1").arg(entry.original);
        }
        return false;
    }

    // 清单里删掉这一条；空批次目录整个删掉
    const QDir batchDir(QDir(quarantineDir).filePath(entry.batch));
    QFile manifestFile(batchDir.filePath(QStringLiteral("manifest.json")));
    if (manifestFile.open(QIODevice::ReadOnly)) {
        const QByteArray raw = manifestFile.readAll();
        manifestFile.close();
        QJsonObject root = QJsonDocument::fromJson(raw).object();
        QJsonArray kept;
        const QJsonArray list = root.value(QStringLiteral("entries")).toArray();
        for (const QJsonValue& value : list) {
            const QJsonObject item = value.toObject();
            if (item.value(QStringLiteral("id")).toString() == entry.entryId) {
                continue;
            }
            kept.append(item);
        }
        root.insert(QStringLiteral("entries"), kept);
        QSaveFile out(batchDir.filePath(QStringLiteral("manifest.json")));
        if (out.open(QIODevice::WriteOnly)) {
            out.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
            out.commit();
        }
        if (kept.isEmpty()) {
            QDir(batchDir.absolutePath()).removeRecursively();
        }
    }
    return true;
}

int purgeQuarantine(const QString& quarantineDir, qint64* bytes) {
    int removed = 0;
    qint64 total = 0;
    const QDir root(quarantineDir);
    const QFileInfoList batches = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo& batch : batches) {
        const QVector<QuarantineEntry> entries = quarantineEntries(quarantineDir);
        for (const QuarantineEntry& entry : entries) {
            if (entry.batch == batch.fileName()) {
                ++removed;
                total += QFileInfo::exists(entry.stored) ? pathSize(entry.stored) : entry.size;
            }
        }
        QDir(batch.absoluteFilePath()).removeRecursively();
    }
    if (bytes) {
        *bytes = total;
    }
    return removed;
}

}  // namespace clean_exec
