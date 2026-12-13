#pragma once

#include <QString>
#include <QVector>

namespace cursor_theme {

inline constexpr auto VERSION = "1.0.0";
inline constexpr int kMinSize = 32;
inline constexpr int kMaxSize = 192;

struct Role {
    QString key;
    QString label;
    QString file;
};

const QVector<Role>& roles();
QString installDir();
QString backupFile();
bool install(QString* error = nullptr, int pixels = 0);
bool restore(QString* error = nullptr);
bool isInstalled();
QString currentArrowPath();
int size();
bool setSize(int pixels, QString* error = nullptr);

}  // namespace cursor_theme
