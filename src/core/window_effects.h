#pragma once

class QWidget;

namespace window_effects {
bool supported();
void apply(QWidget* window, bool mica, bool dark);
} // namespace window_effects
