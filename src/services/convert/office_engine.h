#pragma once

#include "services/convert/conversion_types.h"

#include <QString>
#include <QStringList>

namespace convert {

class OfficeEngine {
public:
    static bool available();
    static bool comAvailable();
    static QString engineName();
    static ConversionResult toPdf(const QString& inputPath, const QString& outputPdf);
    static ConversionResult toImages(const QString& inputPath, const QString& outputDir, const QString& format,
                                     int dpi, QStringList* outputs);
    static QStringList supportedExtensions();
};

} // namespace convert
