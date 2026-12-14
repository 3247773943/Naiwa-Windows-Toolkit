#include "core/window_effects.h"

#include <QOperatingSystemVersion>
#include <QWidget>

#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")
#endif

namespace window_effects {

bool supported() {
#ifdef Q_OS_WIN
    const QOperatingSystemVersion version = QOperatingSystemVersion::current();
    return version.type() == QOperatingSystemVersion::Windows && version.majorVersion() == 10
        && version.minorVersion() == 0 && version.microVersion() >= 22000;
#else
    return false;
#endif
}

void apply(QWidget* window, bool mica, bool dark) {
#ifdef Q_OS_WIN
    if (window == nullptr || !supported()) return;
    HWND hwnd = reinterpret_cast<HWND>(window->winId());
    const BOOL useDark = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20, &useDark, sizeof(useDark));
    const int corner = 2;
    DwmSetWindowAttribute(hwnd, 33, &corner, sizeof(corner));
    const int backdrop = mica ? 2 : 1;
    DwmSetWindowAttribute(hwnd, 38, &backdrop, sizeof(backdrop));
#else
    Q_UNUSED(window);
    Q_UNUSED(mica);
    Q_UNUSED(dark);
#endif
}

} // namespace window_effects
