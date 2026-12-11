#include <QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include "core/config.h"
#include "core/paths.h"

class TestConfig : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void defaultsAndRange();
    void clampValues();
    void badJsonFallsBack();

private:
    QTemporaryDir m_dir;
};

void TestConfig::initTestCase() {
    QVERIFY(m_dir.isValid());
    qputenv("JSQ_DATA_DIR", m_dir.path().toUtf8());
    qputenv("JSQ_PROGRAM_DIR", m_dir.path().toUtf8());
    QVERIFY(paths::ensureDirs());
}

void TestConfig::defaultsAndRange() {
    Config config;
    QCOMPARE(config.getInt(QStringLiteral("ball.size")), 88);
    QCOMPARE(config.getInt(QStringLiteral("clip.max_items")), 500);
    QCOMPARE(config.getString(QStringLiteral("campus.portal_id")), QStringLiteral("swcvc"));
    QVERIFY(config.getBool(QStringLiteral("update.auto_check")));
    QVERIFY(!config.get(QStringLiteral("no.such.key")).isValid());

    int lo = 0;
    int hi = 0;
    QVERIFY(config.intRange(QStringLiteral("ball.size"), &lo, &hi));
    QCOMPARE(lo, 64);
    QCOMPARE(hi, 160);
    QVERIFY(!config.intRange(QStringLiteral("no.such.key"), &lo, &hi));
}

void TestConfig::clampValues() {
    Config config;
    QVERIFY(config.set(QStringLiteral("ball.size"), 999));
    QCOMPARE(config.getInt(QStringLiteral("ball.size")), 160);
    QVERIFY(config.set(QStringLiteral("ball.size"), 1));
    QCOMPARE(config.getInt(QStringLiteral("ball.size")), 64);
    QVERIFY(config.set(QStringLiteral("ball.size"), 100));
    QCOMPARE(config.getInt(QStringLiteral("ball.size")), 100);
    QVERIFY(!config.set(QStringLiteral("ball.size"), QStringLiteral("不是数字")));
    QVERIFY(config.set(QStringLiteral("update.skipped_version"), QStringLiteral("v1.2.0")));
    QCOMPARE(config.getString(QStringLiteral("update.skipped_version")), QStringLiteral("v1.2.0"));
    QVERIFY(QFile::exists(paths::configFile()));
}

void TestConfig::badJsonFallsBack() {
    QFile file(paths::configFile());
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write("{ bad json");
    file.close();

    Config config;
    QVERIFY(!config.load());
    QCOMPARE(config.getInt(QStringLiteral("ball.size")), 88);
    QCOMPARE(config.getString(QStringLiteral("campus.portal_id")), QStringLiteral("swcvc"));
}

QTEST_GUILESS_MAIN(TestConfig)
#include "tst_config.moc"
