#include <QtTest>

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringList>

#include "ui/theme.h"

class TestTheme : public QObject {
    Q_OBJECT

private slots:
    void tokensSwitch();
    void stylePlaceholders();
    void windowSourcesUseTheme();
};

void TestTheme::tokensSwitch() {
    theme::setDark(false);
    const QColor lightBg = theme::palette().bg;
    const QColor lightText = theme::palette().text;
    QVERIFY(lightBg.isValid());
    QVERIFY(lightText.isValid());
    QCOMPARE(theme::isDark(), false);

    theme::setDark(true);
    const QColor darkBg = theme::palette().bg;
    const QColor darkText = theme::palette().text;
    QVERIFY(darkBg.isValid());
    QVERIFY(darkText.isValid());
    QCOMPARE(theme::isDark(), true);
    QVERIFY(darkBg != lightBg);
    QVERIFY(darkText != lightText);
    theme::setDark(false);
}

void TestTheme::stylePlaceholders() {
    const QString out = theme::style(QStringLiteral("QLabel { color: {text}; background: {panel}; }"));
    QVERIFY(out.startsWith(QStringLiteral("QLabel { color: ")));
    QVERIFY(out.contains(theme::palette().text.name()));
    QVERIFY(out.contains(theme::palette().panel.name()));
    QVERIFY(out.endsWith(QStringLiteral("; }")));
    QCOMPARE(theme::style(QStringLiteral("no-token")), QStringLiteral("no-token"));
}

void TestTheme::windowSourcesUseTheme() {
    const QStringList files = {
        QStringLiteral(ACCELBALL_SOURCE_DIR "/src/ui/clean_window.cpp"),
        QStringLiteral(ACCELBALL_SOURCE_DIR "/src/ui/clip_window.cpp"),
        QStringLiteral(ACCELBALL_SOURCE_DIR "/src/ui/campus_window.cpp"),
        QStringLiteral(ACCELBALL_SOURCE_DIR "/src/ui/settings_window.cpp"),
        QStringLiteral(ACCELBALL_SOURCE_DIR "/src/ui/update_dialog.cpp"),
    };
    const QRegularExpression hex(QStringLiteral("#[0-9A-Fa-f]{6}"));
    QStringList bad;
    for (const QString& path : files) {
        QVERIFY2(QFileInfo::exists(path), qPrintable(path));
        QFile file(path);
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(path));
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        for (int i = 0; i < lines.size(); ++i) {
            const QString& line = lines.at(i);
            if (line.contains(QStringLiteral("#E8A33A"), Qt::CaseInsensitive)) {
                continue;  // 收藏星是唯一允许的强调色，来自 Python 版。
            }
            if (hex.match(line).hasMatch()) {
                bad << QStringLiteral("%1:%2").arg(path).arg(i + 1);
            }
        }
    }
    QVERIFY2(bad.isEmpty(), qPrintable(bad.join(QStringLiteral(", "))));
}

QTEST_GUILESS_MAIN(TestTheme)
#include "tst_theme.moc"
