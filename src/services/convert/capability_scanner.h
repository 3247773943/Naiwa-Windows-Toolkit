#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QStringList>

class Config;

namespace convert {

// 一次后台检测的结果。启动后 30 秒扫一遍本机能力和已装插件，写进配置，之后转换直接复用。
struct CapabilitySnapshot {
    bool valid = false;
    bool qpdf = false;
    bool libreOffice = false;
    bool wps = false;
    bool msOffice = false;
    bool ffmpeg = false;
    bool windowsTar = false;
    bool sevenZip = false;
    QString officeKind;
    QString officeName;
    QString checkedAt;
};

class CapabilityScanner final : public QObject {
    Q_OBJECT
public:
    static CapabilityScanner* instance();

    void start(Config* config, int delayMs = 30000);
    void scanNow();
    CapabilitySnapshot snapshot() const;

signals:
    void capabilitiesChanged();

private:
    explicit CapabilityScanner(QObject* parent = nullptr);

    Config* m_config = nullptr;
    CapabilitySnapshot m_snapshot;
    QFutureWatcher<CapabilitySnapshot>* m_watcher = nullptr;
    bool m_started = false;
};

} // namespace convert
