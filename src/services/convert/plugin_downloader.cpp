#include "services/convert/plugin_downloader.h"

#include <QDir>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStorageInfo>

namespace convert {

namespace {

QString describeDownloadError(QNetworkReply* reply) {
    if (reply == nullptr) return QStringLiteral("下载连接意外结束。");
    const QString host = reply->url().host();
    QString reason;
    switch (reply->error()) {
    case QNetworkReply::HostNotFoundError:
        reason = QStringLiteral("域名解析失败，可能是网络断了或 DNS 有问题");
        break;
    case QNetworkReply::ConnectionRefusedError:
        reason = QStringLiteral("对方拒绝连接，下载源可能暂时不可用");
        break;
    case QNetworkReply::RemoteHostClosedError:
        reason = QStringLiteral("下载源中途断开了连接");
        break;
    case QNetworkReply::TimeoutError:
        reason = QStringLiteral("连接超时，网络太慢或下载源没有响应");
        break;
    case QNetworkReply::SslHandshakeFailedError:
        reason = QStringLiteral("HTTPS 证书握手失败，可能是系统时间不对或网络被拦截");
        break;
    case QNetworkReply::TemporaryNetworkFailureError:
        reason = QStringLiteral("网络临时中断");
        break;
    case QNetworkReply::NetworkSessionFailedError:
        reason = QStringLiteral("网络会话建立失败，检查是否联网");
        break;
    case QNetworkReply::ContentNotFoundError:
        reason = QStringLiteral("下载源上没有这个文件");
        break;
    case QNetworkReply::ContentAccessDenied:
        reason = QStringLiteral("下载源拒绝访问");
        break;
    case QNetworkReply::TooManyRedirectsError:
        reason = QStringLiteral("跳转次数太多，下载地址可能失效");
        break;
    default:
        break;
    }
    if (reason.isEmpty()) reason = QStringLiteral("网络请求失败");
    return QStringLiteral("%1（%2，%3）").arg(reason, host, reply->errorString());
}

QString freeSpaceText(qint64 bytes) {
    if (bytes >= 1024LL * 1024 * 1024) return QStringLiteral("%1 GB").arg(bytes / 1024.0 / 1024.0 / 1024.0, 0, 'f', 1);
    return QStringLiteral("%1 MB").arg(bytes / 1024.0 / 1024.0, 0, 'f', 0);
}

} // namespace

PluginDownloader::PluginDownloader(QObject* parent) : QObject(parent) {
    m_manager = new QNetworkAccessManager(this);
}

PluginDownloader::~PluginDownloader() {
    if (m_reply != nullptr) {
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
    }
    if (m_file.isOpen()) m_file.close();
}

bool PluginDownloader::start(const QUrl& url, const QString& targetPath, qint64 expectedBytes) {
    if (m_active) return false;
    if (!url.isValid() || url.scheme() != QStringLiteral("https")) {
        emit finished(false, QStringLiteral("下载地址无效，只支持 HTTPS。"));
        return false;
    }
    m_targetPath = QDir::cleanPath(targetPath);
    m_partialPath = m_targetPath + QStringLiteral(".part");
    const QString directory = QFileInfo(m_targetPath).absolutePath();
    QDir().mkpath(directory);
    m_expectedBytes = expectedBytes;
    if (expectedBytes > 0) {
        QStorageInfo storage(directory);
        if (storage.isValid() && storage.bytesAvailable() >= 0) {
            const qint64 reserve = 64LL * 1024 * 1024;
            if (storage.bytesAvailable() < expectedBytes + reserve) {
                emit finished(false, QStringLiteral("磁盘空间不够：%1 只剩 %2，这个安装包需要 %3（还要留一点余量）。清一下空间，或者到插件中心换个插件目录再试。")
                                            .arg(QDir::toNativeSeparators(directory), freeSpaceText(storage.bytesAvailable()),
                                                 freeSpaceText(expectedBytes)));
                return false;
            }
        }
    }
    // 上次取消或断线留下的 .part 不删；能续传就从断点接着下。
    const QFileInfo partialInfo(m_partialPath);
    m_resumeOffset = partialInfo.exists() ? partialInfo.size() : 0;
    if (m_expectedBytes > 0 && m_resumeOffset >= m_expectedBytes) m_resumeOffset = 0;
    m_file.setFileName(m_partialPath);
    QIODevice::OpenMode openMode = QIODevice::WriteOnly;
    openMode |= m_resumeOffset > 0 ? QIODevice::Append : QIODevice::Truncate;
    if (!m_file.open(openMode)) {
        emit finished(false, QStringLiteral("下载目录写不进去：%1。检查文件夹权限，或者到插件中心换一个目录。")
                                    .arg(QDir::toNativeSeparators(directory)));
        return false;
    }

    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("NaiwaWorkbench/1.0 (+https://github.com/)"));
    request.setTransferTimeout(60000);
    if (m_resumeOffset > 0) {
        request.setRawHeader("Range", QStringLiteral("bytes=%1-").arg(m_resumeOffset).toLatin1());
    }

    m_received = m_resumeOffset;
    m_total = m_expectedBytes;
    m_cancelled = false;
    m_writeFailed = false;
    m_finishedEmitted = false;
    m_active = true;
    m_reply = m_manager->get(request);
    connect(m_reply, &QNetworkReply::readyRead, this, [this] {
        if (m_reply == nullptr || !m_file.isOpen()) return;
        const QByteArray chunk = m_reply->readAll();
        if (chunk.isEmpty()) return;
        if (m_file.write(chunk) != chunk.size()) {
            m_writeFailed = true;
            m_reply->abort();
        }
        m_received = m_file.size();
    });
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
        m_received = qMax(m_resumeOffset + received, m_received);
        m_total = total > 0 ? m_resumeOffset + total : m_expectedBytes;
        emit progress(m_received, m_total);
    });
    connect(m_reply, &QNetworkReply::finished, this, [this] {
        if (m_reply == nullptr || m_finishedEmitted) return;
        m_finishedEmitted = true;
        const QNetworkReply::NetworkError error = m_reply->error();
        const int status = m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString diagnostic = describeDownloadError(m_reply);
        if (m_file.isOpen()) {
            const QByteArray tail = m_reply->readAll();
            if (!tail.isEmpty()) m_file.write(tail);
            m_received = m_file.size();
            m_file.flush();
            m_file.close();
        }
        m_reply->deleteLater();
        m_reply = nullptr;
        m_active = false;

        if (m_writeFailed) {
            emit finished(false, QStringLiteral("下载到一半写不进磁盘：%1。可能是空间满了，或者文件夹没有写权限。")
                                        .arg(QDir::toNativeSeparators(QFileInfo(m_partialPath).absolutePath())));
            return;
        }
        if (m_cancelled) {
            emit finished(false, QStringLiteral("已取消"));
            return;
        }
        if (error == QNetworkReply::OperationCanceledError || error == QNetworkReply::TimeoutError) {
            // 传输超时也会走到 OperationCanceled；这里不能当成用户主动取消。
            emit finished(false, QStringLiteral("连接中断：下载源太久没有发数据（可能是网络断了、太慢，或者被安全软件拦了）"));
            return;
        }
        if (status >= 400) {
            QString reason;
            if (status == 403) reason = QStringLiteral("下载源拒绝访问（HTTP 403）");
            else if (status == 404) reason = QStringLiteral("下载源上找不到这个文件（HTTP 404）");
            else if (status >= 500) reason = QStringLiteral("下载源服务器出错（HTTP %1）").arg(status);
            else reason = QStringLiteral("下载源返回 HTTP %1").arg(status);
            emit finished(false, reason + QStringLiteral("。地址：%1").arg(m_reply == nullptr ? QString() : m_reply->url().toString()));
            return;
        }
        if (error != QNetworkReply::NoError) {
            emit finished(false, QStringLiteral("下载失败：%1").arg(diagnostic));
            return;
        }
        if (m_received <= 0) {
            emit finished(false, QStringLiteral("下载源返回了空文件，可能这个地址已经失效。"));
            return;
        }
        if (m_resumeOffset > 0 && status == 200) {
            emit finished(false, QStringLiteral("下载源不支持断点续传（没有按 Range 返回），已经下载的部分先留着，可以删掉后从头下。"));
            return;
        }
        if (m_total > 0 && m_received < m_total) {
            emit finished(false, QStringLiteral("下载没有完成：只收到 %1 / %2 字节，连接中途断了。")
                                        .arg(m_received).arg(m_total));
            return;
        }
        if (m_expectedBytes > 0 && m_received != m_expectedBytes) {
            emit finished(false, QStringLiteral("下载大小不对：收到 %1 字节，应该是 %2 字节。文件可能不完整，换一个源再试。")
                                        .arg(m_received).arg(m_expectedBytes));
            return;
        }
        QFile::remove(m_targetPath);
        if (!QFile::rename(m_partialPath, m_targetPath)) {
            emit finished(false, QStringLiteral("下载完成，但文件改名失败：%1").arg(m_targetPath));
            return;
        }
        emit finished(true, QString());
    });
    return true;
}

void PluginDownloader::cancel() {
    if (!m_active || m_reply == nullptr) return;
    m_cancelled = true;
    m_reply->abort();
}

void PluginDownloader::finishWithError(const QString& error) {
    if (m_file.isOpen()) m_file.close();
    m_active = false;
    emit finished(false, error);
}

} // namespace convert
