#include "core/update_install.h"

#include "core/paths.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUrl>

namespace update_install {

bool portableMode() {
    return QFileInfo::exists(QDir(QCoreApplication::applicationDirPath()).filePath(
        QStringLiteral("portable.flag")));
}

QString digestHex(const QString& digest) {
    QString value = digest.trimmed().toLower();
    if (value.startsWith(QStringLiteral("sha256:"))) value = value.mid(7);
    if (value.size() != 64) return QString();
    for (const QChar ch : value) {
        if (!((ch >= QLatin1Char('0') && ch <= QLatin1Char('9')) ||
              (ch >= QLatin1Char('a') && ch <= QLatin1Char('f')))) {
            return QString();
        }
    }
    return value;
}

bool allowedUrl(const QString& url) {
    const QUrl parsed(url);
    if (parsed.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0) return false;
    const QString host = parsed.host().toLower();
    return host == QStringLiteral("github.com") ||
           host == QStringLiteral("objects.githubusercontent.com");
}

const UpdateAsset* chooseAsset(const UpdateInfo& info, bool portable) {
    for (const UpdateAsset& asset : info.assets) {
        const QString name = asset.name.toLower();
        if (asset.size <= 0 || digestHex(asset.digest).isEmpty() || !allowedUrl(asset.url)) continue;
        if (portable) {
            if (name.contains(QStringLiteral("-portable-")) && name.endsWith(QStringLiteral(".zip"))) {
                return &asset;
            }
        } else if (name.endsWith(QStringLiteral("-setup.exe"))) {
            return &asset;
        }
    }
    return nullptr;
}

bool verifyFile(const QString& path, const UpdateAsset& asset, QString* error) {
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile()) {
        if (error) *error = QStringLiteral("下载文件不存在。");
        return false;
    }
    if (asset.size > 0 && info.size() != asset.size) {
        if (error) *error = QStringLiteral("文件大小不对。");
        return false;
    }
    const QString expected = digestHex(asset.digest);
    if (expected.isEmpty()) {
        if (error) *error = QStringLiteral("发布页没有提供校验值。");
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("下载文件读不出来。");
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) {
        if (error) *error = QStringLiteral("下载文件读取中断。");
        return false;
    }
    if (QString::fromLatin1(hash.result().toHex()) != expected) {
        if (error) *error = QStringLiteral("SHA-256 校验不匹配。");
        return false;
    }
    return true;
}

QString writeInstallScript(const QString& installer, const QString& logFile, QString* error) {
    const QString dir = QDir(paths::logDir()).filePath(QStringLiteral("../update"));
    QDir().mkpath(dir);
    const QString script = QFileInfo(dir).absoluteFilePath() +
                           QStringLiteral("/install-%1.cmd").arg(QCoreApplication::applicationPid());
    QFile file(script);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        if (error) *error = QStringLiteral("安装脚本写不出来。");
        return QString();
    }
    const QString escapedInstaller = QString(installer).replace(QLatin1Char('\''), QStringLiteral("''"));
    const QString nativeInstaller = QDir::toNativeSeparators(escapedInstaller);
    const QString nativeLog = QDir::toNativeSeparators(logFile);
    const QString text = QStringLiteral(
        "@echo off\r\n"
        "timeout /t 2 /nobreak >nul\r\n"
        "powershell -NoProfile -ExecutionPolicy Bypass -Command \"$p=Start-Process -FilePath '%1' "
        "-ArgumentList '/VERYSILENT','/SUPPRESSMSGBOXES','/NORESTART' -Verb RunAs -PassThru -Wait; "
        "exit $p.ExitCode\"\r\n"
        "set RC=%errorlevel%\r\n"
        "echo %DATE% %TIME% exit=%RC%>>\"%2\"\r\n"
        "del \"%~f0\" >nul 2>nul\r\n").arg(nativeInstaller, nativeLog);
    if (file.write(text.toUtf8()) < 0) {
        if (error) *error = QStringLiteral("安装脚本写入失败。");
        return QString();
    }
    file.close();
    return script;
}

}  // namespace update_install
