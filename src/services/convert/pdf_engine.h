#pragma once

#include "services/convert/conversion_types.h"

#include <QStringList>
#include <QVector>

namespace convert {

class PdfEngine {
public:
    static bool available();
    static ConversionResult imagesToPdf(const ConversionJob& job);
    static ConversionResult textToPdf(const QString& inputPath, const QString& outputPdf);
    static ConversionResult mergePdfs(const QStringList& pdfPaths, const QString& outputPdf);
    static ConversionResult mergeToPdf(const ConversionJob& job);
    static ConversionResult splitPdf(const ConversionJob& job, const QVector<int>& pages, bool oneFile);
    // 页码范围：1 开始，支持 1-3,5；空串表示全部页。warning 用于 5-3 这类反向区间的提示。
    static bool parsePageRanges(const QString& text, int pageCount, QVector<int>* pages,
                                QString* error, QString* warning = nullptr);
    static bool qpdfAvailable();
};

} // namespace convert
