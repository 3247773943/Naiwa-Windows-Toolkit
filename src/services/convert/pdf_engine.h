#pragma once

#include "services/convert/conversion_types.h"

#include <QStringList>

namespace convert {

class PdfEngine {
public:
    static bool available();
    static ConversionResult imagesToPdf(const ConversionJob& job);
    static ConversionResult textToPdf(const QString& inputPath, const QString& outputPdf);
    static ConversionResult mergePdfs(const QStringList& pdfPaths, const QString& outputPdf);
    static ConversionResult mergeToPdf(const ConversionJob& job);
    static bool qpdfAvailable();
};

} // namespace convert
