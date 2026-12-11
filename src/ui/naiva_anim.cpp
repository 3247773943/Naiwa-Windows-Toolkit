// 备忘：webp 解码靠 QImageReader，没人手写解码。
// 提醒（Qt）：qtimageformats 没装的话 webp 一张都读不出来，画面是全白的，别以为是素材坏了。
#include "ui/naiva_anim.h"

#include "core/log.h"
#include "core/paths.h"

#include <QFile>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtMath>

namespace naiva {
namespace {
constexpr int kMaxCache = 8;

QString keyOf(const QString& name, int index, int h) {
    return name + QLatin1Char('|') + QString::number(index) + QLatin1Char('|') + QString::number(h);
}
}  // namespace

QString clipDir(const QString& name) {
    return paths::resourceFile(QStringLiteral("skin_naiva/anim/") + name);
}

QString framePath(const QString& name, int index) {
    const AnimMeta meta = loadMeta(name);
    const QString ext = meta.valid && !meta.frameExt.isEmpty() ? meta.frameExt : QStringLiteral("webp");
    return clipDir(name) + QStringLiteral("/frames/") +
           QString::asprintf("%05d.", index + 1) + ext;
}

AnimMeta loadMeta(const QString& name) {
    AnimMeta meta;
    meta.name = name;
    QFile f(clipDir(name) + QStringLiteral("/meta.json"));
    if (!f.open(QIODevice::ReadOnly)) {
        return meta;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) {
        logger::warn("skin_anim", QStringLiteral("动画 meta 解析失败：%1").arg(name));
        return meta;
    }
    const QJsonObject o = doc.object();
    meta.frameCount = o.value(QStringLiteral("frame_count")).toInt();
    if (meta.frameCount <= 0) {
        return meta;
    }
    meta.fps = o.value(QStringLiteral("fps")).toDouble(20.0);
    if (meta.fps <= 0.0) {
        meta.fps = 20.0;
    }
    meta.width = o.value(QStringLiteral("width")).toInt();
    meta.height = o.value(QStringLiteral("height")).toInt();
    const double aspect = o.value(QStringLiteral("canvas_aspect")).toDouble(0.6);
    meta.canvasAspect = aspect > 0.05 ? aspect : 0.6;
    meta.audio = o.value(QStringLiteral("audio")).toString();
    const QString ext = o.value(QStringLiteral("frame_ext")).toString();
    if (!ext.isEmpty()) {
        meta.frameExt = ext;
    }
    meta.valid = true;
    return meta;
}

bool hasClip(const QString& name) { return loadMeta(name).valid; }

int frameIndex(const AnimMeta& meta, qint64 elapsedMs) {
    if (!meta.valid || meta.frameCount <= 0) {
        return 0;
    }
    const double fps = meta.fps > 0.0 ? meta.fps : 20.0;
    const qint64 raw = qint64(qMax<qint64>(0, elapsedMs) * fps / 1000.0);
    return int(qMin<qint64>(raw, meta.frameCount - 1));
}

QPixmap FrameCache::pixmap(const QString& name, int index, int targetH) {
    const int h = qMax(16, targetH);
    const QString key = keyOf(name, index, h);
    auto it = m_cache.find(key);
    if (it != m_cache.end()) {
        m_order.removeAll(key);
        m_order.append(key);
        return it.value();
    }
    const QString path = framePath(name, index);
    QPixmap raw(path);
    if (raw.isNull()) {
        QImageReader reader(path);
        const QImage img = reader.read();
        if (!img.isNull()) {
            raw = QPixmap::fromImage(img);
        }
    }
    if (raw.isNull()) {
        logger::warn("skin_anim", QStringLiteral("动画帧解码失败：%1").arg(path));
        return {};
    }
    const QPixmap scaled = raw.scaledToHeight(h, Qt::SmoothTransformation);
    m_cache.insert(key, scaled);
    m_order.append(key);
    while (m_order.size() > kMaxCache) {
        m_cache.remove(m_order.takeFirst());
    }
    return scaled;
}

void FrameCache::clear() {
    m_cache.clear();
    m_order.clear();
}

}  // namespace naiva
