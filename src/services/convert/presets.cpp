#include "services/convert/presets.h"

namespace convert {

QVector<Preset> presetsFor(Category category) {
    switch (category) {
    case Category::Image:
        return {
            {QStringLiteral("original"), QStringLiteral("原图质量"), 95, 0, 150, 23, 0, false, false},
            {QStringLiteral("chat"), QStringLiteral("微信 / 聊天"), 80, 1600, 150, 23, 0, true, false},
            {QStringLiteral("web"), QStringLiteral("网页 / 邮件"), 85, 1920, 150, 23, 0, true, false},
            {QStringLiteral("small"), QStringLiteral("最小体积"), 60, 1280, 150, 23, 0, true, false},
        };
    case Category::Video:
        return {
            {QStringLiteral("original"), QStringLiteral("原画（保持分辨率）"), 85, 0, 150, 20, 0, false, false, 0},
            {QStringLiteral("1080p"), QStringLiteral("1080p"), 85, 0, 150, 23, 1920, false, false, 0},
            {QStringLiteral("720p"), QStringLiteral("720p"), 85, 0, 150, 26, 1280, false, false, 0},
            {QStringLiteral("video-100mb"), QStringLiteral("压到 100 MB"), 85, 0, 150, 23, 0, false, false, qint64(100) * 1024 * 1024},
        };
    case Category::Pdf:
        return {
            {QStringLiteral("lossless"), QStringLiteral("无损合并（需要 qpdf）"), 85, 0, 150, 23, 0, false, true},
            {QStringLiteral("clear"), QStringLiteral("清晰（150 DPI）"), 85, 0, 150, 23, 0, false, false},
            {QStringLiteral("small"), QStringLiteral("小体积（120 DPI）"), 85, 0, 120, 23, 0, false, false},
        };
    case Category::Document:
        return {
            {QStringLiteral("standard"), QStringLiteral("标准（150 DPI）"), 85, 0, 150, 23, 0, false, false},
            {QStringLiteral("high"), QStringLiteral("高清（300 DPI）"), 85, 0, 300, 23, 0, false, false},
        };
    default:
        return {};
    }
}

QString defaultPresetId(Category category) {
    switch (category) {
    case Category::Image:
    case Category::Video:
        return QStringLiteral("original");
    case Category::Pdf:
        return QStringLiteral("lossless");
    case Category::Document:
        return QStringLiteral("standard");
    default:
        return QString();
    }
}

Preset presetById(Category category, const QString& id) {
    const QVector<Preset> list = presetsFor(category);
    for (const Preset& preset : list) {
        if (preset.id == id) return preset;
    }
    const QString fallback = defaultPresetId(category);
    for (const Preset& preset : list) {
        if (preset.id == fallback) return preset;
    }
    if (!list.isEmpty()) return list.first();
    return Preset{};
}

} // namespace convert
