#include "services/convert/plugin_manager.h"

#include "core/paths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace convert {
namespace {

QString s_rootDir;
bool s_officeCacheValid = false;
bool s_officeCacheWps = false;
bool s_officeCacheMicrosoft = false;

void configureProcess(QProcess& process) {
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
}

bool runQuiet(const QString& program, const QStringList& arguments, int timeoutMs, QString* error) {
    QProcess process;
    configureProcess(process);
    process.setProgram(program);
    process.setArguments(arguments);
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start();
    if (!process.waitForStarted(5000)) {
        if (error) *error = QStringLiteral("无法启动 %1。").arg(QFileInfo(program).fileName());
        return false;
    }
    if (!process.waitForFinished(timeoutMs)) {
        process.kill();
        process.waitForFinished(2000);
        if (error) *error = QStringLiteral("%1 处理超时。").arg(QFileInfo(program).fileName());
        return false;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        if (error) {
            const QString detail = QString::fromLocal8Bit(process.readAll()).trimmed().left(500);
            *error = detail.isEmpty()
                ? QStringLiteral("%1 退出码 %2。").arg(QFileInfo(program).fileName()).arg(process.exitCode())
                : detail;
        }
        return false;
    }
    return true;
}

bool copyTree(const QString& from, const QString& to) {
    QDir source(from);
    if (!source.exists()) return false;
    if (!QDir().mkpath(to)) return false;
    const QFileInfoList entries = source.entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries);
    for (const QFileInfo& info : entries) {
        const QString target = QDir(to).filePath(info.fileName());
        if (info.isDir()) {
            if (!copyTree(info.absoluteFilePath(), target)) return false;
        } else if (!QFile::copy(info.absoluteFilePath(), target)) {
            return false;
        }
    }
    return true;
}

} // namespace

QString PluginManager::rootDir() {
    if (!s_rootDir.isEmpty()) return s_rootDir;
    return QDir(paths::programDir()).filePath(QStringLiteral("plugins"));
}

void PluginManager::setRootDir(const QString& dir) {
    s_rootDir = QDir::cleanPath(dir.trimmed());
}

QString PluginManager::findRecursive(const QString& root, const QString& fileName, int maxDepth) {
    if (maxDepth < 0) return QString();
    QDir dir(root);
    const QString direct = dir.filePath(fileName);
    if (QFileInfo(direct).isFile()) return QDir::toNativeSeparators(direct);
    const QFileInfoList entries = dir.entryInfoList(QDir::NoDotAndDotDot | QDir::Dirs);
    for (const QFileInfo& info : entries) {
        const QString found = findRecursive(info.absoluteFilePath(), fileName, maxDepth - 1);
        if (!found.isEmpty()) return found;
    }
    return QString();
}

QString PluginManager::findExecutableIn(const QStringList& candidates) {
    for (const QString& path : candidates) {
        if (!path.isEmpty() && QFileInfo(path).isFile()) return QDir::toNativeSeparators(path);
    }
    return QString();
}

QString PluginManager::qpdfPath() {
    const QString root = rootDir();
    const QStringList candidates = {
        QDir(root).filePath(QStringLiteral("qpdf/bin/qpdf.exe")),
        QDir(root).filePath(QStringLiteral("qpdf/qpdf.exe")),
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("plugins/qpdf/bin/qpdf.exe")),
    };
    QString found = findExecutableIn(candidates);
    if (!found.isEmpty()) return found;
    found = findRecursive(QDir(root).filePath(QStringLiteral("qpdf")), QStringLiteral("qpdf.exe"), 4);
    if (!found.isEmpty()) return found;
    const QString path = QStandardPaths::findExecutable(QStringLiteral("qpdf"));
    return path.isEmpty() ? QString() : QDir::toNativeSeparators(path);
}

QString PluginManager::libreOfficePath() {
    const QString root = rootDir();
    const QStringList candidates = {
        QDir(root).filePath(QStringLiteral("LibreOffice/program/soffice.exe")),
        QDir(root).filePath(QStringLiteral("libreoffice/program/soffice.exe")),
        QStringLiteral("C:/Program Files/LibreOffice/program/soffice.exe"),
        QStringLiteral("C:/Program Files (x86)/LibreOffice/program/soffice.exe"),
    };
    QString found = findExecutableIn(candidates);
    if (!found.isEmpty()) return found;
    found = findRecursive(QDir(root).filePath(QStringLiteral("LibreOffice")), QStringLiteral("soffice.exe"), 5);
    if (!found.isEmpty()) return found;
    const QString path = QStandardPaths::findExecutable(QStringLiteral("soffice"));
    return path.isEmpty() ? QString() : QDir::toNativeSeparators(path);
}

QString PluginManager::sevenZipPath() {
    const QString root = rootDir();
    const QStringList candidates = {
        QDir(root).filePath(QStringLiteral("7zip/7z.exe")),
        QDir(root).filePath(QStringLiteral("7-Zip/7z.exe")),
        QStringLiteral("C:/Program Files/7-Zip/7z.exe"),
        QStringLiteral("C:/Program Files (x86)/7-Zip/7z.exe"),
    };
    QString found = findExecutableIn(candidates);
    if (!found.isEmpty()) return found;
    const QString path = QStandardPaths::findExecutable(QStringLiteral("7z"));
    return path.isEmpty() ? QString() : QDir::toNativeSeparators(path);
}

QString PluginManager::ffmpegPath() {
    const QStringList candidates = {
        QDir(paths::programDir()).filePath(QStringLiteral("tools/ffmpeg/ffmpeg.exe")),
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("tools/ffmpeg/ffmpeg.exe")),
    };
    QString found = findExecutableIn(candidates);
    if (!found.isEmpty()) return found;
    const QString path = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    return path.isEmpty() ? QString() : QDir::toNativeSeparators(path);
}

bool PluginManager::qpdfAvailable() { return !qpdfPath().isEmpty(); }
bool PluginManager::libreOfficeAvailable() { return !libreOfficePath().isEmpty(); }

bool PluginManager::officeComAvailable() {
    if (s_officeCacheValid) return s_officeCacheWps || s_officeCacheMicrosoft;
#ifdef Q_OS_WIN
    const QStringList progIds = {QStringLiteral("Word.Application"), QStringLiteral("KWPS.Application"),
                                 QStringLiteral("Excel.Application"), QStringLiteral("KET.Application"),
                                 QStringLiteral("PowerPoint.Application"), QStringLiteral("KWPP.Application")};
    for (const QString& progId : progIds) {
        QSettings key(QStringLiteral("HKEY_CLASSES_ROOT\\") + progId, QSettings::NativeFormat);
        if (key.contains(QStringLiteral("."))) return true;
    }
#else
    Q_UNUSED(this)
#endif
    return false;
}

bool PluginManager::officeAvailable() {
    return libreOfficeAvailable() || officeComAvailable();
}

bool PluginManager::wpsAvailable() {
    if (s_officeCacheValid) return s_officeCacheWps;
#ifdef Q_OS_WIN
    const QStringList progIds = {QStringLiteral("KWPS.Application"), QStringLiteral("KET.Application"),
                                 QStringLiteral("KWPP.Application")};
    for (const QString& progId : progIds) {
        QSettings key(QStringLiteral("HKEY_CLASSES_ROOT\\") + progId, QSettings::NativeFormat);
        if (key.contains(QStringLiteral("."))) return true;
    }
#endif
    return false;
}

bool PluginManager::microsoftOfficeAvailable() {
    if (s_officeCacheValid) return s_officeCacheMicrosoft;
#ifdef Q_OS_WIN
    const QStringList progIds = {QStringLiteral("Word.Application"), QStringLiteral("Excel.Application"),
                                 QStringLiteral("PowerPoint.Application")};
    for (const QString& progId : progIds) {
        QSettings key(QStringLiteral("HKEY_CLASSES_ROOT\\") + progId, QSettings::NativeFormat);
        if (key.contains(QStringLiteral("."))) return true;
    }
#endif
    return false;
}

QString PluginManager::officeName() {
    if (!s_officeCacheValid) return officeComAvailable() ? QStringLiteral("Office/WPS") : QString();
    if (s_officeCacheWps && s_officeCacheMicrosoft) return QStringLiteral("WPS Office + Microsoft Office");
    if (s_officeCacheWps) return QStringLiteral("WPS Office");
    if (s_officeCacheMicrosoft) return QStringLiteral("Microsoft Office");
    return QString();
}

void PluginManager::setOfficeCache(bool wps, bool msOffice) {
    s_officeCacheValid = true;
    s_officeCacheWps = wps;
    s_officeCacheMicrosoft = msOffice;
}

QVector<PluginInfo> PluginManager::all() {
    QVector<PluginInfo> list;
    {
        PluginInfo info;
        info.id = QStringLiteral("libreoffice");
        info.name = QStringLiteral("LibreOffice 便携版");
        info.purpose = QStringLiteral("Word / Excel / PPT / ODF 转 PDF，PPT 转图片也靠它");
        info.category = QStringLiteral("文档");
        info.version = QStringLiteral("26.8.3");
        info.path = libreOfficePath();
        info.downloadUrl = QStringLiteral("https://download.documentfoundation.org/libreoffice/stable/26.8.3/win/x86_64/LibreOffice_26.8.3_Win_x86-64.msi");
        info.downloadSources = {
            {QStringLiteral("清华镜像（国内）"), QStringLiteral("https://mirrors.tuna.tsinghua.edu.cn/libreoffice/libreoffice/stable/26.8.3/win/x86_64/LibreOffice_26.8.3_Win_x86-64.msi")},
            {QStringLiteral("官方源"), info.downloadUrl},
        };
        info.downloadFileName = QStringLiteral("LibreOffice_26.8.3_Win_x86-64.msi");
        info.license = QStringLiteral("MPL 2.0");
        info.sizeText = QStringLiteral("约 359 MB，安装后约 1 GB");
        info.note = QStringLiteral("解包到软件目录/plugins/LibreOffice，不写注册表。也可以直接用本机已装的 Office/WPS。");
        info.installed = !info.path.isEmpty();
        list.append(info);
    }
    {
        PluginInfo info;
        info.id = QStringLiteral("qpdf");
        info.name = QStringLiteral("qpdf");
        info.purpose = QStringLiteral("无损合并多个 PDF、PDF 压缩与修复（没装时按图片合并，文字不可选中）");
        info.category = QStringLiteral("PDF");
        info.version = QStringLiteral("12.4.3");
        info.path = qpdfPath();
        info.downloadUrl = QStringLiteral("https://github.com/qpdf/qpdf/releases/download/v12.4.3/qpdf-12.4.3-msvc64.zip");
        // qpdf 没有被国内镜像收录，别再放 404/机器人验证页；官方源支持 Range，断流会自动续传。
        info.downloadSources = {{QStringLiteral("官方源"), info.downloadUrl}};
        info.downloadFileName = QStringLiteral("qpdf-12.4.3-msvc64.zip");
        info.downloadBytes = 28114690;
        info.sha256 = QStringLiteral("ca71e0cf021ba87613d791ac4c5ce735c10b6e21aee3ed1dae40a87f48cb7e30");
        info.license = QStringLiteral("Apache 2.0");
        info.sizeText = QStringLiteral("约 27 MB");
        info.note = QStringLiteral("解压到软件目录/plugins/qpdf，只保留命令行和依赖 dll。官方源支持断点续传；国内暂无可靠镜像，下不动时可以用「安装本地文件…」。");
        info.installed = !info.path.isEmpty();
        list.append(info);
    }
    {
        PluginInfo info;
        info.id = QStringLiteral("ffmpeg");
        info.name = QStringLiteral("FFmpeg");
        info.purpose = QStringLiteral("视频取帧、GIF、提取声音、视频转码");
        info.category = QStringLiteral("音视频");
        info.version = QStringLiteral("7.1");
        info.path = ffmpegPath();
        info.license = QStringLiteral("GPLv3");
        info.sizeText = QStringLiteral("已内置");
        info.note = QStringLiteral("随软件放在 tools/ffmpeg，不需要单独安装。");
        info.bundled = true;
        info.installed = !info.path.isEmpty();
        list.append(info);
    }
    {
        PluginInfo info;
        info.id = QStringLiteral("tar");
        info.name = QStringLiteral("Windows tar");
        info.purpose = QStringLiteral("ZIP / 7Z / TAR 解压与打包");
        info.category = QStringLiteral("压缩包");
        info.version = QStringLiteral("系统自带");
        info.path = QStringLiteral("C:/Windows/System32/tar.exe");
        info.license = QStringLiteral("Windows");
        info.sizeText = QStringLiteral("系统自带");
        info.note = QStringLiteral("Windows 10/11 自带，不需要下载。");
        info.bundled = true;
        info.installed = QFileInfo(info.path).isFile();
        list.append(info);
    }
    {
        PluginInfo info;
        info.id = QStringLiteral("7zip");
        info.name = QStringLiteral("7-Zip");
        info.purpose = QStringLiteral("后续支持 RAR、加密包和分卷包");
        info.category = QStringLiteral("压缩包");
        info.placeholder = true;
        info.note = QStringLiteral("第一版先留位置；RAR、加密包和分卷包暂时不支持。");
        list.append(info);
    }
    return list;
}

bool PluginManager::installQpdfFromZip(const QString& zipPath, QString* error) {
    if (!QFileInfo(zipPath).isFile()) {
        if (error) *error = QStringLiteral("找不到下载好的 qpdf 压缩包。");
        return false;
    }
    const QString root = rootDir();
    QDir().mkpath(root);
    QTemporaryDir temp;
    if (!temp.isValid()) {
        if (error) *error = QStringLiteral("临时目录建不了。");
        return false;
    }
    QString ignored;
    if (!runQuiet(QStringLiteral("C:/Windows/System32/tar.exe"),
                  {QStringLiteral("-xf"), zipPath, QStringLiteral("-C"), temp.path()}, 120000, &ignored)) {
        if (error) *error = QStringLiteral("解压 qpdf 失败：%1").arg(ignored);
        return false;
    }
    const QString qpdfExe = findRecursive(temp.path(), QStringLiteral("qpdf.exe"), 5);
    if (qpdfExe.isEmpty()) {
        if (error) *error = QStringLiteral("下载的包里没有 qpdf.exe。");
        return false;
    }
    const QDir binDir = QFileInfo(qpdfExe).absoluteDir();
    const QString target = QDir(root).filePath(QStringLiteral("qpdf/bin"));
    QDir().mkpath(target);
    if (!copyTree(binDir.absolutePath(), target)) {
        if (error) *error = QStringLiteral("复制 qpdf 文件失败，可能被占用。");
        return false;
    }
    if (error) error->clear();
    return true;
}

bool PluginManager::installLibreOfficeFromMsi(const QString& msiPath, QString* error) {
    if (!QFileInfo(msiPath).isFile()) {
        if (error) *error = QStringLiteral("找不到 LibreOffice 安装包。");
        return false;
    }
    const QString target = QDir(rootDir()).filePath(QStringLiteral("LibreOffice"));
    QDir().mkpath(target);
    const QString msiexec = QStringLiteral("C:/Windows/System32/msiexec.exe");
    const QStringList args = {QStringLiteral("/a"), QDir::toNativeSeparators(msiPath), QStringLiteral("/qn"),
                              QStringLiteral("TARGETDIR=") + QDir::toNativeSeparators(target),
                              QStringLiteral("/L*v"), QDir::toNativeSeparators(QDir(target).filePath(QStringLiteral("install.log")))};
    QString detail;
    if (!runQuiet(msiexec, args, 15 * 60 * 1000, &detail)) {
        if (error) *error = QStringLiteral("LibreOffice 解包失败：%1").arg(detail);
        return false;
    }
    if (libreOfficePath().isEmpty()) {
        if (error) *error = QStringLiteral("解包完成，但没有找到 soffice.exe。");
        return false;
    }
    if (error) error->clear();
    return true;
}

bool PluginManager::removeInstalled(const QString& id, QString* error) {
    QString folder;
    if (id == QStringLiteral("qpdf")) folder = QStringLiteral("qpdf");
    else if (id == QStringLiteral("libreoffice")) folder = QStringLiteral("LibreOffice");
    else if (id == QStringLiteral("7zip")) folder = QStringLiteral("7zip");
    if (folder.isEmpty()) {
        if (error) *error = QStringLiteral("这是内置引擎或占位项，不能删除。");
        return false;
    }
    const QString root = QDir::cleanPath(rootDir());
    const QString target = QDir::cleanPath(QDir(root).filePath(folder));
    // 只允许删插件目录下的固定子目录，避免路径被改坏后误删别处。
    // QFileInfo(root).absolutePath() 拿到的是 plugins 的上一级，必须用 QDir(root).absolutePath()。
    if (QFileInfo(target).absolutePath().compare(QDir(root).absolutePath(), Qt::CaseInsensitive) != 0) {
        if (error) *error = QStringLiteral("插件目录不安全，停止删除：%1").arg(target);
        return false;
    }
    if (!QFileInfo(target).exists()) {
        if (error) error->clear();
        return true;
    }
    if (QFileInfo(target).isSymLink()) {
        if (error) *error = QStringLiteral("这个插件目录是快捷方式，不敢直接删：%1").arg(target);
        return false;
    }
    if (!QDir(target).removeRecursively()) {
        if (error) *error = QStringLiteral("删不掉 %1，可能还有进程在用。关掉 Office/WPS 或重启后再试。").arg(QDir::toNativeSeparators(target));
        return false;
    }
    if (error) error->clear();
    return true;
}

bool PluginManager::moveInstalledTo(const QString& newRoot, QString* error) {
    const QString targetRoot = QDir::cleanPath(newRoot.trimmed());
    if (targetRoot.isEmpty()) {
        if (error) *error = QStringLiteral("插件目录不能为空。");
        return false;
    }
    QDir().mkpath(targetRoot);
    const QString oldRoot = rootDir();
    if (QDir(oldRoot).absolutePath() == QDir(targetRoot).absolutePath()) return true;
    const QStringList names = {QStringLiteral("qpdf"), QStringLiteral("LibreOffice"), QStringLiteral("7zip")};
    for (const QString& name : names) {
        const QString from = QDir(oldRoot).filePath(name);
        if (!QFileInfo(from).isDir()) continue;
        const QString to = QDir(targetRoot).filePath(name);
        if (QFileInfo(to).exists() && !QDir(to).removeRecursively()) {
            if (error) *error = QStringLiteral("旧的目标目录删不掉：%1").arg(to);
            return false;
        }
        if (!QDir().rename(from, to)) {
            if (error) *error = QStringLiteral("移动 %1 失败，可能被占用。").arg(name);
            return false;
        }
    }
    setRootDir(targetRoot);
    return true;
}

} // namespace convert
