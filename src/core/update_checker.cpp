#include "core/update_checker.h"

#include "core/log.h"
#include "core/version.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QVersionNumber>

namespace {
constexpr auto kApiUrl = "https://api.github.com/repos/SXQT-KING/Naiwa-Windows-Toolkit/releases/latest";
constexpr auto kReleasesUrl = "https://github.com/SXQT-KING/Naiwa-Windows-Toolkit/releases";
} // namespace

UpdateChecker::UpdateChecker(QObject* parent) : QObject(parent) {}

void UpdateChecker::check() {
    if (m_busy) {
        return;
    }
    m_busy = true;
    if (m_network == nullptr) {
        m_network = new QNetworkAccessManager(this);
    }
    // 提醒（网络）：优先走系统代理；代理失败再直连，开不开 VPN 都能查。
    m_network->setProxy(QNetworkProxy(QNetworkProxy::DefaultProxy));
    request(false);
}

void UpdateChecker::request(bool direct) {
    QNetworkRequest req(QUrl(QString::fromLatin1(kApiUrl)));
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("NaiwaWorkbench/%1").arg(QString::fromLatin1(app::VERSION)));
    req.setRawHeader("Accept", "application/vnd.github+json");
    QNetworkReply* reply = m_network->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, direct] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError) {
            if (!direct && status != 404) {
                m_network->setProxy(QNetworkProxy(QNetworkProxy::NoProxy));
                request(true);
                return;
            }
            UpdateInfo info;
            info.error = status == 404 ? QStringLiteral("发布页上还没有版本")
                                       : QStringLiteral("连不上 GitHub（%1）").arg(reply->errorString());
            applog::warn(QStringLiteral("update: 检查失败 proxy=%1 status=%2 error=%3")
                             .arg(direct ? QStringLiteral("no") : QStringLiteral("default"))
                             .arg(status)
                             .arg(reply->errorString()));
            finish(info);
            return;
        }

        const QJsonObject object = QJsonDocument::fromJson(reply->readAll()).object();
        const QString tag = object.value(QStringLiteral("tag_name")).toString();
        if (tag.isEmpty()) {
            UpdateInfo info;
            info.error = QStringLiteral("发布页上还没有版本");
            finish(info);
            return;
        }

        UpdateInfo info;
        info.ok = true;
        info.tag = tag;
        info.version = tag.startsWith(QLatin1Char('v'), Qt::CaseInsensitive) ? tag.mid(1) : tag;
        info.url = object.value(QStringLiteral("html_url")).toString();
        if (info.url.isEmpty()) {
            info.url = QString::fromLatin1(kReleasesUrl);
        }
        info.notes = object.value(QStringLiteral("body")).toString();
        const QJsonArray assets = object.value(QStringLiteral("assets")).toArray();
        for (const QJsonValue& value : assets) {
            const QJsonObject asset = value.toObject();
            UpdateAsset item;
            item.name = asset.value(QStringLiteral("name")).toString();
            item.size = asset.value(QStringLiteral("size")).toVariant().toLongLong();
            item.url = asset.value(QStringLiteral("browser_download_url")).toString();
            item.digest = asset.value(QStringLiteral("digest")).toString();
            if (!item.name.isEmpty() && !item.url.isEmpty()) info.assets.append(item);
        }
        const QVersionNumber latest = QVersionNumber::fromString(info.version);
        const QVersionNumber current = QVersionNumber::fromString(QString::fromLatin1(app::VERSION));
        info.newer = !latest.isNull() && latest > current;
        applog::info(QStringLiteral("update: 最新 %1，当前 %2，%3")
                         .arg(info.tag, QString::fromLatin1(app::VERSION),
                              info.newer ? QStringLiteral("有新版本") : QStringLiteral("已是最新")));
        finish(info);
    });
}

void UpdateChecker::finish(UpdateInfo info) {
    m_busy = false;
    emit finished(info);
}
