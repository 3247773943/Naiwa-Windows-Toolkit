#include "core/clip_hotkey.h"

#include "core/log.h"

#include <QKeyCombination>
#include <QKeySequence>

#include <windows.h>

namespace {

constexpr int kHotkeyId = 0x4E41;

int virtualKeyFor(Qt::Key key) {
    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        return static_cast<int>(key);
    }
    if (key >= Qt::Key_0 && key <= Qt::Key_9) {
        return static_cast<int>(key);
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24) {
        return VK_F1 + (static_cast<int>(key) - static_cast<int>(Qt::Key_F1));
    }
    switch (key) {
    case Qt::Key_Space: return VK_SPACE;
    case Qt::Key_Tab: return VK_TAB;
    case Qt::Key_Return:
    case Qt::Key_Enter: return VK_RETURN;
    case Qt::Key_Escape: return VK_ESCAPE;
    case Qt::Key_Backspace: return VK_BACK;
    case Qt::Key_Insert: return VK_INSERT;
    case Qt::Key_Delete: return VK_DELETE;
    case Qt::Key_Home: return VK_HOME;
    case Qt::Key_End: return VK_END;
    case Qt::Key_PageUp: return VK_PRIOR;
    case Qt::Key_PageDown: return VK_NEXT;
    case Qt::Key_Left: return VK_LEFT;
    case Qt::Key_Right: return VK_RIGHT;
    case Qt::Key_Up: return VK_UP;
    case Qt::Key_Down: return VK_DOWN;
    case Qt::Key_Pause: return VK_PAUSE;
    case Qt::Key_Print: return VK_SNAPSHOT;
    case Qt::Key_ScrollLock: return VK_SCROLL;
    case Qt::Key_CapsLock: return VK_CAPITAL;
    case Qt::Key_NumLock: return VK_NUMLOCK;
    default: return 0;
    }
}

}  // namespace

ClipHotkey::ClipHotkey(QWidget* parent)
    : QWidget(parent) {
    setObjectName(QStringLiteral("ClipHotkey"));
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint);
    resize(1, 1);
    // 提醒（Qt）：这个窗口只用来收 WM_HOTKEY，不显示；提前建好原生句柄，切热键时不用再等窗口创建。
    winId();
}

ClipHotkey::~ClipHotkey() {
    unregisterHotkey();
}

void ClipHotkey::unregisterHotkey() {
    if (m_registered) {
        UnregisterHotKey(reinterpret_cast<HWND>(winId()), kHotkeyId);
        m_registered = false;
    }
}

bool ClipHotkey::configure(bool enabled, const QString& sequenceText, QString* error) {
    unregisterHotkey();
    m_sequenceText = sequenceText.trimmed();
    m_errorText.clear();
    const auto fail = [this, error](const QString& text) {
        m_errorText = text;
        if (error != nullptr) {
            *error = text;
        }
        return false;
    };

    if (!enabled) {
        return true;
    }
    if (m_sequenceText.isEmpty()) {
        return fail(QStringLiteral("还没有设置快捷键。"));
    }

    const QKeySequence sequence = QKeySequence::fromString(m_sequenceText, QKeySequence::PortableText);
    if (sequence.isEmpty()) {
        return fail(QStringLiteral("这个快捷键读不出来，换一个组合试试。"));
    }
    const QKeyCombination combination = sequence[0];
    const Qt::KeyboardModifiers modifiers = combination.keyboardModifiers();
    if ((modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier))
        == Qt::NoModifier) {
        return fail(QStringLiteral("快捷键至少要有 Ctrl、Alt、Shift 或 Win 中的一个修饰键。"));
    }
    const int virtualKey = virtualKeyFor(combination.key());
    if (virtualKey == 0) {
        return fail(QStringLiteral("这个按键暂不支持，试试字母、数字、F1–F24 或方向键。"));
    }

    UINT winModifiers = MOD_NOREPEAT;
    if (modifiers.testFlag(Qt::ControlModifier)) {
        winModifiers |= MOD_CONTROL;
    }
    if (modifiers.testFlag(Qt::AltModifier)) {
        winModifiers |= MOD_ALT;
    }
    if (modifiers.testFlag(Qt::ShiftModifier)) {
        winModifiers |= MOD_SHIFT;
    }
    if (modifiers.testFlag(Qt::MetaModifier)) {
        winModifiers |= MOD_WIN;
    }

    if (!RegisterHotKey(reinterpret_cast<HWND>(winId()), kHotkeyId, winModifiers, static_cast<UINT>(virtualKey))) {
        const QString message = QStringLiteral("快捷键被系统或其他程序占用了（错误码 %1），换一个组合试试。")
                                    .arg(static_cast<int>(GetLastError()));
        applog::warn(QStringLiteral("[clip-hotkey] 注册失败：%1").arg(message));
        return fail(message);
    }
    m_registered = true;
    applog::info(QStringLiteral("[clip-hotkey] 已注册 %1（hwnd=%2）")
                     .arg(m_sequenceText)
                     .arg(static_cast<quintptr>(winId())));
    return true;
}

bool ClipHotkey::triggerForTest() {
    return PostMessageW(reinterpret_cast<HWND>(winId()), WM_HOTKEY, static_cast<WPARAM>(kHotkeyId), 0) != FALSE;
}

bool ClipHotkey::nativeEvent(const QByteArray& eventType, void* message, qintptr* result) {
    Q_UNUSED(eventType)
    MSG* msg = static_cast<MSG*>(message);
    if (msg != nullptr && msg->message == WM_HOTKEY
        && static_cast<int>(msg->wParam) == kHotkeyId) {
        if (result != nullptr) {
            *result = 0;
        }
        applog::info(QStringLiteral("[clip-hotkey] 收到 WM_HOTKEY"));
        emit activated();
        return true;
    }
    return QWidget::nativeEvent(eventType, message, result);
}
