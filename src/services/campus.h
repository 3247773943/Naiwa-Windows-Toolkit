// 备忘：校园网只连用户指定的开放 Wi-Fi、只把账号密码提交给用户选定的门户；日志里永不打印密码。
#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>

class Config;

namespace campus {

struct Portal {
    QString id;
    QString name;
    QString baseUrl;
    QString ssid;
    QString account;
    QString password;
    bool builtin = false;
    bool encrypted = false;
};

struct WifiStatus {
    QString ssid;
    QString mac;
    bool connected = false;
};

struct ProbeResult {
    bool online = false;
    QString portalUrl;
    QString error;
};

struct LoginResult {
    bool ok = false;
    QString message;
    QString portal;
    QString ssid;
    bool manual = true;
    QString time;
    double costS = 0.0;
    QJsonObject toJson() const;
};

using ProgressFn = std::function<void(const QString&)>;

QString builtinPortalId();
QVector<Portal> defaultPortals();
QVector<Portal> loadPortals(const Config& config);
bool savePortals(Config* config, const QVector<Portal>& portals);
Portal currentPortal(const Config& config);
bool selectPortal(Config* config, const QString& portalId);
QString newPortalId();
bool credentialReady(const Portal& portal);
bool autoLoginReady(const Config& config);
QString getPassword(const Portal& portal, QString* error = nullptr);
bool setPassword(Portal* portal, const QString& password, bool encrypted, QString* error = nullptr);

WifiStatus wifiStatus();
WifiStatus parseWifiOutput(const QString& text);
QString localIp();
QString openProfileXml(const QString& ssid);
bool profileExists(const QString& ssid);
bool createOpenProfile(const QString& ssid);
bool connectWifi(const QString& ssid, int timeoutS = 90, ProgressFn progress = {}, QString* error = nullptr);
bool waitForWifi(int timeoutS, ProgressFn progress, QString* ssid, QString* error = nullptr);

ProbeResult probeOnline(int timeoutMs = 8000);
LoginResult login(const Portal& portal, const QString& portalUrl, int dialTimeoutS = 60,
                  ProgressFn progress = {});
LoginResult runOnce(Config* config, bool manual = true, ProgressFn progress = {});
QJsonObject lastResult(const Config& config);

QString logPath();
QStringList readLog(int limit = 20);
void appendLog(const QString& message);
bool clearLog();

}  // namespace campus
