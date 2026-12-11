// 备忘：更新只查 Gitee、只下载安装包，不上传本机任何东西；检查失败必须说失败，不能谎报“已是最新”。
// 提醒（Qt）：这里用 QNetworkAccessManager，但调用方要放在工作线程；GUI 线程只接信号/看结果。
#pragma once

#include <QString>
#include <atomic>
#include <functional>

class Config;

namespace updater {

struct UpdateInfo {
    QString status;      // newer / latest / failed / no_release
    QString latest;
    QString pageUrl;
    QString assetUrl;
    QString message;
    QString notes;
    bool hasNewer() const { return status == QStringLiteral("newer"); }
};

QString parseVersion(const QString& text);
int compareVersions(const QString& a, const QString& b);
QString cleanNotes(const QString& text, int maxLines = 12, int maxChars = 900);

UpdateInfo fetchLatest(int timeoutMs = 8000);

QString skippedVersion(const Config& config);
bool shouldPrompt(const Config& config, const UpdateInfo& info);
void markSkipped(Config* config, const UpdateInfo& info);
void clearSkipped(Config* config);

QString sha256File(const QString& path);
QString downloadInstaller(const QString& url, const QString& dir,
                          const std::function<void(qint64, qint64)>& progress,
                          const std::atomic_bool* cancel,
                          const QString& expectedSha256,
                          QString* error);

QString installCommand(const QString& installer);
bool startSilentInstall(const QString& installer);
void prepareNoticeAfterUpdate(Config* config);
int autoCheckDelayMs(int defaultMs = 25000);

}  // namespace updater
