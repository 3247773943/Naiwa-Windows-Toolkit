// 备忘：adb 是同步命令行工具，界面层必须把它放进 QtConcurrent，绝不能阻塞 UI 线程。
#pragma once

#include "services/projector/projector_types.h"

#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

namespace projector {

struct AdbResult {
    bool ok = false;
    int exitCode = -1;
    QString output;
    QString error;
    bool timedOut = false;

    QString text() const { return (output + QLatin1Char('\n') + error).trimmed(); }
};

class AdbClient {
public:
    static AdbResult run(const QStringList& args, int timeoutMs = 10000);
    static AdbResult startServer();
    static AdbResult killServer();
    static AdbResult version();
    static QVector<Device> parseDevices(const QString& output);
    static QVector<Device> mergeDuplicates(QVector<Device> devices);
    static QVector<Device> listDevices(QString* error = nullptr);

    static int battery(const QString& serial);
    static QString wirelessIp(const QString& serial);
    static int sdkVersion(const QString& serial);
    static bool tcpip(const QString& serial, int port, QString* error = nullptr);
    static bool connect(const QString& address, QString* error = nullptr);
    static bool disconnect(const QString& address);
    static qint64 trafficBytes(const QString& serial);
    static bool keyEvent(const QString& serial, int keyCode, bool longPress = false);
    static QSize screenSize(const QString& serial);
    static bool tap(const QString& serial, int x, int y);
    static bool doubleTap(const QString& serial, int x, int y);
    static bool touchDown(const QString& serial, int x, int y);
    static bool touchUp(const QString& serial, int x, int y);
};

}  // namespace projector
