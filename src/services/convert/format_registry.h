#pragma once

#include "services/convert/conversion_types.h"

#include <QStringList>

namespace convert {

class FormatRegistry {
public:
    static Category categoryForPath(const QString& path);
    static Category detectCategory(const QString& path);
    static QStringList supportedTargets(Category category);
    static QStringList targetsForPath(const QString& path);
    static QString defaultTargetForPath(const QString& path);
    static Operation operationForTarget(Category category, const QString& target);
    static QString defaultTarget(Category category);
    static QString targetLabel(const QString& target);
    static QString extensionForTarget(const QString& target);
    static QString openFilter();
    static bool isImageTarget(const QString& target);
    static bool isFrameTarget(const QString& target);
    static bool isArchiveTarget(const QString& target);
    static QString outputExtension(const QString& target);
    static Operation defaultOperation(Category category);
};

} // namespace convert
