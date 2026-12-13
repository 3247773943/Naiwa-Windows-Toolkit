#pragma once

#include <QString>

namespace send_to {

// Windows 资源管理器「发送到」里的奶娃转换快捷方式。
QString shortcutPath();
bool installed();
bool create(QString* error);
bool remove(QString* error);

} // namespace send_to
