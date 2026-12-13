#pragma once

#include <QString>

namespace autostart {

bool isEnabled();
bool setEnabled(bool enabled, QString* error = nullptr);

} // namespace autostart
