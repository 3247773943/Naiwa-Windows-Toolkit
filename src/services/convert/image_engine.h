#pragma once

#include "services/convert/conversion_types.h"

#include <QString>

namespace convert {

class ImageEngine {
public:
    static bool supports(const QString& targetFormat);
    static ConversionResult convert(const ConversionJob& job);
};

} // namespace convert
