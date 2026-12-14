// 备忘：剪贴板历史的数据层，界面只读这里的结果，别在窗口里直接拼 SQL。
// 提醒（数据结构）：ClipItem 对应 SQLite 表 clip_items 的一行；kind 只有 text / image / files 三种。
#pragma once

#include <QHash>
#include <QPair>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <QVector>

struct ClipItem {
    qint64 id = 0;
    QString content;
    QString hash;
    QString sourceApp;
    qint64 createdAt = 0;
    qint64 updatedAt = 0;
    bool favorite = false;
    bool sensitive = false;
    bool pinned = false;
    int charLen = 0;
    QString kind = QStringLiteral("text");
    QString imagePath;
    QString thumbPath;
    QString filesJson;
    QString ocrText;  // 图片里识别出来的文字，没有就是空

    bool isImage() const { return kind == QLatin1String("image"); }
    bool isFiles() const { return kind == QLatin1String("files"); }
    QStringList files() const;
    QString summary() const;
    QString timeText() const;
    QString typeLabel() const;
};

// 敏感内容判定：宁可误标，不可漏标（身份证 / 手机号 / 卡号 / 密码关键词 / 长随机串）
bool detectSensitive(const QString& text);

// 剪贴板数据层：QtSql + QSQLITE，库文件沿用 Python 版的 剪贴板.db（同结构、可互相打开）
class ClipStore {
public:
    explicit ClipStore(const QString& dbPath = QString(), int maxItems = 2000, bool markSensitive = true);
    ~ClipStore();

    bool ok() const { return m_ok; }
    QString error() const { return m_error; }
    QString dbPath() const { return m_path; }
    QString imagesDir() const;

    void setLimits(int maxItems, bool markSensitive);
    int maxItems() const { return m_maxItems; }

    QPair<bool, QString> addText(const QString& text, const QString& sourceApp);
    // 插入或刷新图片；insertedId 拿回这一条记录的 id（重复图片返回旧 id），方便排 OCR。
    QPair<bool, QString> addImage(const QByteArray& png, int width, int height,
                                  const QString& sourceApp, const QByteArray& thumb = QByteArray(),
                                  qint64* insertedId = nullptr);
    QPair<bool, QString> addFiles(const QStringList& paths, const QString& sourceApp);

    // 图片 OCR 结果：一张图一行，文本和语言都存下来供搜索；空字符串也存，避免每次启动重跑。
    bool setOcrText(qint64 id, const QString& text, const QString& lang);
    QString ocrText(qint64 id) const;
    QVector<qint64> itemsNeedingOcr(int limit = 50) const;

    QVector<ClipItem> query(const QString& keyword, bool onlyFavorite, bool onlySensitive,
                            const QString& sourceApp, const QString& kind, int sinceDays,
                            int limit = 1000) const;
    int countMatching(const QString& keyword, bool onlyFavorite, bool onlySensitive,
                      const QString& sourceApp, const QString& kind, int sinceDays) const;
    QVector<QPair<QString, int>> sourceOptions() const;
    ClipItem item(qint64 id) const;

    bool toggleFavorite(qint64 id, bool* nowFavorite);
    bool togglePin(qint64 id, bool* nowPinned);
    int deleteMany(const QVector<qint64>& ids);
    int clearAll(bool includeFavorites, bool includePinned);
    QHash<QString, qint64> stats() const;

    // 备份/恢复前把 WAL 写回主库，恢复时临时关掉连接，完事再打开。
    bool checkpoint();
    bool suspend();
    bool resume();

private:
    bool open();
    void migrate();
    int prune();
    void cleanupOcr();
    void dropFiles(const QStringList& paths);
    void close();

    QString m_connName;
    QString m_path;
    QSqlDatabase m_db;
    QString m_error;
    int m_maxItems = 2000;
    bool m_markSensitive = true;
    bool m_ok = false;
};
