#include "services/projector/adb_client.h"

#include "core/projector_paths.h"

#include <QProcess>
#include <QRegularExpression>
#include <QThread>
#include <QtGlobal>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {

QString decode(const QByteArray& bytes) {
    const QString utf8 = QString::fromUtf8(bytes);
    if (!utf8.contains(QChar::ReplacementCharacter)) return utf8;
    return QString::fromLocal8Bit(bytes);
}

}  // namespace

namespace projector {

AdbResult AdbClient::run(const QStringList& args, int timeoutMs) {
    AdbResult result;
    const QString adb = projector_paths::adbPath();
    if (adb.isEmpty()) {
        result.error = QStringLiteral("缺少 adb.exe，请重新安装奶娃工作台。");
        return result;
    }
    QProcess process;
    process.setProgram(adb);
    process.setArguments(args);
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
    process.start();
    if (!process.waitForStarted(5000)) {
        result.error = QStringLiteral("adb 启动失败：%1").arg(process.errorString());
        return result;
    }
    if (!process.waitForFinished(timeoutMs)) {
        result.timedOut = true;
        result.error = QStringLiteral("adb 命令超时（%1 秒）。").arg(timeoutMs / 1000);
        process.kill();
        process.waitForFinished(1200);
        return result;
    }
    result.output = decode(process.readAllStandardOutput()).trimmed();
    result.error = decode(process.readAllStandardError()).trimmed();
    result.exitCode = process.exitCode();
    result.ok = process.exitStatus() == QProcess::NormalExit && result.exitCode == 0;
    return result;
}

AdbResult AdbClient::startServer() {
    AdbResult result = run({QStringLiteral("start-server")}, 20000);
    projector_paths::appendLog(QStringLiteral("adb start-server ok=%1").arg(result.ok ? 1 : 0));
    return result;
}

AdbResult AdbClient::killServer() {
    return run({QStringLiteral("kill-server")}, 8000);
}

AdbResult AdbClient::version() {
    return run({QStringLiteral("version")}, 8000);
}

QVector<Device> AdbClient::parseDevices(const QString& output) {
    QVector<Device> devices;
    const QStringList lines = output.split(QRegularExpression(QStringLiteral("[\r\n]+")), Qt::SkipEmptyParts);
    for (const QString& raw : lines) {
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QStringLiteral("List of devices"))) continue;
        if (line.startsWith(QLatin1Char('*'))) continue;
        const QStringList parts = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (parts.size() < 2) continue;
        Device device;
        device.serial = parts.at(0);
        device.state = parts.at(1);
        device.transport = device.serial.contains(QLatin1Char(':')) ? QStringLiteral("wifi")
                                                                   : QStringLiteral("usb");
        for (int i = 2; i < parts.size(); ++i) {
            const QString attr = parts.at(i);
            if (attr.startsWith(QStringLiteral("model:"))) {
                device.model = attr.mid(6);
            }
        }
        if (device.transport == QStringLiteral("wifi")) {
            device.ip = device.serial.section(QLatin1Char(':'), 0, 0);
        }
        devices.push_back(device);
    }
    return devices;
}

QVector<Device> AdbClient::mergeDuplicates(QVector<Device> devices) {
    QHash<QString, QVector<int>> groups;
    for (int i = 0; i < devices.size(); ++i) {
        const QString key = devices.at(i).model.isEmpty() ? devices.at(i).serial : devices.at(i).model;
        groups[key].push_back(i);
    }
    QVector<Device> merged;
    QVector<bool> used(devices.size(), false);
    for (auto it = groups.constBegin(); it != groups.constEnd(); ++it) {
        const QVector<int>& indexes = it.value();
        int usbIndex = -1;
        int wifiIndex = -1;
        int usbCount = 0;
        for (int index : indexes) {
            if (devices.at(index).transport == QStringLiteral("usb")) {
                ++usbCount;
                if (usbIndex < 0) usbIndex = index;
            } else if (wifiIndex < 0) {
                wifiIndex = index;
            }
        }
        if (usbIndex >= 0 && wifiIndex >= 0 && usbCount == 1) {
            Device keep = devices.at(usbIndex);
            keep.ip = devices.at(wifiIndex).ip.isEmpty() ? keep.ip : devices.at(wifiIndex).ip;
            keep.dual = true;
            merged.push_back(keep);
            used[usbIndex] = true;
            used[wifiIndex] = true;
        }
    }
    for (int i = 0; i < devices.size(); ++i) {
        if (!used.at(i)) merged.push_back(devices.at(i));
    }
    return merged;
}

QVector<Device> AdbClient::listDevices(QString* error) {
    AdbResult result = run({QStringLiteral("devices"), QStringLiteral("-l")}, 12000);
    if (result.text().isEmpty()) {
        startServer();
        result = run({QStringLiteral("devices"), QStringLiteral("-l")}, 12000);
    }
    QVector<Device> devices = mergeDuplicates(parseDevices(result.output));
    for (Device& device : devices) {
        if (!device.online()) continue;
        if (device.ip.isEmpty()) device.ip = wirelessIp(device.serial);
        if (device.battery < 0) device.battery = battery(device.serial);
    }
    if (!result.ok && devices.isEmpty() && error) {
        *error = result.error.isEmpty() ? QStringLiteral("adb 无法读取设备列表。") : result.error;
    }
    return devices;
}

int AdbClient::battery(const QString& serial) {
    const AdbResult result = run({QStringLiteral("-s"), serial, QStringLiteral("shell"),
                                  QStringLiteral("dumpsys"), QStringLiteral("battery")}, 5000);
    const QRegularExpression re(QStringLiteral("^\\s*level:\\s*(\\d+)"), QRegularExpression::MultilineOption);
    const QRegularExpressionMatch match = re.match(result.output);
    return match.hasMatch() ? match.captured(1).toInt() : -1;
}

QString AdbClient::wirelessIp(const QString& serial) {
    const AdbResult result = run({QStringLiteral("-s"), serial, QStringLiteral("shell"),
                                  QStringLiteral("ip"), QStringLiteral("addr")}, 6000);
    QHash<QString, QString> ips;
    QString current;
    const QStringList lines = result.output.split(QLatin1Char('\n'));
    const QRegularExpression ifaceRe(QStringLiteral("^\\d+:\\s*([\\w.@]+):"));
    for (const QString& raw : lines) {
        const QString line = raw.trimmed();
        const QRegularExpressionMatch iface = ifaceRe.match(line);
        if (iface.hasMatch()) {
            current = iface.captured(1);
            continue;
        }
        if (!line.startsWith(QStringLiteral("inet ")) || current.isEmpty() || current == QStringLiteral("lo")) continue;
        const QString ip = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts).value(1)
                               .section(QLatin1Char('/'), 0, 0);
        if (!ip.isEmpty() && !ip.startsWith(QStringLiteral("127.")) && ip.contains(QLatin1Char('.'))) {
            if (!ips.contains(current)) ips.insert(current, ip);
        }
    }
    QString fallback;
    for (auto it = ips.constBegin(); it != ips.constEnd(); ++it) {
        if (it.key().contains(QStringLiteral("ap")) || it.key().contains(QStringLiteral("softap"))) return it.value();
        if (it.key() == QStringLiteral("wlan0")) fallback = it.value();
        if (fallback.isEmpty()) fallback = it.value();
    }
    return fallback;
}

int AdbClient::sdkVersion(const QString& serial) {
    const AdbResult result = run({QStringLiteral("-s"), serial, QStringLiteral("shell"),
                                  QStringLiteral("getprop"), QStringLiteral("ro.build.version.sdk")}, 4000);
    bool ok = false;
    const int sdk = result.output.trimmed().toInt(&ok);
    return ok ? sdk : 0;
}

bool AdbClient::tcpip(const QString& serial, int port, QString* error) {
    const AdbResult result = run({QStringLiteral("-s"), serial, QStringLiteral("tcpip"), QString::number(port)}, 15000);
    if (!result.ok) {
        if (error) *error = result.text().isEmpty() ? QStringLiteral("切换无线调试模式失败。") : result.text();
        return false;
    }
    return true;
}

bool AdbClient::connect(const QString& address, QString* error) {
    const AdbResult result = run({QStringLiteral("connect"), address}, 20000);
    const QString text = result.text();
    if (!result.ok || !(text.contains(QStringLiteral("connected"), Qt::CaseInsensitive) ||
                        text.contains(QStringLiteral("already"), Qt::CaseInsensitive))) {
        if (error) *error = text.isEmpty() ? QStringLiteral("无线连接失败，请确认 IP 和端口。") : text;
        return false;
    }
    return true;
}

bool AdbClient::disconnect(const QString& address) {
    return run({QStringLiteral("disconnect"), address}, 6000).ok;
}

qint64 AdbClient::trafficBytes(const QString& serial) {
    const AdbResult result = run({QStringLiteral("-s"), serial, QStringLiteral("shell"),
                                  QStringLiteral("cat"), QStringLiteral("/proc/net/dev")}, 6000);
    qint64 total = 0;
    const QStringList lines = result.output.split(QLatin1Char('\n'));
    for (int i = 2; i < lines.size(); ++i) {
        const QString line = lines.at(i);
        if (!line.contains(QLatin1Char(':'))) continue;
        const QString iface = line.section(QLatin1Char(':'), 0, 0).trimmed();
        if (iface == QStringLiteral("lo")) continue;
        const QStringList parts = line.section(QLatin1Char(':'), 1).split(QRegularExpression(QStringLiteral("\\s+")),
                                                                          Qt::SkipEmptyParts);
        bool rxOk = false;
        bool txOk = false;
        const qint64 rx = parts.value(0).toLongLong(&rxOk);
        const qint64 tx = parts.value(8).toLongLong(&txOk);
        if (rxOk && txOk) total += rx + tx;
    }
    return total;
}

bool AdbClient::keyEvent(const QString& serial, int keyCode, bool longPress) {
    QStringList args = {QStringLiteral("-s"), serial, QStringLiteral("shell"), QStringLiteral("input"),
                        QStringLiteral("keyevent")};
    if (longPress) args << QStringLiteral("--longpress");
    args << QString::number(keyCode);
    return run(args, 4000).ok;
}

QSize AdbClient::screenSize(const QString& serial) {
    // wm size 给的是物理面板尺寸，不随横屏变化；dumpsys display 里的 displayId=0
    // 视口 logicalFrame 才是当前实际画面方向，游戏强制横屏时也能拿到 2608x1200。
    const AdbResult display = run({QStringLiteral("-s"), serial, QStringLiteral("shell"),
                                   QStringLiteral("dumpsys"), QStringLiteral("display")}, 8000);
    static const QRegularExpression viewportRe(
        QStringLiteral("displayId=0,[^\\r\\n]*?logicalFrame=Rect\\(0, 0 - (\\d+), (\\d+)\\)"));
    const QRegularExpressionMatch viewport = viewportRe.match(display.output);
    if (viewport.hasMatch()) {
        const int width = viewport.captured(1).toInt();
        const int height = viewport.captured(2).toInt();
        if (width >= 100 && height >= 100) return QSize(width, height);
    }
    const AdbResult result = run({QStringLiteral("-s"), serial, QStringLiteral("shell"),
                                  QStringLiteral("wm"), QStringLiteral("size")}, 5000);
    const QRegularExpression re(QStringLiteral("(\\d+)x(\\d+)"));
    const QRegularExpressionMatch match = re.match(result.output);
    if (match.hasMatch()) return QSize(match.captured(1).toInt(), match.captured(2).toInt());
    return QSize(1080, 2400);
}

bool AdbClient::tap(const QString& serial, int x, int y) {
    return run({QStringLiteral("-s"), serial, QStringLiteral("shell"), QStringLiteral("input"),
                QStringLiteral("tap"), QString::number(x), QString::number(y)}, 4000).ok;
}

bool AdbClient::doubleTap(const QString& serial, int x, int y) {
    if (!tap(serial, x, y)) return false;
    QThread::msleep(120);
    return tap(serial, x, y);
}

bool AdbClient::touchDown(const QString& serial, int x, int y) {
    const AdbResult result = run({QStringLiteral("-s"), serial, QStringLiteral("shell"),
                                  QStringLiteral("input"), QStringLiteral("motionevent"),
                                  QStringLiteral("DOWN"), QString::number(x), QString::number(y)}, 5000);
    const QString text = result.text().toLower();
    return !text.contains(QStringLiteral("error")) && !text.contains(QStringLiteral("exception"));
}

bool AdbClient::touchUp(const QString& serial, int x, int y) {
    return run({QStringLiteral("-s"), serial, QStringLiteral("shell"), QStringLiteral("input"),
                QStringLiteral("motionevent"), QStringLiteral("UP"), QString::number(x), QString::number(y)}, 5000).ok;
}

}  // namespace projector
