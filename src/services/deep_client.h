// 备忘：客户端只认三件事——SCM 状态、管道能否 ping、服务二进制路径对不对；深度加速失败必须有降级话术。
// 提醒（数据结构）：ServiceState/ServiceDiagnosis 是给设置窗口直接显示的中文状态，不要把 Win32 错误码当文案。
#pragma once

#include <QJsonObject>
#include <QString>

namespace deep_client {

struct ServiceState {
    bool installed = false;
    bool legacy = false;
    QString state = QStringLiteral("not_installed");
    QString stateText = QStringLiteral("未安装");
    quint32 pid = 0;
};

struct ServiceDiagnosis {
    bool installed = false;
    bool legacy = false;
    bool running = false;
    bool healthy = false;
    bool needsRepair = false;
    bool pathOk = false;
    QString state;
    QString stateText;
    QString imagePath;
    QString expectedPath;
    QString reason;
};

QString stateText(const QString& state);
ServiceState serviceState();
QString serviceImagePath();
QString expectedServicePath();
bool sameBinaryPath(const QString& left, const QString& right);

QJsonObject pipeRequest(const QJsonObject& payload, int timeoutMs = 3000,
                        QString* transportError = nullptr);
QJsonObject ping(int timeoutMs = 1500);
bool serviceAvailable(QString* note = nullptr);
QJsonObject stats(int timeoutMs = 1500);
QJsonObject deepBoost(const QString& strength, int timeoutMs = 15000,
                      QString* transportError = nullptr);
ServiceDiagnosis diagnose();
bool deployServiceFilesTo(const QString& targetDir, QString* message = nullptr);

bool tryStartService(QString* message = nullptr);
bool installService(QString* message = nullptr);
bool uninstallService(QString* message = nullptr);
bool installWithUac(QString* message = nullptr);
bool uninstallWithUac(QString* message = nullptr);

QString resultFilePath();
QJsonObject readResult();
bool writeResult(bool ok, const QString& message);
QJsonObject runAndReport(const QString& action);

}  // namespace deep_client
