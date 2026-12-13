#pragma once

#include <QString>

namespace convert {

class OutputNaming {
public:
    // 输出放在原文件旁边；重名自动加 (1)，永不覆盖输入文件。
    // templateText 支持 {name} {target} {date} {index}，空串等于 {name}。
    static QString outputPath(const QString& inputPath, const QString& targetFormat,
                              const QString& outputDir = QString(),
                              const QString& templateText = QString(),
                              int index = 0, int total = 0);
    static QString outputPathForBase(const QString& baseName, const QString& targetFormat,
                                     const QString& outputDir = QString(),
                                     const QString& templateText = QString(),
                                     int index = 0, int total = 0);
    static QString outputName(const QString& templateText, const QString& baseName,
                              const QString& targetFormat, int index = 0, int total = 0);
    static QString uniquePath(const QString& path);
    static QString temporaryPath(const QString& finalPath);
    static QString targetExtension(const QString& targetFormat);
};

} // namespace convert
