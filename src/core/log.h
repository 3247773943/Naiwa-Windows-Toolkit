#pragma once

#include <QString>

namespace applog {

void init();
void info(const QString& message);
void warn(const QString& message);
void error(const QString& message);
QString filePath();

} // namespace applog

// 备忘：W3 的清理模块从旧加速球原样迁入，先保留旧 logger 调用形式，内部转到 applog。
namespace logger {
inline void info(const QString& tag, const QString& message) {
    applog::info(QStringLiteral("[") + tag + QStringLiteral("] ") + message);
}
inline void warn(const QString& tag, const QString& message) {
    applog::warn(QStringLiteral("[") + tag + QStringLiteral("] ") + message);
}
inline void error(const QString& tag, const QString& message) {
    applog::error(QStringLiteral("[") + tag + QStringLiteral("] ") + message);
}
} // namespace logger
