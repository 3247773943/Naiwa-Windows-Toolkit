// 备忘：奶娃的几何和物理都写成纯函数，方便自检和单测。
// 提醒（数据结构）：Sample 只是「毫秒 + 位置」，PhysicsResult 是「下一帧位置/速度/是否停下」，纯函数里不许碰窗口和配置。
#pragma once

#include <QColor>
#include <QHash>
#include <QPointF>
#include <QRect>
#include <QSize>
#include <QString>
#include <QVector>

#include <optional>

class QPainter;
class QPixmap;

namespace naiva {

// 素材高度（像素）：384 够 200% 缩放下 160px 逻辑尺寸清晰
constexpr int kSourceHeight = 384;
constexpr int kBubbleHeight = 30;          // 气泡区域高度（逻辑像素）
constexpr int kBubbleGap = 2;              // 气泡与头顶的间隙
constexpr qreal kThrowThreshold = 260.0;   // 松手速度低于这个值不抛
constexpr qint64 kSampleWindowMs = 120;    // 只保留最近 120ms 的鼠标采样
constexpr qint64 kSampleMaxAgeMs = 90;     // 最后一次采样必须比这更新，否则不抛
constexpr qreal kFacingThreshold = 60.0;   // 水平速度超过它才翻转朝向
constexpr qreal kMaxThrowSpeed = 4200.0;   // 抛出速度上限
constexpr qreal kFriction = 0.985;         // 每帧（16ms）速度衰减
constexpr qreal kBounce = 0.62;            // 撞边缘反弹系数
constexpr qreal kStopSpeed = 40.0;         // 低于这个速度停下
constexpr int kFpsMs = 16;

struct Sample {
    qint64 ms = 0;
    QPoint pos;
};

struct PhysicsResult {
    QPointF pos;
    QPointF vel;
    bool stopped = false;
};

QSize windowSize(int characterHeight, qreal maxAspect);
QRect characterRect(const QRect& win);
QRect bubbleRect(const QRect& win, int textWidth);
QColor levelFill(int percent);

QVector<Sample> pruneSamples(const QVector<Sample>& samples, qint64 now,
                             qint64 window = kSampleWindowMs);
QPointF velocityFromSamples(const QVector<Sample>& samples, qint64 now);
bool shouldThrowNow(const QVector<Sample>& samples, qint64 now,
                    qreal threshold = kThrowThreshold);
std::optional<bool> facingFromVelocity(qreal vx);
bool facingFromCursor(qreal cursorX, qreal centerX);
QPointF clampToBounds(const QPointF& pos, const QSize& size, const QRect& bounds);
PhysicsResult physicsStep(const QPointF& pos, const QPointF& vel, const QSize& size,
                          const QRect& bounds, qreal dt = kFpsMs / 1000.0);

// 三张图：站立 / 悬浮（各含左右朝向），按目标高度缩放并缓存
class Sprites {
public:
    bool load();
    bool ready() const { return m_ready; }
    QPixmap pixmap(const QString& key, int targetHeight);
    qreal maxAspect() const;

private:
    bool m_ready = false;
    qreal m_maxAspect = 0.5;
    QHash<QString, QPixmap> m_raw;
    QHash<QString, QPixmap> m_scaled;
};

void paint(QPainter& painter, const QRect& winRect, const QPixmap& sprite, int percent,
           bool showBubble);

}  // namespace naiva
