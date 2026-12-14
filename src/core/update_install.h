// 备忘：更新附件选择、下载校验和安装脚本都放在这里，界面只管显示进度。
#pragma once

#include "core/update_checker.h"

#include <QString>

namespace update_install {

bool portableMode();
QString digestHex(const QString& digest);
bool allowedUrl(const QString& url);
const UpdateAsset* chooseAsset(const UpdateInfo& info, bool portable);
bool verifyFile(const QString& path, const UpdateAsset& asset, QString* error);
QString writeInstallScript(const QString& installer, const QString& logFile, QString* error);

}  // namespace update_install
