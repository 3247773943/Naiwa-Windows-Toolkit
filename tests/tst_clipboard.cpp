#include <QtTest>

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>

#include "core/clip_store.h"

class TestClipboard : public QObject {
    Q_OBJECT

private slots:
    void sensitiveDetection();
    void textDedupAndFavorite();
    void imageAndFiles();
};

void TestClipboard::sensitiveDetection() {
    QVERIFY(detectSensitive(QStringLiteral("13800138000")));
    QVERIFY(detectSensitive(QStringLiteral("110101199003071234")));
    QVERIFY(detectSensitive(QStringLiteral("密码：abc123")));
    QVERIFY(detectSensitive(QStringLiteral("abcdefghijklmnopqrstuvwxyz012345")));
    QVERIFY(!detectSensitive(QString()));
    QVERIFY(!detectSensitive(QStringLiteral("今天天气不错")));
}

void TestClipboard::textDedupAndFavorite() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    ClipStore store(dir.path() + QStringLiteral("/剪贴板.db"), 200, true);
    QVERIFY2(store.ok(), qPrintable(store.error()));

    const auto first = store.addText(QStringLiteral("第一条内容"), QStringLiteral("AppA"));
    QVERIFY2(first.first, qPrintable(first.second));
    const auto duplicate = store.addText(QStringLiteral("第一条内容"), QStringLiteral("AppB"));
    QVERIFY(!duplicate.first);
    QCOMPARE(store.stats().value(QStringLiteral("total")), qint64(1));

    QVector<ClipItem> items = store.query(QString(), false, false, QString(), QStringLiteral("text"), 0);
    QCOMPARE(items.size(), 1);
    QCOMPARE(items.at(0).sourceApp, QStringLiteral("AppB"));

    const qint64 id = items.at(0).id;
    bool flag = false;
    QVERIFY(store.toggleFavorite(id, &flag));
    QVERIFY(flag);
    QVERIFY(store.togglePin(id, &flag));
    QVERIFY(flag);
    QCOMPARE(store.item(id).favorite, true);
    QCOMPARE(store.item(id).pinned, true);
    QCOMPARE(store.deleteMany(QVector<qint64>{id}), 1);
}

void TestClipboard::imageAndFiles() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    ClipStore store(dir.path() + QStringLiteral("/剪贴板.db"), 200, true);
    QVERIFY2(store.ok(), qPrintable(store.error()));

    QImage image(8, 8, QImage::Format_ARGB32);
    image.fill(Qt::red);
    QByteArray png;
    QBuffer buffer(&png);
    QVERIFY(buffer.open(QIODevice::WriteOnly));
    QVERIFY(image.save(&buffer, "PNG"));
    buffer.close();

    const auto imageResult = store.addImage(png, 8, 8, QStringLiteral("截图工具"));
    QVERIFY2(imageResult.first, qPrintable(imageResult.second));
    const QVector<ClipItem> images = store.query(QString(), false, false, QString(), QStringLiteral("image"), 0);
    QCOMPARE(images.size(), 1);
    QVERIFY(QFile::exists(images.at(0).imagePath));

    const QString filePath = dir.path() + QStringLiteral("/附件.txt");
    QFile file(filePath);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("hello");
    file.close();
    const auto filesResult = store.addFiles(QStringList() << filePath, QStringLiteral("资源管理器"));
    QVERIFY2(filesResult.first, qPrintable(filesResult.second));
    const QVector<ClipItem> files = store.query(QString(), false, false, QString(), QStringLiteral("files"), 0);
    QCOMPARE(files.size(), 1);
    QCOMPARE(files.at(0).files().size(), 1);
    QCOMPARE(store.stats().value(QStringLiteral("total")), qint64(2));
}

QTEST_GUILESS_MAIN(TestClipboard)
#include "tst_clipboard.moc"
