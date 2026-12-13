#include "services/projector/window_host.h"

#include "core/projector_paths.h"

#include <QHash>
#include <QImage>
#include <QPixmap>
#include <QWidget>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace projector {

namespace {

#ifdef Q_OS_WIN
struct SavedWindow {
    LONG_PTR style = 0;
    LONG_PTR exStyle = 0;
    QRect rect;
};

QHash<quintptr, SavedWindow> g_saved;

QString windowTitle(HWND hwnd) {
    wchar_t buffer[512] = {};
    const int length = GetWindowTextW(hwnd, buffer, 511);
    return QString::fromWCharArray(buffer, length);
}

QString className(HWND hwnd) {
    wchar_t buffer[256] = {};
    const int length = GetClassNameW(hwnd, buffer, 255);
    return QString::fromWCharArray(buffer, length);
}

struct FindContext {
    DWORD pid = 0;
    HWND found = nullptr;
    bool anyOwned = false;
};

BOOL CALLBACK enumProc(HWND hwnd, LPARAM lParam) {
    auto* context = reinterpret_cast<FindContext*>(lParam);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != context->pid) return TRUE;
    context->anyOwned = true;
    if (!IsWindowVisible(hwnd)) return TRUE;
    const QString title = windowTitle(hwnd);
    const QString cls = className(hwnd);
    if (title.contains(QStringLiteral("奶娃投屏")) ||
        cls.contains(QStringLiteral("SDL"), Qt::CaseInsensitive)) {
        context->found = hwnd;
        return FALSE;
    }
    return TRUE;
}
#endif

}  // namespace

quintptr WindowHost::findWindow(qint64 pid, int timeoutMs, QString* error) {
#ifdef Q_OS_WIN
    const ULONGLONG deadline = GetTickCount64() + static_cast<ULONGLONG>(qMax(0, timeoutMs));
    bool anyOwned = false;
    do {
        FindContext context;
        context.pid = static_cast<DWORD>(pid);
        EnumWindows(enumProc, reinterpret_cast<LPARAM>(&context));
        anyOwned = anyOwned || context.anyOwned;
        if (context.found != nullptr) return reinterpret_cast<quintptr>(context.found);
        if (timeoutMs > 0) Sleep(120);
    } while (GetTickCount64() < deadline);
    if (error) {
        *error = anyOwned
            ? QStringLiteral("投屏进程已启动，但没找到投屏窗口。请点「独立窗口」重试，或查看日志。")
            : QStringLiteral("投屏进程没有创建窗口。请检查手机连接后重试。");
    }
#else
    Q_UNUSED(pid)
    Q_UNUSED(timeoutMs)
    if (error) *error = QStringLiteral("当前系统不支持嵌入投屏窗口。");
#endif
    return 0;
}

void WindowHost::setIcon(quintptr hwndValue, const QPixmap& pixmap) {
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(hwndValue);
    if (!IsWindow(hwnd) || pixmap.isNull()) return;
    // 图标句柄要跟窗口同寿命，进程退出前不销毁；只创建一次。
    static HICON bigIcon = nullptr;
    static HICON smallIcon = nullptr;
    if (bigIcon == nullptr) bigIcon = pixmap.toImage().toHICON();
    if (smallIcon == nullptr) {
        smallIcon = pixmap.scaled(32, 32, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                        .toImage().toHICON();
    }
    SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(bigIcon));
    SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIcon));
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
#else
    Q_UNUSED(hwndValue)
    Q_UNUSED(pixmap)
#endif
}

bool WindowHost::embed(quintptr hwndValue, WId container, int width, int height, QString* error) {
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(hwndValue);
    if (!IsWindow(hwnd)) {
        if (error) *error = QStringLiteral("投屏窗口已经关闭。");
        return false;
    }
    if (!g_saved.contains(hwndValue)) {
        SavedWindow saved;
        saved.style = GetWindowLongPtrW(hwnd, GWL_STYLE);
        saved.exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        RECT rect = {};
        GetWindowRect(hwnd, &rect);
        saved.rect = QRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
        g_saved.insert(hwndValue, saved);
    }
    const LONG_PTR style = (g_saved.value(hwndValue).style &
                            ~(WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX |
                              WS_MAXIMIZEBOX | WS_SYSMENU | WS_BORDER | WS_DLGFRAME)) |
                           WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN;
    SetWindowLongPtrW(hwnd, GWL_STYLE, style);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE,
                      g_saved.value(hwndValue).exStyle & ~(WS_EX_APPWINDOW | WS_EX_WINDOWEDGE));
    // SetParent 成功时可能返回 NULL（原来的父窗口是桌面），不能只看返回值。
    SetLastError(ERROR_SUCCESS);
    SetParent(hwnd, reinterpret_cast<HWND>(container));
    if (GetLastError() != ERROR_SUCCESS) {
        if (error) *error = QStringLiteral("把投屏窗口放进页面失败（错误码 %1）。").arg(GetLastError());
        return false;
    }
    SetWindowPos(hwnd, HWND_TOP, 0, 0, qMax(1, width), qMax(1, height),
                 SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    ShowWindow(hwnd, SW_SHOW);
    projector_paths::appendLog(QStringLiteral("投屏窗口已嵌入页面 %1x%2").arg(width).arg(height));
    return true;
#else
    Q_UNUSED(hwndValue)
    Q_UNUSED(container)
    Q_UNUSED(width)
    Q_UNUSED(height)
    if (error) *error = QStringLiteral("当前系统不支持嵌入投屏窗口。");
    return false;
#endif
}

bool WindowHost::detach(quintptr hwndValue, const QRect& target, QString* error) {
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(hwndValue);
    if (!IsWindow(hwnd)) {
        if (error) *error = QStringLiteral("投屏窗口已经关闭。");
        return false;
    }
    const SavedWindow saved = g_saved.value(hwndValue);
    SetParent(hwnd, nullptr);
    const LONG_PTR style = saved.style != 0
        ? saved.style
        : (WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX);
    SetWindowLongPtrW(hwnd, GWL_STYLE, style | WS_VISIBLE);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, saved.exStyle);
    SetWindowPos(hwnd, HWND_TOP, target.x(), target.y(), qMax(320, target.width()), qMax(240, target.height()),
                 SWP_SHOWWINDOW | SWP_FRAMECHANGED);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    g_saved.remove(hwndValue);
    projector_paths::appendLog(QStringLiteral("投屏窗口已切到独立窗口 %1,%2 %3x%4")
                                   .arg(target.x()).arg(target.y()).arg(target.width()).arg(target.height()));
    return true;
#else
    Q_UNUSED(hwndValue)
    Q_UNUSED(target)
    if (error) *error = QStringLiteral("当前系统不支持独立投屏窗口。");
    return false;
#endif
}

bool WindowHost::resize(quintptr hwndValue, int width, int height) {
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(hwndValue);
    if (!IsWindow(hwnd)) return false;
    return SetWindowPos(hwnd, nullptr, 0, 0, qMax(1, width), qMax(1, height),
                        SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
#else
    Q_UNUSED(hwndValue)
    Q_UNUSED(width)
    Q_UNUSED(height)
    return false;
#endif
}

QRect WindowHost::rect(quintptr hwndValue) {
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(hwndValue);
    RECT rect = {};
    if (!IsWindow(hwnd) || !GetWindowRect(hwnd, &rect)) return QRect();
    return QRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
#else
    Q_UNUSED(hwndValue)
    return QRect();
#endif
}

QRect WindowHost::clientRect(quintptr hwndValue) {
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(hwndValue);
    RECT rect = {};
    POINT origin = {0, 0};
    if (!IsWindow(hwnd) || !GetClientRect(hwnd, &rect) || !ClientToScreen(hwnd, &origin)) {
        return QRect();
    }
    return QRect(origin.x, origin.y, rect.right - rect.left, rect.bottom - rect.top);
#else
    Q_UNUSED(hwndValue)
    return QRect();
#endif
}

bool WindowHost::valid(quintptr hwndValue) {
#ifdef Q_OS_WIN
    return IsWindow(reinterpret_cast<HWND>(hwndValue)) != FALSE;
#else
    Q_UNUSED(hwndValue)
    return false;
#endif
}

bool WindowHost::isForegroundTarget(quintptr hwndValue) {
#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(hwndValue);
    HWND foreground = GetForegroundWindow();
    if (!IsWindow(hwnd) || foreground == nullptr) return false;
    return foreground == hwnd || IsChild(hwnd, foreground) != FALSE;
#else
    Q_UNUSED(hwndValue)
    return false;
#endif
}

}  // namespace projector
