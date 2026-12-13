#pragma once

#include <QString>

namespace convert {

class OutputNaming {
public:
    // 输出放在原文件旁边；重名自动加 (1)，永不覆盖输入文件。
    static QString outputPath(const QString& inputPath, const QString& targetFormat,
                              const QString& outputDir = QString());
    static QString uniquePath(const QString& path);
    static QString temporaryPath(const QString& finalPath);
    static QString targetExtension(const QString& targetFormat);
};

} // namespace convert
