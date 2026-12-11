// 备忘：检查更新只读 Gitee releases/latest；失败如实写日志，界面按 failed / no_release 分开说话。
#include "services/updater.h"

#include "core/config.h"
#include "core/log.h"
#include "core/paths.h"
#include "core/version.h"

#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

namespace updater {
namespace {

constexpr const char* kOwner = "sxqtsxqt";
constexpr const char* kRepo = "accelerating-ball";
constexpr const char* kApiLatest = "https://gitee.com/api/v5/repos/sxqtsxqt/accelerating-ball/releases/latest";
constexpr const char* kReleasesPage = "https://gitee.com/sxqtsxqt/accelerating-ball/releases";
constexpr qint64 kMinInstallerBytes = 1000 * 1000;
constexpr const char* kInstallArgs = "/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS";

QString userAgent() { return QStringLiteral("AccelBall/%1").arg(QString::fromLatin1(app::VERSION)); }

QNetworkRequest makeRequest(const QUrl& url) {
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, userAgent());
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    return req;
}

QByteArray waitFor(QNetworkReply* reply, int timeoutMs, int* status, QString* error) {
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
        if (reply != nullptr && !reply->isFinished()) reply->abort();
        loop.quit();
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    timer.start(timeoutMs);
    loop.exec();
    const bool timedOut = !reply->isFinished();
    if (status != nullptr) *status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (timedOut) {
        if (error != nullptr) *error = QStringLiteral("连接超时");
        return {};
    }
    if (error != nullptr) *error = reply->errorString();
    return reply->readAll();
}

}  // namespace

QString parseVersion(const QString& text) {
    static const QRegularExpression re(QStringLiteral("\\d+"));
    QStringList parts;
    auto it = re.globalMatch(text);
    while (it.hasNext()) parts << it.next().captured(0);
    return parts.join(QLatin1Char('.'));
}

int compareVersions(const QString& a, const QString& b) {
    const QStringList pa = parseVersion(a).split(QLatin1Char('.'), Qt::SkipEmptyParts);
    const QStringList pb = parseVersion(b).split(QLatin1Char('.'), Qt::SkipEmptyParts);
    const int n = qMax(pa.size(), pb.size());
    for (int i = 0; i < n; ++i) {
        const int va = i < pa.size() ? pa.at(i).toInt() : 0;
        const int vb = i < pb.size() ? pb.at(i).toInt() : 0;
        if (va != vb) return va > vb ? 1 : -1;
    }
    return 0;
}

QString cleanNotes(const QString& text, int maxLines, int maxChars) {
    QStringList out;
    const QStringList lines = text.split(QRegularExpression(QStringLiteral("\\r?\\n")));
    for (QString line : lines) {
        line = line.trimmed();
        if (line.isEmpty()) continue;
        while (line.startsWith(QLatin1Char('#'))) line.remove(0, 1);
        line = line.trimmed();
        line.replace(QStringLiteral("**"), QString());
        line.replace(QLatin1Char(96), QLatin1Char(' '));
        if (line.startsWith(QStringLiteral("- ")) || line.startsWith(QStringLiteral("* "))) {
            line = QStringLiteral("· ") + line.mid(2);
        }
        if (line.isEmpty()) continue;
        out << line;
        if (out.size() >= maxLines) break;
    }
    QString joined = out.join(QLatin1Char('\n'));
    if (joined.size() > maxChars) joined.truncate(maxChars);
    return joined;
}

UpdateInfo fetchLatest(int timeoutMs) {
    UpdateInfo info;
    info.pageUrl = QString::fromLatin1(kReleasesPage);
    QNetworkAccessManager nam;
    QNetworkRequest req = makeRequest(QUrl(QString::fromLatin1(kApiLatest)));
    QNetworkReply* reply = nam.get(req);
    int status = 0;
    QString error;
    const QByteArray body = waitFor(reply, timeoutMs, &status, &error);
    reply->deleteLater();

    if (status == 404) {
        info.status = QStringLiteral("no_release");
        info.message = QStringLiteral("Gitee 上还没有发布任何版本，暂时无法判断是否有新版本");
        logger::info("updater", info.message);
        return info;
    }
    if (status <= 0) {
        info.status = QStringLiteral("failed");
        info.message = QStringLiteral("无法连接 Gitee，请检查网络后重试");
        logger::info("updater", QStringLiteral("检查更新失败：%1").arg(error));
        return info;
    }
    if (status >= 400) {
        info.status = QStringLiteral("failed");
        info.message = QStringLiteral("Gitee 返回错误（HTTP %1），请稍后再试").arg(status);
        logger::info("updater", info.message);
        return info;
    }

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(body, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        info.status = QStringLiteral("failed");
        info.message = QStringLiteral("Gitee 返回的数据不完整，暂时无法判断是否有新版本");
        logger::info("updater", info.message);
        return info;
    }
    const QJsonObject root = doc.object();
    const QString tag = root.value(QStringLiteral("tag_name")).toString(
        root.value(QStringLiteral("name")).toString()).trimmed();
    info.pageUrl = root.value(QStringLiteral("html_url")).toString(info.pageUrl);
    info.notes = cleanNotes(root.value(QStringLiteral("body")).toString());
    const QJsonArray assets = root.value(QStringLiteral("assets")).toArray();
    for (const QJsonValue& value : assets) {
        const QJsonObject asset = value.toObject();
        const QString name = asset.value(QStringLiteral("name")).toString();
        if (name.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) {
            info.assetUrl = asset.value(QStringLiteral("browser_download_url")).toString();
            break;
        }
    }
    if (tag.isEmpty()) {
        info.status = QStringLiteral("failed");
        info.message = QStringLiteral("Gitee 返回的数据不完整，暂时无法判断是否有新版本");
        logger::info("updater", info.message);
        return info;
    }
    info.latest = tag;
    if (compareVersions(tag, QString::fromLatin1(app::VERSION)) > 0) {
        info.status = QStringLiteral("newer");
        info.message = QStringLiteral("发现新版本 %1（当前 %2）")
                           .arg(tag, QString::fromLatin1(app::VERSION));
    } else {
        info.status = QStringLiteral("latest");
        info.message = QStringLiteral("已是最新版本（%1）").arg(QString::fromLatin1(app::VERSION));
    }
    logger::info("updater", QStringLiteral("检查更新：%1，最新=%2").arg(info.status, info.latest));
    return info;
}

QString skippedVersion(const Config& config) {
    return config.getString(QStringLiteral("update.skipped_version")).trimmed();
}

bool shouldPrompt(const Config& config, const UpdateInfo& info) {
    if (!info.hasNewer()) return false;
    return info.latest.trimmed() != skippedVersion(config);
}

void markSkipped(Config* config, const UpdateInfo& info) {
    if (config == nullptr) return;
    config->set(QStringLiteral("update.skipped_version"), info.latest.trimmed());
}

void clearSkipped(Config* config) {
    if (config == nullptr) return;
    config->set(QStringLiteral("update.skipped_version"), QString());
}

QString sha256File(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        const QByteArray chunk = file.read(1024 * 1024);
        if (chunk.isEmpty()) break;
        hash.addData(chunk);
    }
    return QString::fromLatin1(hash.result().toHex());
}

QString downloadInstaller(const QString& url, const QString& dir,
                          const std::function<void(qint64, qint64)>& progress,
                          const std::atomic_bool* cancel,
                          const QString& expectedSha256,
                          QString* error) {
    const auto fail = [&](const QString& message) -> QString {
        if (error != nullptr) *error = message;
        logger::warn("updater", QStringLiteral("下载安装包失败：%1").arg(message));
        return {};
    };
    if (url.trimmed().isEmpty()) return fail(QStringLiteral("这次发布没有提供安装包附件，无法自动更新"));
    const QString name = QUrl(url).fileName();
    if (!name.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) {
        return fail(QStringLiteral("更新文件不是安装包（.exe），已停止"));
    }
    QDir().mkpath(dir);
    const QString partPath = dir + QLatin1Char('/') + name + QStringLiteral(".part");
    const QString finalPath = dir + QLatin1Char('/') + name;
    QFile::remove(partPath);

    QFile part(partPath);
    if (!part.open(QIODevice::WriteOnly)) return fail(QStringLiteral("无法写入下载目录：%1").arg(partPath));

    QNetworkAccessManager nam;
    QNetworkReply* reply = nam.get(makeRequest(QUrl(url)));
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    qint64 got = 0;
    qint64 total = 0;
    bool cancelled = false;

    QObject::connect(reply, &QNetworkReply::readyRead, &loop, [&] {
        if (cancel != nullptr && cancel->load()) {
            cancelled = true;
            reply->abort();
            loop.quit();
            return;
        }
        const QByteArray chunk = reply->readAll();
        if (chunk.isEmpty()) return;
        part.write(chunk);
        got += chunk.size();
        if (progress != nullptr) progress(got, total);
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
        if (!reply->isFinished()) reply->abort();
        loop.quit();
    });
    total = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
    timer.start(180000);
    loop.exec();
    part.close();

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QString netError = reply->errorString();
    const bool finished = reply->isFinished();
    const QNetworkReply::NetworkError netCode = reply->error();
    reply->deleteLater();
    if (cancelled) {
        QFile::remove(partPath);
        if (error != nullptr) *error = QStringLiteral("已取消下载");
        return {};
    }
    if (!finished || netCode != QNetworkReply::NoError || (status != 0 && status != 200)) {
        QFile::remove(partPath);
        return fail(QStringLiteral("下载失败：%1").arg(status > 0 ? QStringLiteral("HTTP %1").arg(status) : netError));
    }
    const qint64 size = QFileInfo(partPath).size();
    if (size < kMinInstallerBytes) {
        QFile::remove(partPath);
        return fail(QStringLiteral("下载的文件不完整（只有 %1 字节），已停止").arg(size));
    }
    QFile head(partPath);
    if (!head.open(QIODevice::ReadOnly) || head.read(2) != QByteArrayLiteral("MZ")) {
        QFile::remove(partPath);
        return fail(QStringLiteral("下载的文件不是有效的安装程序，已停止"));
    }
    head.close();

    const QString actualSha = sha256File(partPath);
    logger::info("updater", QStringLiteral("安装包 SHA256：%1").arg(actualSha));
    if (!expectedSha256.trimmed().isEmpty() && actualSha.compare(expectedSha256.trimmed(), Qt::CaseInsensitive) != 0) {
        QFile::remove(partPath);
        return fail(QStringLiteral("安装包 SHA256 与发行说明不一致，已停止"));
    }
    QFile::remove(finalPath);
    if (!part.rename(finalPath)) return fail(QStringLiteral("安装包改名失败：%1").arg(finalPath));
    logger::info("updater", QStringLiteral("安装包已下载：%1（%2 MB）")
                               .arg(finalPath)
                               .arg(QString::number(size / 1024.0 / 1024.0, 'f', 2)));
    return finalPath;
}

QString installCommand(const QString& installer) {
    return QStringLiteral("start /wait \"\" \"%1\" %2 && del /f /q \"%1\"")
        .arg(QDir::toNativeSeparators(installer), QString::fromLatin1(kInstallArgs));
}

bool startSilentInstall(const QString& installer) {
    if (!QFileInfo::exists(installer)) {
        logger::warn("updater", QStringLiteral("安装包不存在，无法更新：%1").arg(installer));
        return false;
    }
    const QString command = installCommand(installer);
    const bool ok = QProcess::startDetached(QStringLiteral("cmd.exe"),
                                            QStringList{QStringLiteral("/c"), command});
    if (!ok) {
        logger::warn("updater", QStringLiteral("启动静默安装失败：%1").arg(command));
        return false;
    }
    logger::info("updater", QStringLiteral("已启动静默安装（覆盖安装、数据保留）：%1").arg(installer));
    return true;
}

void prepareNoticeAfterUpdate(Config* config) {
    if (config == nullptr) return;
    config->set(QStringLiteral("notice.shown_version"), QString());
    logger::info("updater", QStringLiteral("已重置公告展示记录：新版本启动后会弹出本版公告"));
}

int autoCheckDelayMs(int defaultMs) {
    const int fallback = qMax(0, defaultMs);
    bool ok = false;
    const int value = qEnvironmentVariableIntValue("JSQ_UPDATE_DELAY_MS", &ok);
    if (!ok) return fallback;
    return qMax(0, value);
}

}  // namespace updater
