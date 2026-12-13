#pragma once

#include <QString>
#include <QStringList>

namespace convert {

class PdfRender {
public:
    static bool available();
    static int pageCount(const QString& pdfPath, QString* error = nullptr);
    static bool renderPages(const QString& pdfPath, const QString& outputDir, const QString& imageFormat,
                            int dpi, int maxPages, QStringList* outputs, QString* error = nullptr);
};

} // namespace convert
