#include "services/clip_listener.h"

#include "core/clip_store.h"
#include "core/config.h"
#include "core/log.h"

#include <QBuffer>
#include <QClipboard>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QImage>
#include <QMimeData>
#include <QTimer>
#include <QUrl>

#include <windows.h>

namespace {

constexpr int kDebounceMs = 120;
constexpr int kSelfWriteWindowMs = 2000;
constexpr qint64 kMaxImageBytes = 20 * 1024 * 1024;

QString processNameOf(DWORD pid)
{
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process == nullptr) {
        return QString();
    }
    wchar_t buffer[1024] = {};
    DWORD size = static_cast<DWORD>(sizeof(buffer) / sizeof(buffer[0]));
    QString name;
    if (QueryFullProcessImageNameW(process, 0, buffer, &size)) {
        name = QFileInfo(QString::fromWCharArray(buffer, static_cast<int>(size))).fileName();
    }
    CloseHandle(process);
    return name;
}

}  // namespace

ClipListener::ClipListener(ClipStore* store, Config* config, QObject* parent)
    : QObject(parent)
    , m_store(store)
    , m_config(config)
    , m_debounce(new QTimer(this))
{
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(kDebounceMs);
    connect(m_debounce, &QTimer::timeout, this, &ClipListener::capture);
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, [this]() {
        if (m_running) {
            m_debounce->start();
        }
    });
    if (m_config != nullptr) {
        connect(m_config, &Config::changed, this, [this](const QString& key) {
            if (key == QLatin1String("clip.enabled") || key == QLatin1String("clip.max_items")
                || key == QLatin1String("clip.capture_images") || key == QLatin1String("clip.capture_files")
                || key == QLatin1String("clip.mark_sensitive")) {
                applyConfig();
            }
        });
    }
    applyConfig();
}

void ClipListener::applyConfig()
{
    if (m_config == nullptr) {
        return;
    }
    if (m_store != nullptr) {
        m_store->setLimits(m_config->getInt(QStringLiteral("clip.max_items")),
                           m_config->getBool(QStringLiteral("clip.mark_sensitive")));
    }
    const bool enabled = m_config->getBool(QStringLiteral("clip.enabled"));
    if (enabled && !m_running) {
        start();
    } else if (!enabled && m_running) {
        stop();
    }
}

void ClipListener::start()
{
    if (m_running) {
        return;
    }
    m_running = true;
    logger::info(QStringLiteral("clip"), QStringLiteral("剪贴板监听已启动（去抖 %1 ms）").arg(kDebounceMs));
}

void ClipListener::stop()
{
    if (!m_running) {
        return;
    }
    m_running = false;
    m_debounce->stop();
    logger::info(QStringLiteral("clip"), QStringLiteral("剪贴板监听已停止"));
}

void ClipListener::markSelfWrite(const QString& text)
{
    m_selfWrite = text;
    m_selfWriteClock.start();
}

QString ClipListener::selfWriteGuardHit(const QString& text)
{
    if (m_selfWrite.isEmpty()) {
        return QString();
    }
    if (!m_selfWriteClock.isValid() || m_selfWriteClock.elapsed() >= kSelfWriteWindowMs) {
        m_selfWrite.clear();
        return QString();
    }
    // 2 秒有效期内一直忽略，不因为第一次命中就清标记（一次 setText 会触发多个 dataChanged）
    return text == m_selfWrite ? QStringLiteral("self") : QString();
}

void ClipListener::capture()
{
    if (!m_running || m_store == nullptr || !m_store->ok()) {
        return;
    }
    const QMimeData* mime = QGuiApplication::clipboard()->mimeData();
    if (mime == nullptr) {
        return;
    }
    const QString source = sourceApp();
    const bool wantFiles = m_config == nullptr || m_config->getBool(QStringLiteral("clip.capture_files"));
    const bool wantImages = m_config == nullptr || m_config->getBool(QStringLiteral("clip.capture_images"));

    if (wantFiles && mime->hasUrls()) {
        QStringList paths;
        for (const QUrl& url : mime->urls()) {
            if (url.isLocalFile()) {
                paths << url.toLocalFile();
            }
        }
        if (!paths.isEmpty()) {
            const auto result = m_store->addFiles(paths, source);
            if (result.first) {
                logger::info(QStringLiteral("clip"), QStringLiteral("收到文件列表：%1 个（来源 %2）").arg(paths.size()).arg(source));
                emit captured(result.second);
            }
            return;
        }
    }

    if (wantImages && mime->hasImage()) {
        const QImage image = QGuiApplication::clipboard()->image();
        if (!image.isNull()) {
            QByteArray png;
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            if (image.save(&buffer, "PNG") && png.size() <= kMaxImageBytes) {
                QByteArray thumb;
                const QImage small = image.scaled(320, 320, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                if (small.isNull()) {
                    thumb.clear();
                } else {
                    QBuffer thumbBuffer(&thumb);
                    thumbBuffer.open(QIODevice::WriteOnly);
                    small.save(&thumbBuffer, "PNG");
                }
                const auto result = m_store->addImage(png, image.width(), image.height(), source, thumb);
                if (result.first) {
                    logger::info(QStringLiteral("clip"),
                                 QStringLiteral("收到图片：%1×%2（来源 %3）").arg(image.width()).arg(image.height()).arg(source));
                    emit captured(result.second);
                }
            } else {
                logger::info(QStringLiteral("clip"), QStringLiteral("图片过大（%1 字节），不入库").arg(png.size()));
            }
            return;
        }
    }

    const QString text = mime->text();
    if (text.isEmpty()) {
        return;
    }
    if (!selfWriteGuardHit(text).isEmpty()) {
        logger::info(QStringLiteral("clip"), QStringLiteral("忽略本程序自己写入剪贴板的内容"));
        return;
    }
    const auto result = m_store->addText(text, source);
    if (result.first) {
        logger::info(QStringLiteral("clip"),
                     QStringLiteral("收到文本：%1 字（来源 %2，%3）")
                         .arg(text.size())
                         .arg(source, result.second));
        emit captured(result.second);
    }
}

QString ClipListener::sourceApp()
{
    const HWND foreground = GetForegroundWindow();
    if (foreground == nullptr) {
        return QStringLiteral("未知");
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(foreground, &pid);
    if (pid == 0) {
        return QStringLiteral("未知");
    }
    const QString name = processNameOf(pid);
    return name.isEmpty() ? QStringLiteral("未知") : friendlyApp(name);
}

QString ClipListener::friendlyApp(const QString& raw)
{
    static const QHash<QString, QString> known = {
        {QStringLiteral("chrome.exe"), QStringLiteral("Chrome")},
        {QStringLiteral("msedge.exe"), QStringLiteral("Edge")},
        {QStringLiteral("firefox.exe"), QStringLiteral("Firefox")},
        {QStringLiteral("wechat.exe"), QStringLiteral("微信")},
        {QStringLiteral("weixin.exe"), QStringLiteral("微信")},
        {QStringLiteral("qq.exe"), QStringLiteral("QQ")},
        {QStringLiteral("tim.exe"), QStringLiteral("TIM")},
        {QStringLiteral("wps.exe"), QStringLiteral("WPS")},
        {QStringLiteral("winword.exe"), QStringLiteral("Word")},
        {QStringLiteral("excel.exe"), QStringLiteral("Excel")},
        {QStringLiteral("powerpnt.exe"), QStringLiteral("PowerPoint")},
        {QStringLiteral("code.exe"), QStringLiteral("VS Code")},
        {QStringLiteral("notepad.exe"), QStringLiteral("记事本")},
        {QStringLiteral("explorer.exe"), QStringLiteral("文件资源管理器")},
        {QStringLiteral("windowsterminal.exe"), QStringLiteral("Windows 终端")},
        {QStringLiteral("pwsh.exe"), QStringLiteral("PowerShell")},
        {QStringLiteral("cmd.exe"), QStringLiteral("命令提示符")},
        {QStringLiteral("douyin.exe"), QStringLiteral("抖音")},
        {QStringLiteral("bilibili.exe"), QStringLiteral("哔哩哔哩")},
        {QStringLiteral("acceleballeqt.exe"), QStringLiteral("加速球")},
    };
    const QString key = raw.toLower();
    if (known.contains(key)) {
        return known.value(key);
    }
    QString name = raw;
    if (name.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) {
        name.chop(4);
    }
    return name.isEmpty() ? QStringLiteral("未知") : name;
}
