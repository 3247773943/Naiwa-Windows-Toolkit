// 备忘：校园网流程照 Python 版：连开放 Wi-Fi → 探测外网 → 同一 Cookie 会话预热门户 → POST 认证 → 轮询拨号。
#include "services/campus.h"

#include "core/config.h"
#include "core/dpapi.h"
#include "core/log.h"
#include "core/paths.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkAccessManager>
#include <QNetworkCookieJar>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QThread>
#include <QTimer>
#include <QUdpSocket>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

#include <windows.h>
#include <iphlpapi.h>

namespace campus {
namespace {

constexpr const char* kLoginPath = "/api/portal/webauth";
constexpr const char* kUserAgent =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
    "(KHTML, like Gecko) Chrome/124.0 Safari/537.36";
constexpr int kWifiWaitS = 90;
constexpr int kDialWaitS = 60;
constexpr int kDialPollS = 5;
constexpr int kHttpTimeoutS = 8;
constexpr int kPortalWarmTimeoutS = 12;
constexpr int kLogMaxLines = 500;

const QStringList& detectUrls() {
    static const QStringList urls = {
        QStringLiteral("http://www.msftconnecttest.com/connecttest.txt"),
        QStringLiteral("http://edge-http.microsoft.com/captiveportal/generate_204"),
        QStringLiteral("http://www.baidu.com"),
    };
    return urls;
}

QString nowText() { return QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")); }

QString decodeProcessOutput(const QByteArray& raw) {
    if (raw.isEmpty()) return {};
    const QString local = QString::fromLocal8Bit(raw);
    if (!local.contains(QChar(0xFFFD))) return local;
    return QString::fromUtf8(raw);
}

int runCommand(const QStringList& args, int timeoutMs, QString* output) {
    if (args.isEmpty()) return -1;
    QProcess process;
    process.setProgram(args.value(0));
    process.setArguments(args.mid(1));
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* arguments) {
        arguments->flags |= CREATE_NO_WINDOW;
    });
    process.start();
    if (!process.waitForStarted(5000)) {
        if (output != nullptr) *output = QStringLiteral("启动命令失败");
        return -1;
    }
    if (!process.waitForFinished(timeoutMs)) {
        process.kill();
        process.waitForFinished(2000);
        if (output != nullptr) *output = QStringLiteral("命令超时");
        return -1;
    }
    if (output != nullptr) *output = decodeProcessOutput(process.readAllStandardOutput());
    return process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
}

QString firstMacAddress() {
    ULONG size = 0;
    if (GetAdaptersInfo(nullptr, &size) != ERROR_BUFFER_OVERFLOW || size == 0) return {};
    QByteArray buffer(static_cast<int>(size), 0);
    auto* info = reinterpret_cast<IP_ADAPTER_INFO*>(buffer.data());
    if (GetAdaptersInfo(info, &size) != NO_ERROR) return {};
    for (IP_ADAPTER_INFO* item = info; item != nullptr; item = item->Next) {
        if (item->AddressLength != 6) continue;
        QStringList parts;
        for (int i = 0; i < 6; ++i) parts << QStringLiteral("%1").arg(item->Address[i], 2, 16, QLatin1Char('0'));
        return parts.join(QLatin1Char(':')).toLower();
    }
    return {};
}

QString xmlEscape(const QString& text) {
    QString out = text;
    out.replace(QLatin1Char('&'), QStringLiteral("&amp;"));
    out.replace(QLatin1Char('<'), QStringLiteral("&lt;"));
    out.replace(QLatin1Char('>'), QStringLiteral("&gt;"));
    out.replace(QLatin1Char('"'), QStringLiteral("&quot;"));
    return out;
}

struct HttpResponse {
    int status = 0;
    QByteArray body;
    QString error;
    QString location;
    QUrl finalUrl;
    bool timedOut = false;
};

QNetworkRequest makeRequest(const QUrl& url, bool followRedirects) {
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(kUserAgent));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         followRedirects ? QNetworkRequest::NoLessSafeRedirectPolicy
                                         : QNetworkRequest::ManualRedirectPolicy);
    return request;
}

HttpResponse waitReply(QNetworkReply* reply, QNetworkAccessManager& manager, int timeoutMs, int maxBytes) {
    Q_UNUSED(manager);
    HttpResponse response;
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
        if (!reply->isFinished()) reply->abort();
        loop.quit();
    });
    timer.start(timeoutMs);
    loop.exec();
    response.timedOut = !reply->isFinished();
    response.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    response.finalUrl = reply->url();
    response.location = QString::fromLatin1(reply->rawHeader("Location"));
    if (response.timedOut) {
        response.error = QStringLiteral("连接超时");
    } else {
        response.error = reply->error() == QNetworkReply::NoError ? QString()
                                                                  : reply->errorString();
        response.body = reply->read(maxBytes);
    }
    reply->deleteLater();
    return response;
}

HttpResponse httpGet(QNetworkAccessManager& manager, const QUrl& url, int timeoutMs,
                     int maxBytes, bool followRedirects) {
    QNetworkReply* reply = manager.get(makeRequest(url, followRedirects));
    return waitReply(reply, manager, timeoutMs, maxBytes);
}

HttpResponse httpPost(QNetworkAccessManager& manager, const QUrl& url, const QByteArray& body,
                      int timeoutMs, int maxBytes) {
    QNetworkRequest request = makeRequest(url, true);
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/x-www-form-urlencoded; charset=UTF-8"));
    QNetworkReply* reply = manager.post(request, body);
    return waitReply(reply, manager, timeoutMs, maxBytes);
}

QString friendlyNetworkError(const HttpResponse& response) {
    if (response.timedOut) return QStringLiteral("连接超时");
    return response.error.isEmpty() ? QStringLiteral("网络错误") : response.error;
}

QString buildLoginBody(const QString& portalUrl, const Portal& portal, const QString& password) {
    QUrlQuery input{QUrl(portalUrl)};
    QUrlQuery output;
    QSet<QString> keys;
    const auto items = input.queryItems(QUrl::FullyDecoded);
    for (const auto& item : items) {
        if (item.second.isEmpty()) continue;
        output.addQueryItem(item.first, item.second);
        keys.insert(item.first);
    }
    if (!keys.contains(QStringLiteral("mac"))) {
        const QString mac = wifiStatus().mac;
        if (!mac.isEmpty()) output.addQueryItem(QStringLiteral("mac"), mac);
    }
    if (!keys.contains(QStringLiteral("wlanuserip"))) {
        const QString ip = localIp();
        if (!ip.isEmpty()) output.addQueryItem(QStringLiteral("wlanuserip"), ip);
    }
    output.addQueryItem(QStringLiteral("userId"), portal.account);
    output.addQueryItem(QStringLiteral("passwd"), password);
    output.addQueryItem(QStringLiteral("loginMode"), QStringLiteral("password"));
    output.addQueryItem(QStringLiteral("recordTerminalMac"), QStringLiteral("N"));
    QString encoded = output.query(QUrl::FullyEncoded);
    encoded.replace(QStringLiteral("%20"), QStringLiteral("+"));
    return encoded;
}

QJsonObject objectFromText(const QString& text) {
    QJsonParseError error{};
    const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) return {};
    return doc.object();
}

}  // namespace

QString builtinPortalId() { return QStringLiteral("swcvc"); }

QVector<Portal> defaultPortals() {
    Portal portal;
    portal.id = builtinPortalId();
    portal.name = QStringLiteral("四川水利职业技术学院");
    portal.baseUrl = QStringLiteral("https://sfrz.swcvc.edu.cn");
    portal.builtin = true;
    return {portal};
}

QVector<Portal> loadPortals(const Config& config) {
    QVector<Portal> portals;
    const QString raw = config.getString(QStringLiteral("campus.portals")).trimmed();
    if (!raw.isEmpty()) {
        QJsonParseError error{};
        const QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8(), &error);
        if (error.error == QJsonParseError::NoError && doc.isArray()) {
            for (const QJsonValue& value : doc.array()) {
                if (!value.isObject()) continue;
                const QJsonObject item = value.toObject();
                Portal portal;
                portal.id = item.value(QStringLiteral("id")).toString().trimmed();
                portal.name = item.value(QStringLiteral("name")).toString().trimmed();
                portal.baseUrl = item.value(QStringLiteral("base_url")).toString().trimmed();
                if (portal.id.isEmpty() || portal.name.isEmpty() || portal.baseUrl.isEmpty()) continue;
                portal.builtin = item.value(QStringLiteral("builtin")).toBool();
                portal.ssid = item.value(QStringLiteral("ssid")).toString();
                portal.account = item.value(QStringLiteral("account")).toString();
                portal.password = item.value(QStringLiteral("password")).toString();
                portal.encrypted = item.value(QStringLiteral("encrypted")).toBool();
                portals << portal;
            }
        }
    }
    bool hasBuiltin = false;
    for (const Portal& portal : portals) {
        if (portal.id == builtinPortalId()) hasBuiltin = true;
    }
    if (!hasBuiltin) portals.prepend(defaultPortals().first());
    for (Portal& portal : portals) {
        if (portal.id == builtinPortalId()) portal.builtin = true;
    }
    return portals;
}

bool savePortals(Config* config, const QVector<Portal>& portals) {
    if (config == nullptr) return false;
    QJsonArray array;
    for (const Portal& portal : portals) {
        QJsonObject item;
        item.insert(QStringLiteral("id"), portal.id);
        item.insert(QStringLiteral("name"), portal.name);
        item.insert(QStringLiteral("base_url"), portal.baseUrl);
        item.insert(QStringLiteral("builtin"), portal.builtin);
        item.insert(QStringLiteral("ssid"), portal.ssid);
        item.insert(QStringLiteral("account"), portal.account);
        item.insert(QStringLiteral("password"), portal.password);
        item.insert(QStringLiteral("encrypted"), portal.encrypted);
        array.append(item);
    }
    const QString json = QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
    config->set(QStringLiteral("campus.portals"), json);
    config->save();
    return true;
}

Portal currentPortal(const Config& config) {
    const QVector<Portal> portals = loadPortals(config);
    const QString id = config.getString(QStringLiteral("campus.portal_id")).trimmed();
    for (const Portal& portal : portals) {
        if (portal.id == id) return portal;
    }
    return portals.isEmpty() ? defaultPortals().first() : portals.first();
}

bool selectPortal(Config* config, const QString& portalId) {
    if (config == nullptr) return false;
    for (const Portal& portal : loadPortals(*config)) {
        if (portal.id != portalId) continue;
        config->set(QStringLiteral("campus.portal_id"), portalId);
        config->save();
        return true;
    }
    return false;
}

QString newPortalId() {
    return QStringLiteral("custom-") + QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
}

bool credentialReady(const Portal& portal) {
    return !portal.account.trimmed().isEmpty() && !portal.password.trimmed().isEmpty();
}

bool autoLoginReady(const Config& config) {
    return config.getBool(QStringLiteral("campus.auto_login")) && credentialReady(currentPortal(config));
}

QString getPassword(const Portal& portal, QString* error) {
    const QString raw = portal.password;
    if (raw.isEmpty()) return {};
    if (!portal.encrypted) return raw;
    QString localError;
    const QString plain = dpapi::unprotect(raw, &localError);
    if (plain.isEmpty() && !localError.isEmpty()) {
        if (error != nullptr) *error = localError;
        logger::warn("campus", QStringLiteral("校园网密码解密失败（请重新填写）：%1").arg(localError));
        appendLog(QStringLiteral("校园网密码解密失败，请重新填写密码"));
        return {};
    }
    return plain;
}

bool setPassword(Portal* portal, const QString& password, bool encrypted, QString* error) {
    if (portal == nullptr) return false;
    if (encrypted) {
        QString localError;
        const QString cipher = dpapi::protect(password, &localError);
        if (cipher.isEmpty()) {
            if (error != nullptr) *error = localError;
            return false;
        }
        portal->password = cipher;
        portal->encrypted = true;
        return true;
    }
    portal->password = password;
    portal->encrypted = false;
    return true;
}

WifiStatus parseWifiOutput(const QString& text) {
    WifiStatus status;
    static const QRegularExpression ssidRe(
        QStringLiteral("^\\s*SSID\\s*:\\s*(.+?)\\s*$"),
        QRegularExpression::MultilineOption | QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression macRe(
        QStringLiteral("(?:物理地址|Physical address)\\s*:\\s*([0-9a-fA-F:\\-]{17})"),
        QRegularExpression::CaseInsensitiveOption);
    const auto ssidMatch = ssidRe.match(text);
    if (ssidMatch.hasMatch()) status.ssid = ssidMatch.captured(1).trimmed();
    const auto macMatch = macRe.match(text);
    if (macMatch.hasMatch()) {
        QString mac = macMatch.captured(1);
        mac.replace(QLatin1Char('-'), QLatin1Char(':'));
        status.mac = mac.toLower();
    }
    status.connected = !status.ssid.isEmpty();
    return status;
}

WifiStatus wifiStatus() {
    QString output;
    runCommand({QStringLiteral("netsh"), QStringLiteral("wlan"), QStringLiteral("show"),
                QStringLiteral("interfaces")}, 15000, &output);
    WifiStatus status = parseWifiOutput(output);
    if (status.mac.isEmpty()) status.mac = firstMacAddress();
    return status;
}

QString localIp() {
    QUdpSocket socket;
    socket.connectToHost(QHostAddress(QStringLiteral("8.8.8.8")), 80);
    if (!socket.waitForConnected(500)) return {};
    return socket.localAddress().toString();
}

QString openProfileXml(const QString& ssid) {
    const QString name = xmlEscape(ssid);
    return QStringLiteral(
               "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               "<WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\">\n"
               "  <name>%1</name>\n"
               "  <SSIDConfig>\n"
               "    <SSID><name>%1</name></SSID>\n"
               "  </SSIDConfig>\n"
               "  <connectionType>ESS</connectionType>\n"
               "  <connectionMode>auto</connectionMode>\n"
               "  <MSM>\n"
               "    <security>\n"
               "      <authEncryption>\n"
               "        <authentication>open</authentication>\n"
               "        <encryption>none</encryption>\n"
               "        <useOneX>false</useOneX>\n"
               "      </authEncryption>\n"
               "    </security>\n"
               "  </MSM>\n"
               "</WLANProfile>\n")
        .arg(name);
}

bool profileExists(const QString& ssid) {
    if (ssid.trimmed().isEmpty()) return false;
    QString output;
    runCommand({QStringLiteral("netsh"), QStringLiteral("wlan"), QStringLiteral("show"),
                QStringLiteral("profiles")}, 15000, &output);
    return output.contains(QStringLiteral(": %1").arg(ssid)) ||
           output.contains(QStringLiteral(":%1").arg(ssid));
}

bool createOpenProfile(const QString& ssid) {
    if (ssid.trimmed().isEmpty()) return false;
    const QString path = QDir::tempPath() + QStringLiteral("/jsq-wlan-") +
                         QUuid::createUuid().toString(QUuid::WithoutBraces).left(8) + QStringLiteral(".xml");
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    file.write(openProfileXml(ssid).toUtf8());
    file.close();
    QString output;
    const int code = runCommand({QStringLiteral("netsh"), QStringLiteral("wlan"), QStringLiteral("add"),
                                 QStringLiteral("profile"), QStringLiteral("filename=") + path,
                                 QStringLiteral("user=current")}, 20000, &output);
    QFile::remove(path);
    if (code != 0) {
        logger::warn("campus", QStringLiteral("创建开放网络配置失败：%1").arg(output.left(200)));
        appendLog(QStringLiteral("创建开放网络配置失败（SSID=%1）").arg(ssid));
        return false;
    }
    appendLog(QStringLiteral("已创建开放网络配置：%1").arg(ssid));
    return true;
}

bool connectWifi(const QString& ssid, int timeoutS, ProgressFn progress, QString* error) {
    const QString target = ssid.trimmed();
    if (target.isEmpty()) return true;
    const WifiStatus current = wifiStatus();
    if (current.ssid == target) return true;
    if (progress) progress(QStringLiteral("正在连接 Wi-Fi：%1").arg(target));
    appendLog(QStringLiteral("尝试连接 Wi-Fi：%1（当前：%2）")
                  .arg(target, current.ssid.isEmpty() ? QStringLiteral("未连接") : current.ssid));
    if (!profileExists(target)) {
        if (progress) progress(QStringLiteral("系统里没有 %1 的配置，正在创建开放网络配置…").arg(target));
        createOpenProfile(target);
    }
    QString output;
    const int code = runCommand({QStringLiteral("netsh"), QStringLiteral("wlan"), QStringLiteral("connect"),
                                 QStringLiteral("name=") + target, QStringLiteral("ssid=") + target},
                                25000, &output);
    if (code != 0) {
        const QString message = QStringLiteral("连接 Wi-Fi 失败：%1").arg(output.trimmed().left(120));
        if (error != nullptr) *error = message;
        appendLog(message);
        return false;
    }
    QElapsedTimer clock;
    clock.start();
    const int limitMs = qMax(10, timeoutS) * 1000;
    while (clock.elapsed() < limitMs) {
        QThread::msleep(2000);
        if (wifiStatus().ssid == target) {
            appendLog(QStringLiteral("Wi-Fi 已连接：%1").arg(target));
            return true;
        }
        if (progress) progress(QStringLiteral("等待 Wi-Fi 就绪：%1").arg(target));
    }
    const QString message = QStringLiteral("等待 %1 超时（%2 秒）").arg(target).arg(timeoutS);
    if (error != nullptr) *error = message;
    appendLog(message);
    return false;
}

bool waitForWifi(int timeoutS, ProgressFn progress, QString* ssid, QString* error) {
    WifiStatus status = wifiStatus();
    if (status.connected) {
        if (ssid != nullptr) *ssid = status.ssid;
        return true;
    }
    if (progress) progress(QStringLiteral("等待 Wi-Fi 连接…"));
    QElapsedTimer clock;
    clock.start();
    const int limitMs = qMax(10, timeoutS) * 1000;
    while (clock.elapsed() < limitMs) {
        QThread::msleep(2000);
        status = wifiStatus();
        if (status.connected) {
            if (ssid != nullptr) *ssid = status.ssid;
            appendLog(QStringLiteral("Wi-Fi 已就绪：%1").arg(status.ssid));
            return true;
        }
        if (progress) progress(QStringLiteral("等待 Wi-Fi 连接…"));
    }
    if (error != nullptr) *error = QStringLiteral("等待 %1 秒仍未连上 Wi-Fi").arg(timeoutS);
    return false;
}

ProbeResult probeOnline(int timeoutMs) {
    ProbeResult result;
    QNetworkAccessManager manager;
    for (const QString& urlText : detectUrls()) {
        const QUrl url(urlText);
        const HttpResponse response = httpGet(manager, url, timeoutMs, 4096, false);
        if (response.status >= 300 && response.status < 400) {
            if (!response.location.trimmed().isEmpty()) {
                result.portalUrl = url.resolved(QUrl(response.location)).toString();
                return result;
            }
            continue;
        }
        if (response.status == 200) {
            if (response.body.contains("Microsoft Connect Test")) {
                result.online = true;
                return result;
            }
            if (url.host().contains(QStringLiteral("baidu")) && !response.body.isEmpty()) {
                result.online = true;
                return result;
            }
        }
        if (response.status == 204) {
            result.online = true;
            return result;
        }
    }
    return result;
}

LoginResult login(const Portal& portal, const QString& portalUrl, int dialTimeoutS, ProgressFn progress) {
    LoginResult result;
    result.portal = portal.name;
    const QString base = portal.baseUrl.trimmed().endsWith(QLatin1Char('/'))
                             ? portal.baseUrl.trimmed().left(portal.baseUrl.trimmed().size() - 1)
                             : portal.baseUrl.trimmed();
    if (base.isEmpty()) {
        result.message = QStringLiteral("门户地址为空");
        return result;
    }
    if (!credentialReady(portal)) {
        result.message = QStringLiteral("请先填写账号密码");
        return result;
    }
    if (portalUrl.trimmed().isEmpty()) {
        result.message = QStringLiteral("未检测到认证门户跳转（可能当前不在校园网）");
        return result;
    }
    QString passwordError;
    const QString password = getPassword(portal, &passwordError);
    if (password.isEmpty() && !passwordError.isEmpty()) {
        result.message = QStringLiteral("校园网密码解密失败，请重新填写密码");
        return result;
    }
    const QString body = buildLoginBody(portalUrl, portal, password);
    appendLog(QStringLiteral("检测到未认证，正在登录（门户 %1）").arg(base));

    QNetworkAccessManager session;
    session.setCookieJar(new QNetworkCookieJar(&session));
    const HttpResponse warm = httpGet(session, QUrl(portalUrl), kPortalWarmTimeoutS * 1000, 2048, true);
    if (warm.status > 0 && warm.status < 400) {
        appendLog(QStringLiteral("已建立门户会话（预热登录页）"));
    } else {
        appendLog(QStringLiteral("门户页预热异常（继续尝试）：%1").arg(friendlyNetworkError(warm)));
    }
    if (progress) progress(QStringLiteral("正在提交登录…"));

    const HttpResponse post = httpPost(session, QUrl(base + QString::fromLatin1(kLoginPath)),
                                       body.toUtf8(), 15000, 32768);
    if (post.status <= 0) {
        result.message = QStringLiteral("登录请求失败：%1").arg(friendlyNetworkError(post));
        appendLog(result.message);
        return result;
    }
    appendLog(QStringLiteral("登录接口 HTTP %1").arg(post.status));
    const QJsonObject data = objectFromText(QString::fromUtf8(post.body));
    if (data.isEmpty()) {
        appendLog(QStringLiteral("登录接口返回的不是 JSON"));
        result.message = QStringLiteral("登录接口返回格式异常（门户可能改版了）");
        return result;
    }
    const QJsonObject payload = data.value(QStringLiteral("result")).toObject();
    QString message = payload.value(QStringLiteral("message")).toString().trimmed();
    if (message.isEmpty()) message = data.value(QStringLiteral("message")).toString().trimmed();
    const QString redirect = payload.value(QStringLiteral("redirect")).toString().trimmed();
    const QString redirectType = payload.value(QStringLiteral("redirectType")).toString();
    const bool accepted = data.value(QStringLiteral("success")).toBool() &&
                          ((redirectType == QStringLiteral("auth") || redirectType == QStringLiteral("none")) ||
                           !payload.value(QStringLiteral("accountId")).toVariant().toString().isEmpty() ||
                           message.contains(QStringLiteral("已在线")));
    if (!accepted) {
        result.message = message.isEmpty()
                             ? QStringLiteral("门户拒绝了这次登录（账号密码或在线状态问题）")
                             : message;
        appendLog(QStringLiteral("登录失败：%1").arg(result.message));
        return result;
    }
    if (message.contains(QStringLiteral("已在线"))) {
        result.ok = true;
        result.message = QStringLiteral("当前已在线上");
        appendLog(QStringLiteral("门户提示已在线上（%1）").arg(message));
        return result;
    }
    if (progress) progress(QStringLiteral("登录已提交，等待网络拨号…"));
    if (!redirect.isEmpty()) {
        const QString target = redirect.startsWith(QStringLiteral("http")) ? redirect : base + redirect;
        const HttpResponse followed = httpGet(session, QUrl(target), 12000, 2048, true);
        if (followed.status > 0) appendLog(QStringLiteral("已跟随门户跳转"));
        else appendLog(QStringLiteral("跟随门户跳转异常（可忽略）：%1").arg(friendlyNetworkError(followed)));
    }
    QElapsedTimer clock;
    clock.start();
    int checked = 0;
    while (clock.elapsed() < qMax(3, dialTimeoutS) * 1000) {
        QThread::msleep(kDialPollS * 1000);
        checked += kDialPollS;
        if (probeOnline().online) {
            result.ok = true;
            result.message = QStringLiteral("登录成功，外网已通（等待 %1s）").arg(checked);
            appendLog(QStringLiteral("登录成功，外网已通（等待 %1s）").arg(checked));
            return result;
        }
        if (progress) progress(QStringLiteral("等待拨号完成…（%1s）").arg(checked));
    }
    result.message = QStringLiteral("登录已提交，但 %1 秒内外网仍未通").arg(dialTimeoutS);
    appendLog(QStringLiteral("登录已提交，但等待拨号超时"));
    return result;
}

QJsonObject LoginResult::toJson() const {
    QJsonObject object;
    object.insert(QStringLiteral("ok"), ok);
    object.insert(QStringLiteral("message"), message);
    object.insert(QStringLiteral("portal"), portal);
    object.insert(QStringLiteral("ssid"), ssid);
    object.insert(QStringLiteral("manual"), manual);
    object.insert(QStringLiteral("time"), time);
    object.insert(QStringLiteral("cost_s"), costS);
    return object;
}

LoginResult runOnce(Config* config, bool manual, ProgressFn progress) {
    LoginResult result;
    result.manual = manual;
    if (config == nullptr) {
        result.message = QStringLiteral("配置未初始化");
        return result;
    }
    QElapsedTimer clock;
    clock.start();
    const Portal portal = currentPortal(*config);
    result.portal = portal.name;
    result.ssid = wifiStatus().ssid;
    if (!credentialReady(portal)) {
        result.message = QStringLiteral("请在「连接校园网」窗口里填写账号密码");
    } else {
        const QString targetSsid = portal.ssid.trimmed();
        if (!targetSsid.isEmpty()) {
            QString error;
            if (!connectWifi(targetSsid, kWifiWaitS, progress, &error)) result.message = error;
        }
        if (result.message.isEmpty()) {
            WifiStatus status = wifiStatus();
            result.ssid = status.ssid;
            if (!status.connected && targetSsid.isEmpty()) {
                QString error;
                QString ssid;
                if (!waitForWifi(kWifiWaitS, progress, &ssid, &error)) {
                    result.message = QStringLiteral("%1（可填写校园 WiFi 名称自动连接）").arg(error);
                } else {
                    result.ssid = ssid;
                    const ProbeResult probe = probeOnline();
                    if (probe.online) {
                        result.ok = true;
                        result.message = QStringLiteral("外网已通，无需登录");
                    } else {
                        const LoginResult loginResult = login(portal, probe.portalUrl, kDialWaitS, progress);
                        result.ok = loginResult.ok;
                        result.message = loginResult.message;
                    }
                }
            } else {
                const ProbeResult probe = probeOnline();
                if (probe.online) {
                    result.ok = true;
                    result.message = QStringLiteral("外网已通，无需登录");
                } else {
                    const LoginResult loginResult = login(portal, probe.portalUrl, kDialWaitS, progress);
                    result.ok = loginResult.ok;
                    result.message = loginResult.message;
                }
            }
        }
    }
    result.costS = clock.elapsed() / 1000.0;
    result.time = nowText();
    const QString mode = manual ? QStringLiteral("手动") : QStringLiteral("开机自动");
    appendLog(QStringLiteral("%1登录结果：%2——%3（SSID=%4，耗时 %5s）")
                  .arg(mode, result.ok ? QStringLiteral("成功") : QStringLiteral("失败"), result.message,
                       result.ssid.isEmpty() ? QStringLiteral("未连接") : result.ssid)
                  .arg(result.costS, 0, 'f', 1));
    config->set(QStringLiteral("campus.last_result"),
                QString::fromUtf8(QJsonDocument(result.toJson()).toJson(QJsonDocument::Compact)));
    config->save();
    return result;
}

QJsonObject lastResult(const Config& config) {
    const QString raw = config.getString(QStringLiteral("campus.last_result")).trimmed();
    if (raw.isEmpty()) return {};
    return objectFromText(raw);
}

QString logPath() { return paths::logDir() + QStringLiteral("/campus_net.log"); }

QStringList readLog(int limit) {
    QFile file(logPath());
    if (!file.open(QIODevice::ReadOnly)) return {};
    const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    return lines.mid(qMax(0, lines.size() - qMax(1, limit)));
}

void appendLog(const QString& message) {
    static QMutex mutex;
    QMutexLocker locker(&mutex);
    QDir().mkpath(paths::logDir());
    QFile file(logPath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) return;
    file.write(QStringLiteral("[%1] %2\n").arg(nowText(), message).toUtf8());
    file.close();
    QFile readBack(logPath());
    if (!readBack.open(QIODevice::ReadOnly)) return;
    QStringList lines = QString::fromUtf8(readBack.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    readBack.close();
    if (lines.size() <= kLogMaxLines) return;
    lines = lines.mid(lines.size() - kLogMaxLines);
    QFile trimmed(logPath());
    if (!trimmed.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
    trimmed.write((lines.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8());
}

bool clearLog() {
    QFile file(logPath());
    if (!file.exists()) return true;
    return file.remove();
}

}  // namespace campus
