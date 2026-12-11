#include <QtTest>

#include "core/deep_boost.h"

class TestBoost : public QObject {
    Q_OBJECT

private slots:
    void strengthsAndPlans();
    void statusTexts();
    void jsonRoundTrip();
};

void TestBoost::strengthsAndPlans() {
    QCOMPARE(deep_boost::defaultStrength(), QStringLiteral("standard"));
    QCOMPARE(deep_boost::strengths(), QStringList() << QStringLiteral("gentle") << QStringLiteral("standard") << QStringLiteral("full"));
    QCOMPARE(deep_boost::planFor(QStringLiteral("gentle")).size(), 2);
    QCOMPARE(deep_boost::planFor(QStringLiteral("standard")).size(), 2);
    QCOMPARE(deep_boost::planFor(QStringLiteral("full")).size(), 4);
    QCOMPARE(deep_boost::planFor(QStringLiteral("bogus")).size(), 2);
}

void TestBoost::statusTexts() {
    QCOMPARE(deep_boost::statusText(0), QStringLiteral("成功"));
    QCOMPARE(deep_boost::statusText(0xC0000061u), QStringLiteral("权限不足（需要管理员）"));
    QVERIFY(deep_boost::statusText(0x1234u).startsWith(QStringLiteral("失败 0x00001234")));
}

void TestBoost::jsonRoundTrip() {
    DeepBoostResult result;
    result.elevated = true;
    result.privileges.insert(QStringLiteral("SeProfileSingleProcessPrivilege"), true);
    result.availBeforeMB = 1000;
    result.availAfterMB = 1400;
    result.percentBefore = 70;
    result.percentAfter = 55;
    result.cacheBeforeMB = 500;
    result.cacheAfterMB = 300;
    result.costMs = 2200;
    result.strength = QStringLiteral("full");
    DeepStep step;
    step.name = QStringLiteral("清工作集");
    step.status = QStringLiteral("成功");
    step.ok = true;
    result.steps.append(step);

    const DeepBoostResult back = DeepBoostResult::fromJson(result.toJson());
    QVERIFY(back.elevated);
    QCOMPARE(back.availBeforeMB, quint64(1000));
    QCOMPARE(back.availAfterMB, quint64(1400));
    QCOMPARE(back.percentBefore, 70);
    QCOMPARE(back.percentAfter, 55);
    QCOMPARE(back.freedMB(), quint64(400));
    QCOMPARE(back.cacheFreedMB(), 200);
    QCOMPARE(back.costMs, 2200);
    QCOMPARE(back.strength, QStringLiteral("full"));
    QCOMPARE(back.steps.size(), 1);
    QVERIFY(back.steps.at(0).ok);
    QVERIFY(back.ok());
}

QTEST_GUILESS_MAIN(TestBoost)
#include "tst_boost.moc"
