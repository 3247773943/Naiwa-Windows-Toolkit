#include "core/paths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

namespace {

QString env(const char* name) {
    return qEnvironmentVariable(name);
}

bool writableDir(const QString& dir) {
    QDir d(dir);
    if (!d.exists()) {
        return false;
    }
    const QFileInfo fi(dir);
    return fi.isWritable();
}

QString resolveRoot() {
    const QString forced = env("JSQ_DATA_DIR");
    if (!forced.isEmpty()) {
        return QDir::cleanPath(forced);
    }
    const QString prog = paths::programDir();
    const QString portable = prog + "/userdata";
    if (QFileInfo::exists(portable)) {
        return portable;
    }
    if (QFileInfo::exists(prog + "/data")) {
        return prog + "/data";
    }
    if (writableDir(prog)) {
        return portable;
    }
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/加速球";
}

}  // namespace

namespace paths {

QString programDir() {
    const QString overrideDir = env("JSQ_PROGRAM_DIR");
    if (!overrideDir.isEmpty()) {
        return QDir::cleanPath(overrideDir);
    }
    return QCoreApplication::applicationDirPath();
}

QString dataRoot() {
    static const QString root = resolveRoot();
    return root;
}

QString configDir() { return dataRoot() + "/config"; }
QString logsDir() { return dataRoot() + "/logs"; }
QString clipboardDir() { return dataRoot() + "/clipboard"; }
QString quarantineDir() { return dataRoot() + "/quarantine"; }
QString cacheDir() { return dataRoot() + "/cache"; }
QString configFile() { return configDir() + "/配置.json"; }

QString resourcesDir() { return programDir() + "/resources"; }

QString resourceFile(const QString& rel) { return resourcesDir() + "/" + rel; }

bool ensureDirs() {
    bool ok = true;
    for (const QString& d : {configDir(), logsDir(), clipboardDir(), quarantineDir(), cacheDir()}) {
        if (!QDir().mkpath(d)) {
            ok = false;
        }
    }
    return ok;
}

}
