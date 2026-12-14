#include "ui/clip_actions.h"

#include "core/clip_store.h"
#include "services/clip_listener.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QEventLoop>
#include <QGuiApplication>
#include <QImage>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QUrl>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace clip_actions {

namespace {

bool confirmSensitive(QWidget* parent) {
    QMessageBox box(QMessageBox::Question, QStringLiteral("确认复制敏感内容"),
                    QStringLiteral("这条内容被标记为敏感（可能是密码、身份证或卡号），确认要复制到剪贴板吗？"),
                    QMessageBox::NoButton, parent);
    QPushButton* ok = box.addButton(QStringLiteral("仍要复制"), QMessageBox::AcceptRole);
    box.addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
    box.exec();
    return box.clickedButton() == ok;
}

}  // namespace

bool copyToClipboard(const ClipItem& item, ClipListener* listener, QWidget* parent, QString* message) {
    const auto fail = [message](const QString& text) {
        if (message != nullptr) {
            *message = text;
        }
        return false;
    };

    if (item.id == 0) {
        return fail(QStringLiteral("没有选中内容。"));
    }
    if (item.sensitive && !confirmSensitive(parent)) {
        return fail(QStringLiteral("已取消复制。"));
    }

    QClipboard* clipboard = QGuiApplication::clipboard();
    if (item.isImage()) {
        const QImage image(item.imagePath);
        if (image.isNull()) {
            return fail(QStringLiteral("图片文件已经找不到了。"));
        }
        clipboard->setImage(image);
    } else if (item.isFiles()) {
        QList<QUrl> urls;
        for (const QString& path : item.files()) {
            urls << QUrl::fromLocalFile(path);
        }
        if (urls.isEmpty()) {
            return fail(QStringLiteral("文件路径已经找不到了。"));
        }
        auto* mime = new QMimeData();
        mime->setUrls(urls);
        clipboard->setMimeData(mime);
    } else {
        if (item.content.isEmpty()) {
            return fail(QStringLiteral("这条内容为空。"));
        }
        clipboard->setText(item.content);
        if (listener != nullptr) {
            listener->markSelfWrite(item.content);
        }
    }

    if (message != nullptr) {
        *message = QStringLiteral("已复制到剪贴板。");
    }
    return true;
}

bool copyPlainText(const ClipItem& item, ClipListener* listener, QWidget* parent, QString* message)
{
    const auto fail = [message](const QString& text) {
        if (message != nullptr) {
            *message = text;
        }
        return false;
    };
    if (item.id == 0) {
        return fail(QStringLiteral("没有选中内容。"));
    }
    if (item.isImage() || item.isFiles()) {
        return fail(QStringLiteral("只有文字能按纯文本复制。"));
    }
    if (item.content.isEmpty()) {
        return fail(QStringLiteral("这条内容为空。"));
    }
    if (item.sensitive && !confirmSensitive(parent)) {
        return fail(QStringLiteral("已取消复制。"));
    }
    QGuiApplication::clipboard()->setText(item.content);
    if (listener != nullptr) {
        listener->markSelfWrite(item.content);
    }
    if (message != nullptr) {
        *message = QStringLiteral("已复制纯文本。");
    }
    return true;
}

bool pastePlainText(const ClipItem& item, ClipListener* listener, QWidget* parent,
                    quintptr targetWindow, bool* pasted, QString* message)
{
    if (pasted != nullptr) {
        *pasted = false;
    }
    if (!copyPlainText(item, listener, parent, message)) {
        return false;
    }
#ifdef Q_OS_WIN
    if (parent != nullptr) {
        parent->hide();
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    }
    HWND target = reinterpret_cast<HWND>(targetWindow);
    bool safe = target != nullptr && IsWindow(target);
    if (safe) {
        DWORD pid = 0;
        GetWindowThreadProcessId(target, &pid);
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (process == nullptr) {
            safe = false;
        } else {
            HANDLE token = nullptr;
            TOKEN_ELEVATION elevation{};
            DWORD size = 0;
            if (!OpenProcessToken(process, TOKEN_QUERY, &token)) {
                safe = false;
            } else {
                if (GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size)) {
                    safe = elevation.TokenIsElevated == 0;
                } else {
                    safe = false;
                }
                CloseHandle(token);
            }
            CloseHandle(process);
        }
    }
    if (safe && SetForegroundWindow(target)) {
        // 让目标窗口先拿到焦点，再补 Ctrl+V；提权窗口不碰。
        Sleep(80);
        if (GetForegroundWindow() == target) {
            INPUT keys[4] = {};
            keys[0].type = INPUT_KEYBOARD;
            keys[0].ki.wVk = VK_CONTROL;
            keys[1].type = INPUT_KEYBOARD;
            keys[1].ki.wVk = 'V';
            keys[2].type = INPUT_KEYBOARD;
            keys[2].ki.wVk = 'V';
            keys[2].ki.dwFlags = KEYEVENTF_KEYUP;
            keys[3].type = INPUT_KEYBOARD;
            keys[3].ki.wVk = VK_CONTROL;
            keys[3].ki.dwFlags = KEYEVENTF_KEYUP;
            if (SendInput(4, keys, sizeof(INPUT)) == 4) {
                if (pasted != nullptr) {
                    *pasted = true;
                }
                if (message != nullptr) {
                    *message = QStringLiteral("已粘贴为纯文本。");
                }
                return true;
            }
        }
    }
#else
    Q_UNUSED(targetWindow);
#endif
    if (message != nullptr) {
        *message = QStringLiteral("已复制纯文本，请手动粘贴。");
    }
    return true;
}

}  // namespace clip_actions
