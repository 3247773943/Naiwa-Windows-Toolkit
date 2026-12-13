#pragma once

#include <QString>

struct ClipItem;
class ClipListener;
class QWidget;

namespace clip_actions {

// 备忘：完整剪贴板页和小剪切板共用这一份复制逻辑，敏感确认与来源标记不会两处走偏。
bool copyToClipboard(const ClipItem& item, ClipListener* listener, QWidget* parent,
                     QString* message = nullptr);

}  // namespace clip_actions
