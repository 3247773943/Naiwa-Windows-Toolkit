#pragma once

#include <QString>
#include <QVector>
#include <QtGlobal>

namespace convert {

// 一个插件可以有多个下载源，按顺序尝试。
struct PluginSource {
    QString name;
    QString url;
};

struct PluginInfo {
    QString id;
    QString name;
    QString purpose;
    QString category;
    QString version;
    QString path;
    QString downloadUrl;
    QVector<PluginSource> downloadSources;
    QString downloadFileName;
    qint64 downloadBytes = 0;
    QString sha256;
    QString license;
    QString sizeText;
    QString note;
    bool bundled = false;
    bool installed = false;
    bool placeholder = false;
};

class PluginManager {
public:
    static QString rootDir();
    static void setRootDir(const QString& dir);

    static QString qpdfPath();
    static QString libreOfficePath();
    static QString sevenZipPath();
    static QString ffmpegPath();

    static bool qpdfAvailable();
    static bool libreOfficeAvailable();
    static bool officeComAvailable();
    static bool officeAvailable();
    static bool wpsAvailable();
    static bool microsoftOfficeAvailable();
    static QString officeName();
    // 后台能力检测完成后把结果放进来，之后转换不用反复翻注册表。
    static void setOfficeCache(bool wps, bool msOffice);

    static QVector<PluginInfo> all();

    // 把 qpdf 的 release zip 解到 <root>/qpdf，保留 bin 下的 dll。
    static bool installQpdfFromZip(const QString& zipPath, QString* error = nullptr);
    // 把 LibreOffice 的 msi 用 msiexec /a 管理式解包，不写注册表。
    static bool installLibreOfficeFromMsi(const QString& msiPath, QString* error = nullptr);
    static bool moveInstalledTo(const QString& newRoot, QString* error = nullptr);
    // 删除插件目录下的便携版引擎；内置引擎和占位项不允许删。
    static bool removeInstalled(const QString& id, QString* error = nullptr);

private:
    static QString findRecursive(const QString& root, const QString& fileName, int maxDepth);
    static QString findExecutableIn(const QStringList& candidates);
};

} // namespace convert
