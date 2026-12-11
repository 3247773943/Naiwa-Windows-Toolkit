#include <QtTest>

#include "core/ball_geometry.h"

class TestBall : public QObject {
    Q_OBJECT

private slots:
    void clampInside();
    void clampOutside();
    void clampTinySize();
    void flushEdges();
    void flushClampsNearCorners();
};

void TestBall::clampInside() {
    const QRect area(0, 0, 1920, 1040);
    QCOMPARE(ball_geometry::clampPosition(QPoint(100, 100), QSize(88, 88), area), QPoint(100, 100));
    QCOMPARE(ball_geometry::clampPosition(QPoint(1832, 952), QSize(88, 88), area), QPoint(1832, 952));
}

void TestBall::clampOutside() {
    const QRect area(0, 0, 1920, 1040);
    QCOMPARE(ball_geometry::clampPosition(QPoint(-20, -30), QSize(88, 88), area), QPoint(0, 0));
    QCOMPARE(ball_geometry::clampPosition(QPoint(5000, 5000), QSize(88, 88), area), QPoint(1832, 952));
}

void TestBall::clampTinySize() {
    const QRect area(10, 20, 300, 200);
    QCOMPARE(ball_geometry::clampPosition(QPoint(999, 999), QSize(0, 0), area), QPoint(309, 219));
    QCOMPARE(ball_geometry::clampPosition(QPoint(-999, -999), QSize(0, 0), area), QPoint(10, 20));
}

void TestBall::flushEdges() {
    const QRect area(0, 0, 1920, 1040);
    const QSize size(88, 88);
    QCOMPARE(ball_geometry::flushPosition(QPoint(500, 500), size, area, 1), QPoint(0, 456));
    QCOMPARE(ball_geometry::flushPosition(QPoint(500, 500), size, area, 2), QPoint(1832, 456));
    QCOMPARE(ball_geometry::flushPosition(QPoint(500, 500), size, area, 3), QPoint(456, 0));
    QCOMPARE(ball_geometry::flushPosition(QPoint(500, 500), size, area, 4), QPoint(456, 952));
    QCOMPARE(ball_geometry::flushPosition(QPoint(500, 500), size, area, 0), QPoint(456, 456));
}

void TestBall::flushClampsNearCorners() {
    const QRect area(0, 0, 1920, 1040);
    const QSize size(88, 88);
    QCOMPARE(ball_geometry::flushPosition(QPoint(500, 3), size, area, 1), QPoint(0, 0));
    QCOMPARE(ball_geometry::flushPosition(QPoint(500, 3), size, area, 2), QPoint(1832, 0));
    QCOMPARE(ball_geometry::flushPosition(QPoint(3, 500), size, area, 3), QPoint(0, 0));
    QCOMPARE(ball_geometry::flushPosition(QPoint(1919, 500), size, area, 4), QPoint(1832, 952));
}

QTEST_GUILESS_MAIN(TestBall)
#include "tst_ball.moc"
