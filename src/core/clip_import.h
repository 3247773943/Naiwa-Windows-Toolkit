// 备忘：旧加速球的剪贴板库可能散在三处，按候选库逐个合并，重复内容只保留一条。
#pragma once

#include <QString>
#include <QStringList>

class Config;
class ClipStore;

namespace clip_import {

struct Result {
    bool ok = true;
    bool skipped = false;
    int imported = 0;
    int duplicates = 0;
    QString message;
};

QString legacyDbPath();
QStringList legacyDbCandidates();

// force=true 时忽略 clipboard.legacy_import_version 标记，供自检重复导入用。
Result importLegacy(Config* config, ClipStore* store, const QString& legacyPath = QString(), bool force = false);

} // namespace clip_import
