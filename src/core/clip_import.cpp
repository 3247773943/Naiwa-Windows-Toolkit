// 备忘：旧剪贴板库有三套（系统 APPDATA、Python 版、Qt v1.1.0.0），
// 逐库 INSERT OR IGNORE 合并；图片按原路径找到后复制到新库 images，记录置顶和收藏。
#include "core/clip_import.h"

#include "core/clip_store.h"
#include "core/config.h"
#include "core/log.h"
#include "core/paths.h"

#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

namespace clip_import {
namespace {

QString imageDestination(const QString& source, const QString& imagesDir) {
    if (source.isEmpty()) {
        return QString();
    }
    const QFileInfo info(source);
    if (!info.exists() || !info.isFile()) {
        return QString();
    }
    QDir().mkpath(imagesDir);
    const QString destination = QDir(imagesDir).filePath(info.fileName());
    if (QFileInfo::exists(destination)) {
        return QDir::fromNativeSeparators(destination);
    }
    if (!QFile::copy(info.absoluteFilePath(), destination)) {
        return QString();
    }
    return QDir::fromNativeSeparators(destination);
}

QString hashOf(const QString& content) {
    return QString::fromLatin1(QCryptographicHash::hash(content.toUtf8(), QCryptographicHash::Sha256).toHex());
}

struct OneResult {
    bool ok = true;
    int imported = 0;
    int duplicates = 0;
    QString message;
};

OneResult importOne(ClipStore* store, const QString& source, int serial) {
    OneResult result;
    if (!QFileInfo::exists(source)) {
        result.ok = false;
        result.message = QStringLiteral("不存在");
        return result;
    }

    const QString oldConn = QStringLiteral("legacy-clip-%1-%2")
                                .arg(reinterpret_cast<quintptr>(store)).arg(serial);
    const QString newConn = QStringLiteral("legacy-import-%1-%2")
                                .arg(reinterpret_cast<quintptr>(store)).arg(serial);
    QSqlDatabase::removeDatabase(oldConn);
    QSqlDatabase::removeDatabase(newConn);

    {
        QSqlDatabase oldDb = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), oldConn);
        oldDb.setDatabaseName(source);
        oldDb.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        if (!oldDb.open()) {
            result.ok = false;
            result.message = QStringLiteral("打不开：%1").arg(oldDb.lastError().text());
            oldDb = QSqlDatabase();
            QSqlDatabase::removeDatabase(oldConn);
            return result;
        }

        QSet<QString> columns;
        QSqlQuery info(oldDb);
        if (info.exec(QStringLiteral("PRAGMA table_info(clip_items)"))) {
            while (info.next()) {
                columns.insert(info.value(1).toString());
            }
        }
        if (columns.isEmpty()) {
            result.ok = false;
            result.message = QStringLiteral("没有 clip_items 表");
            oldDb.close();
            oldDb = QSqlDatabase();
            QSqlDatabase::removeDatabase(oldConn);
            return result;
        }

        QStringList select = {
            QStringLiteral("content"),
            QStringLiteral("content_hash"),
            QStringLiteral("source_app"),
            QStringLiteral("created_at"),
            QStringLiteral("updated_at"),
            QStringLiteral("is_favorite"),
            QStringLiteral("is_sensitive"),
            QStringLiteral("char_len"),
        };
        for (const QString& optional : {QStringLiteral("kind"), QStringLiteral("image_path"),
                                        QStringLiteral("thumb_path"), QStringLiteral("files_json"),
                                        QStringLiteral("is_pinned")}) {
            if (columns.contains(optional)) {
                select << optional;
            }
        }

        QSqlQuery rows(oldDb);
        if (!rows.exec(QStringLiteral("SELECT %1 FROM clip_items").arg(select.join(QStringLiteral(", "))))) {
            result.ok = false;
            result.message = QStringLiteral("读取失败：%1").arg(rows.lastError().text());
            oldDb.close();
            oldDb = QSqlDatabase();
            QSqlDatabase::removeDatabase(oldConn);
            return result;
        }

        {
            QSqlDatabase newDb = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), newConn);
            newDb.setDatabaseName(store->dbPath());
            if (!newDb.open()) {
                result.ok = false;
                result.message = QStringLiteral("新库打不开：%1").arg(newDb.lastError().text());
                newDb = QSqlDatabase();
                QSqlDatabase::removeDatabase(newConn);
                oldDb.close();
                oldDb = QSqlDatabase();
                QSqlDatabase::removeDatabase(oldConn);
                return result;
            }

            QSqlQuery insert(newDb);
            insert.prepare(QStringLiteral(
                "INSERT OR IGNORE INTO clip_items (content, content_hash, source_app, created_at, updated_at,"
                " is_favorite, is_sensitive, char_len, kind, image_path, thumb_path, files_json, is_pinned)"
                " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));

            const int indexOfKind = select.indexOf(QStringLiteral("kind"));
            const int indexOfImage = select.indexOf(QStringLiteral("image_path"));
            const int indexOfThumb = select.indexOf(QStringLiteral("thumb_path"));
            const int indexOfFiles = select.indexOf(QStringLiteral("files_json"));
            const int indexOfPinned = select.indexOf(QStringLiteral("is_pinned"));
            const QString imagesDir = store->imagesDir();
            const qint64 now = QDateTime::currentSecsSinceEpoch();

            bool began = newDb.transaction();
            while (rows.next()) {
                const QString content = rows.value(0).toString();
                if (content.isEmpty()) {
                    continue;
                }
                QString hash = rows.value(1).toString();
                if (hash.isEmpty()) {
                    hash = hashOf(content);
                }
                const QString sourceApp = rows.value(2).toString();
                qint64 created = rows.value(3).toLongLong();
                qint64 updated = rows.value(4).toLongLong();
                if (created <= 0) {
                    created = now;
                }
                if (updated <= 0) {
                    updated = created;
                }
                const bool favorite = rows.value(5).toInt() != 0;
                const bool sensitive = rows.value(6).toInt() != 0;
                const int charLen = rows.value(7).toInt() > 0 ? rows.value(7).toInt() : content.size();
                const QString kind = indexOfKind >= 0 && !rows.value(indexOfKind).toString().isEmpty()
                                         ? rows.value(indexOfKind).toString()
                                         : QStringLiteral("text");
                const QString image = indexOfImage >= 0
                                          ? imageDestination(rows.value(indexOfImage).toString(), imagesDir)
                                          : QString();
                const QString thumb = indexOfThumb >= 0
                                          ? imageDestination(rows.value(indexOfThumb).toString(), imagesDir)
                                          : QString();
                const QString filesJson = indexOfFiles >= 0 ? rows.value(indexOfFiles).toString() : QString();
                const bool pinned = indexOfPinned >= 0 && rows.value(indexOfPinned).toInt() != 0;

                insert.addBindValue(content);
                insert.addBindValue(hash);
                insert.addBindValue(sourceApp);
                insert.addBindValue(created);
                insert.addBindValue(updated);
                insert.addBindValue(favorite ? 1 : 0);
                insert.addBindValue(sensitive ? 1 : 0);
                insert.addBindValue(charLen);
                insert.addBindValue(kind);
                insert.addBindValue(image);
                insert.addBindValue(thumb);
                insert.addBindValue(filesJson);
                insert.addBindValue(pinned ? 1 : 0);
                if (!insert.exec()) {
                    if (began) {
                        newDb.rollback();
                        began = false;
                    }
                    result.ok = false;
                    result.message = QStringLiteral("写入失败：%1").arg(insert.lastError().text());
                    break;
                }
                if (insert.numRowsAffected() > 0) {
                    ++result.imported;
                } else {
                    ++result.duplicates;
                }
            }

            if (result.ok && began) {
                newDb.commit();
            } else if (began) {
                newDb.rollback();
            }
            newDb.close();
        }

        rows.finish();
        oldDb.close();
    }

    QSqlDatabase::removeDatabase(oldConn);
    QSqlDatabase::removeDatabase(newConn);
    return result;
}

} // namespace

QString legacyDbPath() {
    QString roaming = qEnvironmentVariable("APPDATA");
    if (roaming.isEmpty()) {
        roaming = QDir::homePath() + QStringLiteral("/AppData/Roaming");
    }
    return QDir(roaming).filePath(QStringLiteral("加速球/clipboard/剪贴板.db"));
}

QStringList legacyDbCandidates() {
    QStringList candidates;
    const auto add = [&candidates](const QString& path) {
        const QFileInfo info(path);
        if (!info.exists() || !info.isFile()) {
            return;
        }
        const QString normalized = QDir::fromNativeSeparators(info.absoluteFilePath());
        if (!candidates.contains(normalized, Qt::CaseInsensitive)) {
            candidates << normalized;
        }
    };

    add(legacyDbPath());

    // 开发目录下：从 build/Release 往上三级回到工具根目录，找旧加速球的 release 数据。
    const QDir root(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("../../..")));
    const QStringList dirs = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString& name : dirs) {
        if (!name.startsWith(QStringLiteral("加速球"))) {
            continue;
        }
        const QDir oldRoot(root.filePath(name));
        add(oldRoot.filePath(QStringLiteral("release/自使用/data/clipboard/剪贴板.db")));
        add(oldRoot.filePath(QStringLiteral("userdata/clipboard/剪贴板.db")));
        add(oldRoot.filePath(QStringLiteral("clipboard/剪贴板.db")));
        const QDir release(oldRoot.filePath(QStringLiteral("release")));
        const QStringList versions = release.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QString& version : versions) {
            add(release.filePath(version + QStringLiteral("/userdata/clipboard/剪贴板.db")));
        }
    }
    return candidates;
}

Result importLegacy(Config* config, ClipStore* store, const QString& legacyPath, bool force) {
    Result result;
    if (store == nullptr || !store->ok()) {
        result.ok = false;
        result.message = QStringLiteral("新剪贴板库还没准备好");
        return result;
    }
    if (!force && config != nullptr
        && config->getInt(QStringLiteral("clipboard.legacy_import_version"), 0) >= 2) {
        result.skipped = true;
        result.message = QStringLiteral("旧记录已经导入过");
        return result;
    }

    const QStringList sources = legacyPath.isEmpty() ? legacyDbCandidates()
                                                      : QStringList{legacyPath};
    int examined = 0;
    int failed = 0;
    QStringList errors;
    for (int i = 0; i < sources.size(); ++i) {
        if (!QFileInfo::exists(sources.at(i))) {
            continue;
        }
        ++examined;
        const OneResult one = importOne(store, sources.at(i), i + 1);
        result.imported += one.imported;
        result.duplicates += one.duplicates;
        if (!one.ok) {
            ++failed;
            errors << QStringLiteral("%1：%2").arg(QFileInfo(sources.at(i)).fileName(), one.message);
        }
    }

    if (config != nullptr) {
        config->set(QStringLiteral("clipboard.legacy_imported"), true);
        config->set(QStringLiteral("clipboard.legacy_import_version"), 2);
        config->save();
    }

    result.ok = failed == 0;
    result.skipped = examined == 0;
    if (examined == 0) {
        result.message = QStringLiteral("没有找到旧剪贴板库");
    } else {
        result.message = QStringLiteral("旧记录导入完成：新增 %1 条，重复 %2 条（扫描 %3 个旧库）")
                             .arg(result.imported)
                             .arg(result.duplicates)
                             .arg(examined);
        if (failed > 0) {
            result.message += QStringLiteral("；%1 个库失败：%2").arg(failed).arg(errors.join(QStringLiteral("；")));
        }
    }
    if (result.ok) {
        applog::info(QStringLiteral("[clip] ") + result.message);
    } else {
        applog::warn(QStringLiteral("[clip] ") + result.message);
    }
    return result;
}

} // namespace clip_import
