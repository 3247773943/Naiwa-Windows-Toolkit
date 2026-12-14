#pragma once

#include "services/convert/conversion_types.h"

#include <QString>
#include <QVector>

namespace convert {

// 备忘：预设只描述参数，不碰界面；界面选完预设后把值写进现有控件。
struct Preset {
    QString id;
    QString label;
    int quality = 85;
    int maxDimension = 0;
    int dpi = 150;
    int videoCrf = 23;
    int videoMaxHeight = 0;
    bool stripMetadata = false;
    bool qpdfPreferred = false;
    qint64 videoTargetBytes = 0;
};

QVector<Preset> presetsFor(Category category);
Preset presetById(Category category, const QString& id);
QString defaultPresetId(Category category);

} // namespace convert
