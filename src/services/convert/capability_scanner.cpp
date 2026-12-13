#include "services/convert/capability_scanner.h"

#include "core/config.h"
#include "services/convert/plugin_manager.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

namespace convert {
namespace {

bool hasProgId(const QStringList& ids) {
#ifdef Q_OS_WIN
    for (const QString& id : ids) {
        QSettings key(QStringLiteral("HKEY_CLASSES_ROOT\\") + id, QSettings::NativeFormat);
        if (key.contains(QStringLiteral("."))) return true;
    }
#else
    Q_UNUSED(ids)
#endif
    return false;
}

CapabilitySnapshot scanCapabilities() {
    CapabilitySnapshot snapshot;
    snapshot.wps = hasProgId({QStringLiteral("KWPS.Application"), QStringLiteral("KET.Application"),
                              QStringLiteral("KWPP.Application")});
    snapshot.msOffice = hasProgId({QStringLiteral("Word.Application"), QStringLiteral("Excel.Application"),
                                   QStringLiteral("PowerPoint.Application")});
    if (snapshot.wps && snapshot.msOffice) {
        snapshot.officeKind = QStringLiteral("both");
        snapshot.officeName = QStringLiteral("WPS Office + Microsoft Office");
    } else if (snapshot.wps) {
        snapshot.officeKind = QStringLiteral("wps");
        snapshot.officeName = QStringLiteral("WPS Office");
    } else if (snapshot.msOffice) {
        snapshot.officeKind = QStringLiteral("microsoft");
        snapshot.officeName = QStringLiteral("Microsoft Office");
    }
    snapshot.qpdf = PluginManager::qpdfAvailable();
    snapshot.libreOffice = PluginManager::libreOfficeAvailable();
    snapshot.ffmpeg = !PluginManager::ffmpegPath().isEmpty();
    snapshot.windowsTar = QFileInfo(QStringLiteral("C:/Windows/System32/tar.exe")).isFile();
    snapshot.sevenZip = !PluginManager::sevenZipPath().isEmpty();
    snapshot.checkedAt = QDateTime::currentDateTime().toString(Qt::ISODate);
    snapshot.valid = true;
    return snapshot;
}

} // namespace

CapabilityScanner::CapabilityScanner(QObject* parent) : QObject(parent) {
    m_watcher = new QFutureWatcher<CapabilitySnapshot>(this);
    connect(m_watcher, &QFutureWatcher<CapabilitySnapshot>::finished, this, [this] {
        if (!m_watcher->isFinished()) return;
        m_snapshot = m_watcher->result();
        // 检测结果给 OfficeEngine 复用，免得每次转换都重新翻注册表。
        PluginManager::setOfficeCache(m_snapshot.wps, m_snapshot.msOffice);
        if (m_config != nullptr) {
            m_config->set(QStringLiteral("convert.capabilities.checked_at"), m_snapshot.checkedAt);
            m_config->set(QStringLiteral("convert.capabilities.qpdf"), m_snapshot.qpdf);
            m_config->set(QStringLiteral("convert.capabilities.libreoffice"), m_snapshot.libreOffice);
            m_config->set(QStringLiteral("convert.capabilities.wps"), m_snapshot.wps);
            m_config->set(QStringLiteral("convert.capabilities.ms_office"), m_snapshot.msOffice);
            m_config->set(QStringLiteral("convert.capabilities.ffmpeg"), m_snapshot.ffmpeg);
            m_config->set(QStringLiteral("convert.capabilities.windows_tar"), m_snapshot.windowsTar);
            m_config->set(QStringLiteral("convert.capabilities.seven_zip"), m_snapshot.sevenZip);
            m_config->set(QStringLiteral("convert.capabilities.office_kind"), m_snapshot.officeKind);
            m_config->set(QStringLiteral("convert.capabilities.office_name"), m_snapshot.officeName);
            m_config->save();
        }
        emit capabilitiesChanged();
    });
}

CapabilityScanner* CapabilityScanner::instance() {
    static CapabilityScanner* scanner = new CapabilityScanner;
    return scanner;
}

void CapabilityScanner::start(Config* config, int delayMs) {
    if (m_started) return;
    m_started = true;
    m_config = config;
    if (m_config != nullptr) {
        const QString pluginsDir = m_config->getString(QStringLiteral("convert.plugins_dir"));
        if (!pluginsDir.isEmpty()) PluginManager::setRootDir(pluginsDir);
    }
    // 刚启动先别抢 CPU，30 秒后再在后台扫；用户这时通常已经在浏览页面了。
    QTimer::singleShot(qMax(0, delayMs), this, [this] {
        if (m_watcher->isRunning()) return;
        m_watcher->setFuture(QtConcurrent::run(scanCapabilities));
    });
}

void CapabilityScanner::scanNow() {
    if (m_watcher->isRunning()) return;
    m_watcher->setFuture(QtConcurrent::run(scanCapabilities));
}

CapabilitySnapshot CapabilityScanner::snapshot() const {
    return m_snapshot;
}

} // namespace convert
