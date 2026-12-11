#pragma once

#include <QString>

namespace logger {

void setup(const QString& level = QStringLiteral("INFO"));
void info(const QString& tag, const QString& message);
void warn(const QString& tag, const QString& message);
void error(const QString& tag, const QString& message);
QString logFilePath();

}
