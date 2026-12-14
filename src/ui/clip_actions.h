#pragma once

#include <QString>

struct ClipItem;
class ClipListener;
class QWidget;

namespace clip_actions {

// 备忘：完整剪贴板页和小剪切板共用这一份复制逻辑，敏感确认与来源标记不会两处走偏。
bool copyToClipboard(const ClipItem& item, ClipListener* listener, QWidget* parent,
                     QString* message = nullptr);

// 纯文本：只取文字部分，不保留格式。
bool copyPlainText(const ClipItem& item, ClipListener* listener, QWidget* parent,
                    QString* message = nullptr);

// 复制后把焦点还给 targetWindow，再补一次 Ctrl+V；pasted 为 false 表示只复制成功。
bool pastePlainText(const ClipItem& item, ClipListener* listener, QWidget* parent,
                     quintptr targetWindow, bool* pasted, QString* message = nullptr);

}  // namespace clip_actions
