// 备忘：动画素材按 meta.json 读，帧号自己算，不累加计时器。
// 提醒（数据结构）：AnimMeta 的 canvasAspect 决定窗口宽度，改素材要同步；FrameCache 只留 8 帧，1100+ 张全解压内存会爆。
#pragma once

#include <QHash>
#include <QList>
#include <QPixmap>
#include <QString>

namespace naiva {

// 动画素材：resources/skin_naiva/anim/<clip>/frames/*.webp + audio.wav + meta.json
struct AnimMeta {
    bool valid = false;
    QString name;
    qreal fps = 20.0;
    int frameCount = 0;
    int width = 0;
    int height = 0;
    qreal canvasAspect = 0.6;
    QString audio;
    QString frameExt = QStringLiteral("webp");
};

AnimMeta loadMeta(const QString& name);
bool hasClip(const QString& name);
QString clipDir(const QString& name);
QString framePath(const QString& name, int index);
int frameIndex(const AnimMeta& meta, qint64 elapsedMs);

// 按帧号解码 + 小型 LRU 缓存（不一次性解码 1100+ 帧）
class FrameCache {
public:
    QPixmap pixmap(const QString& name, int index, int targetH);
    void clear();

private:
    static constexpr int kMax = 8;
    QHash<QString, QPixmap> m_cache;
    QList<QString> m_order;
};

}  // namespace naiva
