// 备忘：SQL 跟 Python 版逐字对齐（LIKE ESCAPE 的反斜杠别省），换掉的话老库搜索结果会变。
#include "core/clip_store.h"

#include "core/log.h"
#include "core/paths.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

namespace {

constexpr int kMaxChars = 100000;

QString sha256Hex(const QByteArray& data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

// 全角转半角：中文输入法敲出来的字母数字也能搜到
QString normalizeKeyword(const QString& text)
{
    QString out;
    out.reserve(text.size());
    for (const QChar ch : text) {
        const ushort code = ch.unicode();
        if (code == 0x3000) {
            out.append(QLatin1Char(' '));
        } else if (code >= 0xFF01 && code <= 0xFF5E) {
            out.append(QChar(static_cast<ushort>(code - 0xFEE0)));
        } else {
            out.append(ch);
        }
    }
    return out.trimmed();
}

QString likePattern(const QString& text)
{
    QString escaped = text;
    escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    escaped.replace(QLatin1Char('%'), QStringLiteral("\\%"));
    escaped.replace(QLatin1Char('_'), QStringLiteral("\\_"));
    return QLatin1Char('%') + escaped + QLatin1Char('%');
}

bool luhnOk(const QString& digits)
{
    if (digits.size() < 12) {
        return false;
    }
    int checksum = 0;
    const int parity = digits.size() % 2;
    for (int i = 0; i < digits.size(); ++i) {
        int d = digits.at(i).digitValue();
        if (i % 2 == parity) {
            d *= 2;
            if (d > 9) {
                d -= 9;
            }
        }
        checksum += d;
    }
    return checksum % 10 == 0;
}

}  // namespace

QStringList ClipItem::files() const
{
    if (filesJson.isEmpty()) {
        return {};
    }
    const QJsonDocument doc = QJsonDocument::fromJson(filesJson.toUtf8());
    if (!doc.isArray()) {
        return {};
    }
    QStringList out;
    for (const QJsonValue& value : doc.array()) {
        if (value.isString()) {
            out << value.toString();
        }
    }
    return out;
}

QString ClipItem::summary() const
{
    if (isImage()) {
        // 图片识别出文字后，列表里直接带一句，方便一眼看出搜的是哪张图。
        const QString line = ocrText.simplified();
        const QString suffix = line.isEmpty() ? QString() : QStringLiteral(" · %1").arg(line.left(28));
        return content.left(60 - suffix.size()) + suffix;
    }
    if (isFiles()) {
        return content.left(60) + (content.size() > 60 ? QStringLiteral("…") : QString());
    }
    if (sensitive) {
        return QStringLiteral("●●●●●●●●（敏感内容，%1 字，点「查看原文」才显示）").arg(charLen);
    }
    const QString oneLine = content.simplified();
    return oneLine.left(60) + (oneLine.size() > 60 ? QStringLiteral("…") : QString());
}

QString ClipItem::timeText() const
{
    return QDateTime::fromSecsSinceEpoch(updatedAt).toString(QStringLiteral("MM-dd HH:mm"));
}

QString ClipItem::typeLabel() const
{
    if (isImage()) {
        return QStringLiteral("图片");
    }
    if (isFiles()) {
        return QStringLiteral("文件");
    }
    return QStringLiteral("文字");
}

bool detectSensitive(const QString& text)
{
    if (text.isEmpty()) {
        return false;
    }
    static const QRegularExpression idCard(QStringLiteral("(?<!\\d)\\d{17}[\\dXx](?!\\d)"));
    static const QRegularExpression phone(QStringLiteral("(?<!\\d)1[3-9]\\d{9}(?!\\d)"));
    static const QRegularExpression bank(QStringLiteral("(?<![\\d-])(?:\\d[ \\-]?){15,18}\\d(?![\\d-])"));
    static const QRegularExpression secretWords(
        QStringLiteral("(password|passwd|pwd|secret|token|api[_\\-\\s]?key|access[_\\-\\s]?key|私钥|密钥|密码)"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression longKey(QStringLiteral("^[A-Za-z0-9+/=_\\-]{32,}$"));

    if (idCard.match(text).hasMatch() || phone.match(text).hasMatch()) {
        return true;
    }
    QRegularExpressionMatchIterator it = bank.globalMatch(text);
    while (it.hasNext()) {
        QString digits;
        for (const QChar ch : it.next().captured(0)) {
            if (ch.isDigit()) {
                digits.append(ch);
            }
        }
        if (digits.size() >= 16 && digits.size() <= 19) {
            return true;
        }
        if (digits.size() == 15 && luhnOk(digits)) {
            return true;
        }
    }
    if (secretWords.match(text).hasMatch() && text.trimmed().size() <= 200) {
        return true;
    }
    const QString stripped = text.trimmed();
    if (longKey.match(stripped).hasMatch()) {
        bool allDigits = true;
        for (const QChar ch : stripped) {
            if (!ch.isDigit()) {
                allDigits = false;
                break;
            }
        }
        if (!allDigits) {
            return true;
        }
    }
    return false;
}

ClipStore::ClipStore(const QString& dbPath, int maxItems, bool markSensitive)
    : m_connName(QStringLiteral("clip-%1").arg(reinterpret_cast<quintptr>(this), 0, 16))
    , m_maxItems(qMax(50, maxItems))
    , m_markSensitive(markSensitive)
{
    m_path = dbPath.isEmpty() ? paths::clipboardDir() + QStringLiteral("/剪贴板.db") : dbPath;
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    open();
}

ClipStore::~ClipStore()
{
    close();
}

QString ClipStore::imagesDir() const
{
    return QFileInfo(m_path).absolutePath() + QStringLiteral("/images");
}

void ClipStore::setLimits(int maxItems, bool markSensitive)
{
    m_maxItems = qMax(50, maxItems);
    m_markSensitive = markSensitive;
}

bool ClipStore::open()
{
    m_ok = false;
    const auto connectDb = [this]() {
        if (QSqlDatabase::contains(m_connName)) {
            QSqlDatabase::removeDatabase(m_connName);
        }
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connName);
        db.setDatabaseName(m_path);
        m_db = db;
    };

    connectDb();
    if (!m_db.open()) {
        m_error = m_db.lastError().text();
        logger::error(QStringLiteral("clip"), QStringLiteral("剪贴板库打不开：%1（%2）").arg(m_path, m_error));
        return false;
    }

    QSqlQuery pragma(m_db);
    pragma.exec(QStringLiteral("PRAGMA journal_mode=WAL"));

    const QString schema = QStringLiteral(
        "CREATE TABLE IF NOT EXISTS clip_items ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " content TEXT NOT NULL,"
        " content_hash TEXT NOT NULL,"
        " source_app TEXT,"
        " created_at INTEGER NOT NULL,"
        " updated_at INTEGER NOT NULL,"
        " is_favorite INTEGER NOT NULL DEFAULT 0,"
        " is_sensitive INTEGER NOT NULL DEFAULT 0,"
        " char_len INTEGER NOT NULL,"
        " kind TEXT NOT NULL DEFAULT 'text',"
        " image_path TEXT,"
        " thumb_path TEXT,"
        " files_json TEXT"
        ")");
    QSqlQuery create(m_db);
    if (!create.exec(schema) || !create.exec(QStringLiteral(
            "CREATE UNIQUE INDEX IF NOT EXISTS idx_clip_hash ON clip_items(content_hash)"))
        || !create.exec(QStringLiteral(
            "CREATE INDEX IF NOT EXISTS idx_clip_time ON clip_items(updated_at DESC)"))
        || !create.exec(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS clip_ocr ("
            " item_id INTEGER PRIMARY KEY,"
            " text TEXT NOT NULL,"
            " lang TEXT,"
            " created_at INTEGER NOT NULL"
            ")"))) {
        m_error = create.lastError().text();
        logger::error(QStringLiteral("clip"), QStringLiteral("剪贴板建表失败：%1").arg(m_error));
        m_db.close();
        return false;
    }

    migrate();
    QDir().mkpath(imagesDir());
    m_ok = true;
    logger::info(QStringLiteral("clip"), QStringLiteral("剪贴板库已打开：%1（上限 %2 条）").arg(m_path).arg(m_maxItems));
    return true;
}

void ClipStore::migrate()
{
    QSet<QString> columns;
    QSqlQuery info(m_db);
    if (info.exec(QStringLiteral("PRAGMA table_info(clip_items)"))) {
        while (info.next()) {
            columns.insert(info.value(1).toString());
        }
    }
    struct Column {
        const char* name;
        const char* ddl;
    };
    static const Column wanted[] = {
        {"kind", "ALTER TABLE clip_items ADD COLUMN kind TEXT NOT NULL DEFAULT 'text'"},
        {"image_path", "ALTER TABLE clip_items ADD COLUMN image_path TEXT"},
        {"thumb_path", "ALTER TABLE clip_items ADD COLUMN thumb_path TEXT"},
        {"files_json", "ALTER TABLE clip_items ADD COLUMN files_json TEXT"},
        {"is_pinned", "ALTER TABLE clip_items ADD COLUMN is_pinned INTEGER NOT NULL DEFAULT 0"},
    };
    for (const Column& column : wanted) {
        if (columns.contains(QString::fromLatin1(column.name))) {
            continue;
        }
        QSqlQuery alter(m_db);
        if (!alter.exec(QString::fromLatin1(column.ddl))) {
            logger::warn(QStringLiteral("clip"),
                         QStringLiteral("补列 %1 失败：%2").arg(QString::fromLatin1(column.name), alter.lastError().text()));
        }
    }
    QSqlQuery index(m_db);
    if (!index.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_clip_source ON clip_items(source_app)"))
        || !index.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_clip_kind ON clip_items(kind)"))
        || !index.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_clip_pin ON clip_items(is_pinned, updated_at DESC)"))) {
        logger::warn(QStringLiteral("clip"), QStringLiteral("剪贴板索引创建失败：%1").arg(index.lastError().text()));
    }
}

bool ClipStore::checkpoint()
{
    if (!m_ok) {
        return false;
    }
    QSqlQuery query(m_db);
    return query.exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)"));
}

bool ClipStore::suspend()
{
    if (!m_ok) {
        return true;
    }
    m_ok = false;
    close();
    return true;
}

bool ClipStore::resume()
{
    if (m_ok) {
        return true;
    }
    return open();
}

void ClipStore::close()
{
    if (!m_db.isValid()) {
        return;
    }
    m_db.close();
    m_db = QSqlDatabase();
    QSqlDatabase::removeDatabase(m_connName);
}

QPair<bool, QString> ClipStore::addText(const QString& text, const QString& sourceApp)
{
    if (!m_ok) {
        return {false, QStringLiteral("剪贴板库不可用")};
    }
    if (text.isEmpty()) {
        return {false, QStringLiteral("空内容")};
    }
    if (text.size() > kMaxChars) {
        return {false, QStringLiteral("内容过大（%1 字，上限 %2）").arg(text.size()).arg(kMaxChars)};
    }
    const QString hash = sha256Hex(text.toUtf8());
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const int sensitive = (m_markSensitive && detectSensitive(text)) ? 1 : 0;

    QSqlQuery find(m_db);
    find.prepare(QStringLiteral("SELECT id FROM clip_items WHERE content_hash = ?"));
    find.addBindValue(hash);
    if (find.exec() && find.next()) {
        QSqlQuery update(m_db);
        update.prepare(QStringLiteral("UPDATE clip_items SET updated_at = ?, source_app = ?, is_sensitive = ? WHERE id = ?"));
        update.addBindValue(now);
        update.addBindValue(sourceApp);
        update.addBindValue(sensitive);
        update.addBindValue(find.value(0));
        update.exec();
        return {false, QStringLiteral("重复内容，已刷新时间")};
    }

    QSqlQuery insert(m_db);
    insert.prepare(QStringLiteral(
        "INSERT INTO clip_items (content, content_hash, source_app, created_at, updated_at,"
        " is_favorite, is_sensitive, char_len, kind) VALUES (?, ?, ?, ?, ?, 0, ?, ?, 'text')"));
    insert.addBindValue(text);
    insert.addBindValue(hash);
    insert.addBindValue(sourceApp);
    insert.addBindValue(now);
    insert.addBindValue(now);
    insert.addBindValue(sensitive);
    insert.addBindValue(text.size());
    if (!insert.exec()) {
        return {false, QStringLiteral("入库失败：%1").arg(insert.lastError().text())};
    }
    const int pruned = prune();
    return {true, QStringLiteral("已入库%1").arg(pruned > 0 ? QStringLiteral("，并淘汰 %1 条旧记录").arg(pruned) : QString())};
}

QPair<bool, QString> ClipStore::addImage(const QByteArray& png, int width, int height,
                                         const QString& sourceApp, const QByteArray& thumb,
                                         qint64* insertedId)
{
    if (insertedId != nullptr) {
        *insertedId = 0;
    }
    if (!m_ok) {
        return {false, QStringLiteral("剪贴板库不可用")};
    }
    if (png.isEmpty()) {
        return {false, QStringLiteral("空图片")};
    }
    const QString hash = QStringLiteral("img:") + sha256Hex(png);
    const qint64 now = QDateTime::currentSecsSinceEpoch();

    QSqlQuery find(m_db);
    find.prepare(QStringLiteral("SELECT id FROM clip_items WHERE content_hash = ?"));
    find.addBindValue(hash);
    if (find.exec() && find.next()) {
        QSqlQuery update(m_db);
        update.prepare(QStringLiteral("UPDATE clip_items SET updated_at = ?, source_app = ? WHERE id = ?"));
        update.addBindValue(now);
        update.addBindValue(sourceApp);
        update.addBindValue(find.value(0));
        update.exec();
        if (insertedId != nullptr) {
            *insertedId = find.value(0).toLongLong();
        }
        return {false, QStringLiteral("重复图片，已刷新时间")};
    }

    QDir().mkpath(imagesDir());
    const QString sha = hash.mid(4, 16);
    const QString imagePath = imagesDir() + QLatin1Char('/') + sha + QStringLiteral(".png");
    QFile imageFile(imagePath);
    if (!imageFile.open(QIODevice::WriteOnly) || imageFile.write(png) != png.size()) {
        return {false, QStringLiteral("保存图片失败：%1").arg(imageFile.errorString())};
    }
    imageFile.close();

    QString thumbPath;
    if (!thumb.isEmpty()) {
        thumbPath = imagesDir() + QLatin1Char('/') + sha + QStringLiteral("_thumb.png");
        QFile thumbFile(thumbPath);
        if (thumbFile.open(QIODevice::WriteOnly)) {
            thumbFile.write(thumb);
            thumbFile.close();
        } else {
            thumbPath.clear();
        }
    }

    QSqlQuery insert(m_db);
    insert.prepare(QStringLiteral(
        "INSERT INTO clip_items (content, content_hash, source_app, created_at, updated_at,"
        " is_favorite, is_sensitive, char_len, kind, image_path, thumb_path)"
        " VALUES (?, ?, ?, ?, ?, 0, 0, 0, 'image', ?, ?)"));
    insert.addBindValue(QStringLiteral("[图片] %1×%2").arg(width).arg(height));
    insert.addBindValue(hash);
    insert.addBindValue(sourceApp);
    insert.addBindValue(now);
    insert.addBindValue(now);
    insert.addBindValue(imagePath);
    insert.addBindValue(thumbPath);
    if (!insert.exec()) {
        return {false, QStringLiteral("图片入库失败：%1").arg(insert.lastError().text())};
    }
    if (insertedId != nullptr) {
        *insertedId = insert.lastInsertId().toLongLong();
    }
    const int pruned = prune();
    return {true, QStringLiteral("图片已入库%1").arg(pruned > 0 ? QStringLiteral("，并淘汰 %1 条旧记录").arg(pruned) : QString())};
}

QPair<bool, QString> ClipStore::addFiles(const QStringList& pathsList, const QString& sourceApp)
{
    if (!m_ok) {
        return {false, QStringLiteral("剪贴板库不可用")};
    }
    QStringList clean;
    for (const QString& raw : pathsList) {
        const QString path = raw.trimmed();
        if (!path.isEmpty()) {
            clean << path;
        }
    }
    if (clean.isEmpty()) {
        return {false, QStringLiteral("空文件列表")};
    }
    const QString key = clean.join(QLatin1Char('\n'));
    const QString hash = QStringLiteral("files:") + sha256Hex(key.toUtf8());
    const qint64 now = QDateTime::currentSecsSinceEpoch();

    QSqlQuery find(m_db);
    find.prepare(QStringLiteral("SELECT id FROM clip_items WHERE content_hash = ?"));
    find.addBindValue(hash);
    if (find.exec() && find.next()) {
        QSqlQuery update(m_db);
        update.prepare(QStringLiteral("UPDATE clip_items SET updated_at = ?, source_app = ? WHERE id = ?"));
        update.addBindValue(now);
        update.addBindValue(sourceApp);
        update.addBindValue(find.value(0));
        update.exec();
        return {false, QStringLiteral("重复文件列表，已刷新时间")};
    }

    QStringList names;
    for (const QString& path : clean) {
        names << QFileInfo(path).fileName();
    }
    QString head = names.mid(0, 3).join(QStringLiteral("、"));
    if (names.size() > 3) {
        head += QStringLiteral("…");
    }
    const QString content = QStringLiteral("[文件] %1 个：%2").arg(clean.size()).arg(head);

    QJsonArray array;
    for (const QString& path : clean) {
        array.append(path);
    }
    const QString filesJson = QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));

    QSqlQuery insert(m_db);
    insert.prepare(QStringLiteral(
        "INSERT INTO clip_items (content, content_hash, source_app, created_at, updated_at,"
        " is_favorite, is_sensitive, char_len, kind, files_json)"
        " VALUES (?, ?, ?, ?, ?, 0, 0, 0, 'files', ?)"));
    insert.addBindValue(content);
    insert.addBindValue(hash);
    insert.addBindValue(sourceApp);
    insert.addBindValue(now);
    insert.addBindValue(now);
    insert.addBindValue(filesJson);
    if (!insert.exec()) {
        return {false, QStringLiteral("文件列表入库失败：%1").arg(insert.lastError().text())};
    }
    const int pruned = prune();
    return {true, QStringLiteral("文件列表已入库%1").arg(pruned > 0 ? QStringLiteral("，并淘汰 %1 条旧记录").arg(pruned) : QString())};
}

QVector<ClipItem> ClipStore::query(const QString& keyword, bool onlyFavorite, bool onlySensitive,
                                   const QString& sourceApp, const QString& kind, int sinceDays,
                                   int limit) const
{
    QVector<ClipItem> out;
    if (!m_ok) {
        return out;
    }
    QString where;
    QVariantList params;
    if (!keyword.trimmed().isEmpty()) {
        const QString like = likePattern(normalizeKeyword(keyword));
        where += QStringLiteral(" AND (content LIKE ? ESCAPE '\\' OR source_app LIKE ? ESCAPE '\\'"
                                " OR image_path LIKE ? ESCAPE '\\' OR files_json LIKE ? ESCAPE '\\'"
                                " OR EXISTS(SELECT 1 FROM clip_ocr WHERE item_id = clip_items.id"
                                " AND text LIKE ? ESCAPE '\\'))");
        params << like << like << like << like << like;
    }
    if (onlyFavorite) {
        where += QStringLiteral(" AND is_favorite = 1");
    }
    if (onlySensitive) {
        where += QStringLiteral(" AND is_sensitive = 1");
    }
    if (!sourceApp.isEmpty()) {
        where += QStringLiteral(" AND source_app = ?");
        params << sourceApp;
    }
    if (kind == QLatin1String("text") || kind == QLatin1String("image") || kind == QLatin1String("files")) {
        where += QStringLiteral(" AND kind = ?");
        params << kind;
    }
    if (sinceDays > 0) {
        const QDate today = QDate::currentDate();
        const qint64 since = QDateTime(today.addDays(-(sinceDays - 1)), QTime(0, 0)).toSecsSinceEpoch();
        where += QStringLiteral(" AND updated_at >= ?");
        params << since;
    }
    QSqlQuery sql(m_db);
    sql.prepare(QStringLiteral("SELECT clip_items.*,"
                               " (SELECT text FROM clip_ocr WHERE item_id = clip_items.id) AS ocr_text"
                               " FROM clip_items WHERE 1=1") + where
                + QStringLiteral(" ORDER BY is_pinned DESC, is_favorite DESC, updated_at DESC LIMIT ?"));
    for (const QVariant& value : params) {
        sql.addBindValue(value);
    }
    sql.addBindValue(limit);
    if (!sql.exec()) {
        logger::warn(QStringLiteral("clip"), QStringLiteral("查询剪贴板失败：%1").arg(sql.lastError().text()));
        return out;
    }
    while (sql.next()) {
        ClipItem item;
        item.id = sql.value(QStringLiteral("id")).toLongLong();
        item.content = sql.value(QStringLiteral("content")).toString();
        item.hash = sql.value(QStringLiteral("content_hash")).toString();
        item.sourceApp = sql.value(QStringLiteral("source_app")).toString();
        item.createdAt = sql.value(QStringLiteral("created_at")).toLongLong();
        item.updatedAt = sql.value(QStringLiteral("updated_at")).toLongLong();
        item.favorite = sql.value(QStringLiteral("is_favorite")).toInt() != 0;
        item.sensitive = sql.value(QStringLiteral("is_sensitive")).toInt() != 0;
        item.charLen = sql.value(QStringLiteral("char_len")).toInt();
        item.kind = sql.value(QStringLiteral("kind")).toString();
        item.imagePath = sql.value(QStringLiteral("image_path")).toString();
        item.thumbPath = sql.value(QStringLiteral("thumb_path")).toString();
        item.filesJson = sql.value(QStringLiteral("files_json")).toString();
        item.pinned = sql.value(QStringLiteral("is_pinned")).toInt() != 0;
        item.ocrText = sql.value(QStringLiteral("ocr_text")).toString();
        out << item;
    }
    return out;
}

int ClipStore::countMatching(const QString& keyword, bool onlyFavorite, bool onlySensitive,
                             const QString& sourceApp, const QString& kind, int sinceDays) const
{
    if (!m_ok) {
        return 0;
    }
    QString where;
    QVariantList params;
    if (!keyword.trimmed().isEmpty()) {
        const QString like = likePattern(normalizeKeyword(keyword));
        where += QStringLiteral(" AND (content LIKE ? ESCAPE '\\' OR source_app LIKE ? ESCAPE '\\'"
                                " OR image_path LIKE ? ESCAPE '\\' OR files_json LIKE ? ESCAPE '\\'"
                                " OR EXISTS(SELECT 1 FROM clip_ocr WHERE item_id = clip_items.id"
                                " AND text LIKE ? ESCAPE '\\'))");
        params << like << like << like << like << like;
    }
    if (onlyFavorite) {
        where += QStringLiteral(" AND is_favorite = 1");
    }
    if (onlySensitive) {
        where += QStringLiteral(" AND is_sensitive = 1");
    }
    if (!sourceApp.isEmpty()) {
        where += QStringLiteral(" AND source_app = ?");
        params << sourceApp;
    }
    if (kind == QLatin1String("text") || kind == QLatin1String("image") || kind == QLatin1String("files")) {
        where += QStringLiteral(" AND kind = ?");
        params << kind;
    }
    if (sinceDays > 0) {
        const qint64 since = QDateTime(QDate::currentDate().addDays(-(sinceDays - 1)), QTime(0, 0)).toSecsSinceEpoch();
        where += QStringLiteral(" AND updated_at >= ?");
        params << since;
    }
    QSqlQuery sql(m_db);
    sql.prepare(QStringLiteral("SELECT COUNT(*) FROM clip_items WHERE 1=1") + where);
    for (const QVariant& value : params) {
        sql.addBindValue(value);
    }
    if (!sql.exec() || !sql.next()) {
        return 0;
    }
    return sql.value(0).toInt();
}

QVector<QPair<QString, int>> ClipStore::sourceOptions() const
{
    QVector<QPair<QString, int>> out;
    if (!m_ok) {
        return out;
    }
    QSqlQuery sql(m_db);
    if (!sql.exec(QStringLiteral("SELECT source_app, COUNT(*) FROM clip_items GROUP BY source_app"))) {
        return out;
    }
    while (sql.next()) {
        out.append({sql.value(0).toString(), sql.value(1).toInt()});
    }
    return out;
}

ClipItem ClipStore::item(qint64 id) const
{
    ClipItem item;
    if (!m_ok) {
        return item;
    }
    QSqlQuery sql(m_db);
    sql.prepare(QStringLiteral("SELECT clip_items.*,"
                               " (SELECT text FROM clip_ocr WHERE item_id = clip_items.id) AS ocr_text"
                               " FROM clip_items WHERE id = ?"));
    sql.addBindValue(id);
    if (!sql.exec() || !sql.next()) {
        return item;
    }
    item.id = sql.value(QStringLiteral("id")).toLongLong();
    item.content = sql.value(QStringLiteral("content")).toString();
    item.hash = sql.value(QStringLiteral("content_hash")).toString();
    item.sourceApp = sql.value(QStringLiteral("source_app")).toString();
    item.createdAt = sql.value(QStringLiteral("created_at")).toLongLong();
    item.updatedAt = sql.value(QStringLiteral("updated_at")).toLongLong();
    item.favorite = sql.value(QStringLiteral("is_favorite")).toInt() != 0;
    item.sensitive = sql.value(QStringLiteral("is_sensitive")).toInt() != 0;
    item.charLen = sql.value(QStringLiteral("char_len")).toInt();
    item.kind = sql.value(QStringLiteral("kind")).toString();
    item.imagePath = sql.value(QStringLiteral("image_path")).toString();
    item.thumbPath = sql.value(QStringLiteral("thumb_path")).toString();
    item.filesJson = sql.value(QStringLiteral("files_json")).toString();
    item.pinned = sql.value(QStringLiteral("is_pinned")).toInt() != 0;
    item.ocrText = sql.value(QStringLiteral("ocr_text")).toString();
    return item;
}

bool ClipStore::setOcrText(qint64 id, const QString& text, const QString& lang)
{
    if (!m_ok || id <= 0) {
        return false;
    }
    QSqlQuery sql(m_db);
    sql.prepare(QStringLiteral("INSERT INTO clip_ocr (item_id, text, lang, created_at) VALUES (?, ?, ?, ?)"
                               " ON CONFLICT(item_id) DO UPDATE SET text = excluded.text,"
                               " lang = excluded.lang, created_at = excluded.created_at"));
    sql.addBindValue(id);
    sql.addBindValue(text);
    sql.addBindValue(lang);
    sql.addBindValue(QDateTime::currentSecsSinceEpoch());
    if (!sql.exec()) {
        logger::warn(QStringLiteral("clip"), QStringLiteral("保存图片文字失败：%1").arg(sql.lastError().text()));
        return false;
    }
    if (m_markSensitive && detectSensitive(text)) {
        QSqlQuery mark(m_db);
        mark.prepare(QStringLiteral("UPDATE clip_items SET is_sensitive = 1 WHERE id = ?"));
        mark.addBindValue(id);
        mark.exec();
    }
    return true;
}

QString ClipStore::ocrText(qint64 id) const
{
    if (!m_ok || id <= 0) {
        return QString();
    }
    QSqlQuery sql(m_db);
    sql.prepare(QStringLiteral("SELECT text FROM clip_ocr WHERE item_id = ?"));
    sql.addBindValue(id);
    if (sql.exec() && sql.next()) {
        return sql.value(0).toString();
    }
    return QString();
}

QVector<qint64> ClipStore::itemsNeedingOcr(int limit) const
{
    QVector<qint64> out;
    if (!m_ok) {
        return out;
    }
    QSqlQuery sql(m_db);
    sql.prepare(QStringLiteral("SELECT id FROM clip_items"
                               " WHERE kind = 'image' AND image_path IS NOT NULL AND image_path <> ''"
                               " AND NOT EXISTS(SELECT 1 FROM clip_ocr WHERE item_id = clip_items.id)"
                               " ORDER BY updated_at DESC LIMIT ?"));
    sql.addBindValue(qMax(1, limit));
    if (sql.exec()) {
        while (sql.next()) {
            out << sql.value(0).toLongLong();
        }
    }
    return out;
}

bool ClipStore::toggleFavorite(qint64 id, bool* nowFavorite)
{
    if (!m_ok) {
        return false;
    }
    QSqlQuery sql(m_db);
    sql.prepare(QStringLiteral("SELECT is_favorite FROM clip_items WHERE id = ?"));
    sql.addBindValue(id);
    if (!sql.exec() || !sql.next()) {
        return false;
    }
    const bool value = sql.value(0).toInt() == 0;
    QSqlQuery update(m_db);
    update.prepare(QStringLiteral("UPDATE clip_items SET is_favorite = ? WHERE id = ?"));
    update.addBindValue(value ? 1 : 0);
    update.addBindValue(id);
    update.exec();
    if (nowFavorite != nullptr) {
        *nowFavorite = value;
    }
    return true;
}

bool ClipStore::togglePin(qint64 id, bool* nowPinned)
{
    if (!m_ok) {
        return false;
    }
    QSqlQuery sql(m_db);
    sql.prepare(QStringLiteral("SELECT is_pinned FROM clip_items WHERE id = ?"));
    sql.addBindValue(id);
    if (!sql.exec() || !sql.next()) {
        return false;
    }
    const bool value = sql.value(0).toInt() == 0;
    QSqlQuery update(m_db);
    update.prepare(QStringLiteral("UPDATE clip_items SET is_pinned = ? WHERE id = ?"));
    update.addBindValue(value ? 1 : 0);
    update.addBindValue(id);
    update.exec();
    if (nowPinned != nullptr) {
        *nowPinned = value;
    }
    return true;
}

int ClipStore::deleteMany(const QVector<qint64>& ids)
{
    if (!m_ok || ids.isEmpty()) {
        return 0;
    }
    QStringList imagePaths;
    QStringList thumbPaths;
    int removed = 0;
    for (int start = 0; start < ids.size(); start += 500) {
        const QVector<qint64> chunk = ids.mid(start, 500);
        QStringList marks;
        for (int i = 0; i < chunk.size(); ++i) {
            marks << QStringLiteral("?");
        }
        const QString list = marks.join(QLatin1Char(','));
        QSqlQuery find(m_db);
        find.prepare(QStringLiteral("SELECT image_path, thumb_path FROM clip_items WHERE id IN (")
                     + list + QStringLiteral(")"));
        for (qint64 id : chunk) {
            find.addBindValue(id);
        }
        if (find.exec()) {
            while (find.next()) {
                if (!find.value(0).toString().isEmpty()) {
                    imagePaths << find.value(0).toString();
                }
                if (!find.value(1).toString().isEmpty()) {
                    thumbPaths << find.value(1).toString();
                }
            }
        }
        QSqlQuery remove(m_db);
        remove.prepare(QStringLiteral("DELETE FROM clip_items WHERE id IN (") + list + QStringLiteral(")"));
        for (qint64 id : chunk) {
            remove.addBindValue(id);
        }
        if (remove.exec()) {
            removed += remove.numRowsAffected();
        }
    }
    dropFiles(imagePaths + thumbPaths);
    QSqlQuery clean(m_db);
    clean.exec(QStringLiteral("DELETE FROM clip_ocr WHERE item_id NOT IN (SELECT id FROM clip_items)"));
    return removed;
}

int ClipStore::clearAll(bool includeFavorites, bool includePinned)
{
    if (!m_ok) {
        return 0;
    }
    QString where = QStringLiteral(" WHERE 1=1");
    if (!includeFavorites) {
        where += QStringLiteral(" AND is_favorite = 0");
    }
    if (!includePinned) {
        where += QStringLiteral(" AND is_pinned = 0");
    }
    QStringList files;
    QSqlQuery find(m_db);
    if (find.exec(QStringLiteral("SELECT image_path, thumb_path FROM clip_items") + where)) {
        while (find.next()) {
            if (!find.value(0).toString().isEmpty()) {
                files << find.value(0).toString();
            }
            if (!find.value(1).toString().isEmpty()) {
                files << find.value(1).toString();
            }
        }
    }
    QSqlQuery remove(m_db);
    if (!remove.exec(QStringLiteral("DELETE FROM clip_items") + where)) {
        logger::warn(QStringLiteral("clip"), QStringLiteral("清空剪贴板失败：%1").arg(remove.lastError().text()));
        return 0;
    }
    const int removed = remove.numRowsAffected();
    dropFiles(files);
    QSqlQuery clean(m_db);
    clean.exec(QStringLiteral("DELETE FROM clip_ocr WHERE item_id NOT IN (SELECT id FROM clip_items)"));
    return removed;
}

QHash<QString, qint64> ClipStore::stats() const
{
    QHash<QString, qint64> out;
    if (!m_ok) {
        return out;
    }
    QSqlQuery sql(m_db);
    if (sql.exec(QStringLiteral("SELECT COUNT(*) FROM clip_items")) && sql.next()) {
        out.insert(QStringLiteral("total"), sql.value(0).toLongLong());
    }
    if (sql.exec(QStringLiteral("SELECT COUNT(*) FROM clip_items WHERE is_favorite = 1")) && sql.next()) {
        out.insert(QStringLiteral("favorites"), sql.value(0).toLongLong());
    }
    if (sql.exec(QStringLiteral("SELECT COUNT(*) FROM clip_items WHERE is_sensitive = 1")) && sql.next()) {
        out.insert(QStringLiteral("sensitive"), sql.value(0).toLongLong());
    }
    if (sql.exec(QStringLiteral("SELECT COALESCE(SUM(char_len), 0) FROM clip_items")) && sql.next()) {
        out.insert(QStringLiteral("chars"), sql.value(0).toLongLong());
    }
    for (const QString& kind : {QStringLiteral("image"), QStringLiteral("files"), QStringLiteral("pinned")}) {
        const QString column = kind == QLatin1String("pinned") ? QStringLiteral("is_pinned") : QStringLiteral("kind");
        const QString value = kind == QLatin1String("pinned") ? QStringLiteral("1") : kind;
        if (sql.exec(QStringLiteral("SELECT COUNT(*) FROM clip_items WHERE %1 = '%2'").arg(column, value)) && sql.next()) {
            out.insert(kind, sql.value(0).toLongLong());
        }
    }
    qint64 bytes = 0;
    for (const QString& suffix : {QString(), QStringLiteral("-wal"), QStringLiteral("-shm")}) {
        const QFileInfo info(m_path + suffix);
        if (info.isFile()) {
            bytes += info.size();
        }
    }
    out.insert(QStringLiteral("db_bytes"), bytes);
    out.insert(QStringLiteral("max_items"), m_maxItems);
    return out;
}

int ClipStore::prune()
{
    if (!m_ok) {
        return 0;
    }
    QSqlQuery count(m_db);
    if (!count.exec(QStringLiteral("SELECT COUNT(*) FROM clip_items")) || !count.next()) {
        return 0;
    }
    const int overflow = count.value(0).toInt() - m_maxItems;
    if (overflow <= 0) {
        return 0;
    }
    QStringList files;
    QSqlQuery find(m_db);
    find.prepare(QStringLiteral("SELECT image_path, thumb_path FROM clip_items"
                                " WHERE is_favorite = 0 AND is_pinned = 0"
                                " ORDER BY updated_at ASC LIMIT ?"));
    find.addBindValue(overflow);
    if (find.exec()) {
        while (find.next()) {
            if (!find.value(0).toString().isEmpty()) {
                files << find.value(0).toString();
            }
            if (!find.value(1).toString().isEmpty()) {
                files << find.value(1).toString();
            }
        }
    }
    QSqlQuery remove(m_db);
    remove.prepare(QStringLiteral("DELETE FROM clip_items WHERE id IN ("
                                  " SELECT id FROM clip_items"
                                  " WHERE is_favorite = 0 AND is_pinned = 0"
                                  " ORDER BY updated_at ASC LIMIT ?)"));
    remove.addBindValue(overflow);
    if (!remove.exec()) {
        return 0;
    }
    const int removed = remove.numRowsAffected();
    dropFiles(files);
    QSqlQuery clean(m_db);
    clean.exec(QStringLiteral("DELETE FROM clip_ocr WHERE item_id NOT IN (SELECT id FROM clip_items)"));
    return removed;
}

void ClipStore::dropFiles(const QStringList& paths)
{
    for (const QString& path : paths) {
        if (path.isEmpty()) {
            continue;
        }
        if (QFile::exists(path) && !QFile::remove(path)) {
            logger::warn(QStringLiteral("clip"), QStringLiteral("删除剪贴板图片失败：%1").arg(path));
        }
    }
}
