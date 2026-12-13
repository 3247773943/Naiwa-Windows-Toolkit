#include "services/projector/projector_media_keys.h"

#include "services/projector/adb_client.h"
#include "services/projector/window_host.h"

#include <QSize>
#include <QtConcurrent>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {

#ifdef Q_OS_WIN
projector::ProjectorMediaKeys* g_instance = nullptr;
#endif

}  // namespace

namespace projector {

ProjectorMediaKeys::ProjectorMediaKeys(QObject* parent)
    : QObject(parent) {
    m_pool.setMaxThreadCount(1);
}

ProjectorMediaKeys::~ProjectorMediaKeys() {
    stop();
}

bool ProjectorMediaKeys::active() const {
#ifdef Q_OS_WIN
    return m_hook != nullptr;
#else
    return false;
#endif
}

bool ProjectorMediaKeys::start(const QString& serial, quintptr targetWindow, QString* error) {
    stop();
    m_serial = serial;
    m_target = targetWindow;
    m_down.clear();
    m_rightHeld = false;
    if (m_serial.isEmpty()) {
        if (error) *error = QStringLiteral("还没有选择投屏设备。");
        return false;
    }
#ifdef Q_OS_WIN
    g_instance = this;
    m_hook = SetWindowsHookExW(WH_KEYBOARD_LL, hookProc, GetModuleHandleW(nullptr), 0);
    if (m_hook == nullptr) {
        g_instance = nullptr;
        if (error) *error = QStringLiteral("方向键控制启动失败（错误码 %1）。").arg(GetLastError());
        return false;
    }
    return true;
#else
    Q_UNUSED(targetWindow)
    if (error) *error = QStringLiteral("当前系统不支持方向键控制。");
    return false;
#endif
}

void ProjectorMediaKeys::setTarget(quintptr targetWindow) {
    m_target = targetWindow;
}

void ProjectorMediaKeys::stop() {
#ifdef Q_OS_WIN
    if (m_hook != nullptr) {
        UnhookWindowsHookEx(static_cast<HHOOK>(m_hook));
        m_hook = nullptr;
    }
    if (g_instance == this) g_instance = nullptr;
    if (m_rightHeld && !m_serial.isEmpty()) {
        const QString serial = m_serial;
        QtConcurrent::run(&m_pool, [serial] {
            const QSize size = AdbClient::screenSize(serial);
            AdbClient::touchUp(serial, size.width() / 2, size.height() * 2 / 5);
        });
        m_rightHeld = false;
    }
#endif
    m_serial.clear();
    m_target = 0;
    m_down.clear();
}

void ProjectorMediaKeys::handleDown(int vk) {
    if (m_down.contains(vk)) return;
    m_down.insert(vk);
    const QString serial = m_serial;
    if (serial.isEmpty()) return;
    if (vk == VK_LEFT) {
        QtConcurrent::run(&m_pool, [serial] {
            const QSize size = AdbClient::screenSize(serial);
            AdbClient::doubleTap(serial, size.width() / 2, size.height() * 2 / 5);
        });
    } else if (vk == VK_RIGHT) {
        m_rightHeld = true;
        QtConcurrent::run(&m_pool, [serial] {
            const QSize size = AdbClient::screenSize(serial);
            AdbClient::touchDown(serial, size.width() / 2, size.height() * 2 / 5);
        });
    } else if (vk == VK_UP) {
        QtConcurrent::run(&m_pool, [serial] { AdbClient::keyEvent(serial, 24); });
    } else if (vk == VK_DOWN) {
        QtConcurrent::run(&m_pool, [serial] { AdbClient::keyEvent(serial, 25); });
    }
}

void ProjectorMediaKeys::handleUp(int vk) {
    m_down.remove(vk);
    if (vk != VK_RIGHT || !m_rightHeld || m_serial.isEmpty()) return;
    const QString serial = m_serial;
    m_rightHeld = false;
    QtConcurrent::run(&m_pool, [serial] {
        const QSize size = AdbClient::screenSize(serial);
        AdbClient::touchUp(serial, size.width() / 2, size.height() * 2 / 5);
    });
}

LRESULT CALLBACK ProjectorMediaKeys::hookProc(int code, WPARAM wParam, LPARAM lParam) {
#ifdef Q_OS_WIN
    if (code == HC_ACTION && g_instance != nullptr) {
        const auto* keyboard = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
        const int vk = static_cast<int>(keyboard->vkCode);
        if ((vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN) &&
            (keyboard->flags & LLKHF_INJECTED) == 0) {
            if (WindowHost::isForegroundTarget(g_instance->m_target)) {
                if (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN) {
                    g_instance->handleDown(vk);
                    return 1;
                }
                if (wParam == WM_KEYUP || wParam == WM_SYSKEYUP) {
                    g_instance->handleUp(vk);
                    return 1;
                }
            }
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
#else
    Q_UNUSED(code)
    Q_UNUSED(wParam)
    Q_UNUSED(lParam)
    return 0;
#endif
}

}  // namespace projector
