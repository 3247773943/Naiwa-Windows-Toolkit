#pragma once

#include "services/convert/conversion_types.h"

#include <QString>
#include <QStringList>

namespace convert {

class ArchiveEngine {
public:
    static bool available();
    static QString engineName();
    static bool supportsInput(const QString& path);
    static bool listEntries(const QString& archivePath, QStringList* entries, QString* error = nullptr);
    static bool extractTo(const QString& archivePath, const QString& targetDir, QString* error = nullptr);
    static ConversionResult extract(const ConversionJob& job);
    static ConversionResult createFromDirectory(const QString& directory, const QString& target,
                                                const QString& outputPath);
    static ConversionResult createFromFiles(const QStringList& files, const QString& target,
                                            const QString& outputPath);
};

} // namespace convert
