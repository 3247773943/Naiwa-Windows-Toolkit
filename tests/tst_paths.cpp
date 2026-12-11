#include <QtTest>

#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>

#include "core/paths.h"

class TestPaths : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void dataRootUsesSandbox();
    void layoutIsStable();
    void ensureDirsCreatesAll();

private:
    QTemporaryDir m_dir;
};

void TestPaths::initTestCase() {
    QVERIFY(m_dir.isValid());
    qputenv("JSQ_DATA_DIR", m_dir.path().toUtf8());
    qputenv("JSQ_PROGRAM_DIR", m_dir.path().toUtf8());
}

void TestPaths::dataRootUsesSandbox() {
    QCOMPARE(paths::dataRoot(), QDir::cleanPath(m_dir.path()));
    QCOMPARE(paths::programDir(), QDir::cleanPath(m_dir.path()));
}

void TestPaths::layoutIsStable() {
    QCOMPARE(paths::configDir(), paths::dataRoot() + QStringLiteral("/config"));
    QCOMPARE(paths::logsDir(), paths::dataRoot() + QStringLiteral("/logs"));
    QCOMPARE(paths::clipboardDir(), paths::dataRoot() + QStringLiteral("/clipboard"));
    QCOMPARE(paths::quarantineDir(), paths::dataRoot() + QStringLiteral("/quarantine"));
    QCOMPARE(paths::cacheDir(), paths::dataRoot() + QStringLiteral("/cache"));
    QCOMPARE(paths::configFile(), paths::configDir() + QStringLiteral("/配置.json"));
    QCOMPARE(paths::resourceFile(QStringLiteral("skin_naiva/idle_left.png")),
             paths::resourcesDir() + QStringLiteral("/skin_naiva/idle_left.png"));
}

void TestPaths::ensureDirsCreatesAll() {
    QVERIFY(paths::ensureDirs());
    QVERIFY(QFileInfo(paths::configDir()).isDir());
    QVERIFY(QFileInfo(paths::logsDir()).isDir());
    QVERIFY(QFileInfo(paths::clipboardDir()).isDir());
    QVERIFY(QFileInfo(paths::quarantineDir()).isDir());
    QVERIFY(QFileInfo(paths::cacheDir()).isDir());
}

QTEST_GUILESS_MAIN(TestPaths)
#include "tst_paths.moc"
