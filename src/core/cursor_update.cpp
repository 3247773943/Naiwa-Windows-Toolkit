#include "core/cursor_update.h"

#include "core/cursor_theme.h"

#include "core/log.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrl>
#include <QVersionNumber>

CursorUpdater::CursorUpdater(QObject* parent)
    : QObject(parent) {
    // 提醒（Qt）：默认走系统代理，代理失败再直连重试。
    // 不能强制 NoProxy：用户开 VPN 时系统代理才是能出网的那条路。
    m_network.setProxy(QNetworkProxy(QNetworkProxy::DefaultProxy));
    m_direct.setProxy(QNetworkProxy(QNetworkProxy::NoProxy));
}

void CursorUpdater::check() {
    if (m_busy) {
        return;
    }
    m_busy = true;
    requestApi(false);
}

void CursorUpdater::finishWithTag(const QString& tag, const QString& url, const QString& fallbackMessage) {
    m_busy = false;

    QString latest = tag;
    if (latest.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
        latest.remove(0, 1);
    }
    const QVersionNumber remote = QVersionNumber::fromString(latest);
    const QVersionNumber local = QVersionNumber::fromString(QString::fromLatin1(cursor_theme::VERSION));
    QString message;
    if (remote.isNull()) {
        message = fallbackMessage.isEmpty()
            ? QStringLiteral("上游版本号读不出来，可以点“打开上游仓库”自己看看。")
            : fallbackMessage;
        emit finished(false, QString(), QString(), message);
        return;
    }
    if (remote > local) {
        message = QStringLiteral("上游已更新到 v%1，当前内置 v%2。")
                      .arg(latest, QString::fromLatin1(cursor_theme::VERSION));
    } else {
        message = QStringLiteral("已是最新内置版本 v%1。").arg(QString::fromLatin1(cursor_theme::VERSION));
    }
    emit finished(true, latest, url, message);
}

void CursorUpdater::requestApi(bool direct) {
    QNetworkAccessManager* network = direct ? &m_direct : &m_network;
    QNetworkRequest request(QUrl(QStringLiteral(
        "https://api.github.com/repos/WUCEYWE/naiwa-cursors/releases/latest")));
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("NaiwaWorkbench/%1").arg(cursor_theme::VERSION));
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setTransferTimeout(12000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);

    QNetworkReply* reply = network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, direct] {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() == QNetworkReply::NoError) {
            const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
            reply->deleteLater();
            finishWithTag(root.value(QStringLiteral("tag_name")).toString(),
                          root.value(QStringLiteral("html_url")).toString(), QString());
            return;
        }

        const QString apiMessage = status == 404
            ? QStringLiteral("上游还没有发布版本。")
            : QStringLiteral("检查失败：%1").arg(reply->errorString());
        applog::warn(QStringLiteral("cursor update: API 检查失败 proxy=%1 status=%2 error=%3")
                         .arg(direct ? QStringLiteral("direct") : QStringLiteral("system"))
                         .arg(status)
                         .arg(reply->errorString()));
        reply->deleteLater();

        // 提醒（网络）：先让系统代理试；代理被 VPN/公司网络拦了，再退回直连。
        if (!direct) {
            requestApi(true);
            return;
        }

        // 提醒（Qt）：API 被限流或代理拦了时，退回 releases/latest 的跳转地址；不解析整页 HTML。
        requestPage(false, apiMessage);
    });
}

void CursorUpdater::requestPage(bool direct, const QString& apiMessage) {
    QNetworkAccessManager* network = direct ? &m_direct : &m_network;
    QNetworkRequest page(QUrl(QStringLiteral(
        "https://github.com/WUCEYWE/naiwa-cursors/releases/latest")));
    page.setHeader(QNetworkRequest::UserAgentHeader,
                   QStringLiteral("NaiwaWorkbench/%1").arg(cursor_theme::VERSION));
    page.setTransferTimeout(12000);
    page.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                       QNetworkRequest::NoLessSafeRedirectPolicy);

    QNetworkReply* html = network->get(page);
    connect(html, &QNetworkReply::finished, this, [this, html, direct, apiMessage] {
        if (html->error() != QNetworkReply::NoError) {
            const QString error = html->errorString();
            applog::warn(QStringLiteral("cursor update: 页面回退失败 proxy=%1 error=%2")
                             .arg(direct ? QStringLiteral("direct") : QStringLiteral("system"))
                             .arg(error));
            html->deleteLater();
            if (!direct) {
                requestPage(true, apiMessage);
                return;
            }
            m_busy = false;
            emit finished(false, QString(), QString(), apiMessage);
            return;
        }

        QString tag;
        const QRegularExpression tagPattern(QStringLiteral("/releases/tag/([^/?#]+)"));
        const QRegularExpressionMatch match = tagPattern.match(html->url().toString());
        if (match.hasMatch()) {
            tag = match.captured(1);
        }
        if (tag.isEmpty()) {
            const QString body = QString::fromUtf8(html->readAll());
            const QRegularExpressionMatch bodyMatch = tagPattern.match(body);
            if (bodyMatch.hasMatch()) {
                tag = bodyMatch.captured(1);
            }
        }
        const QString url = html->url().toString();
        html->deleteLater();
        finishWithTag(tag, url,
                      apiMessage + QStringLiteral("（也可以点“打开上游仓库”自己看）"));
    });
}
