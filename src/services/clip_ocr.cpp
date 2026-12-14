#include "services/clip_ocr.h"

#include "core/clip_store.h"
#include "core/config.h"
#include "core/log.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QStringList>
#include <QtConcurrent>

#ifdef Q_OS_WIN
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#pragma comment(lib, "windowsapp")
#endif

namespace {

#ifdef Q_OS_WIN

void ensureApartment()
{
    static thread_local bool initialized = false;
    if (initialized) {
        return;
    }
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (const winrt::hresult_error&) {
        // 这个线程已经初始化过 COM，再初始化会报错，忽略即可。
    }
    initialized = true;
}

QString winrtMessage(const winrt::hresult_error& error)
{
    return QString::fromWCharArray(error.message().c_str());
}

#endif

}  // namespace

ClipOcr::ClipOcr(ClipStore* store, Config* config, QObject* parent)
    : QObject(parent)
    , m_store(store)
    , m_config(config)
{
}

void ClipOcr::start()
{
    if (m_store == nullptr || !m_store->ok()) {
        return;
    }
    if (m_config != nullptr
        && (!m_config->getBool(QStringLiteral("clipboard.enabled"), true)
            || !m_config->getBool(QStringLiteral("clipboard.ocr_images"), true))) {
        return;
    }
    if (m_running) {
        return;
    }
    m_running = true;
    // 老记录补一遍，最多 100 张，免得一启动就排几百张把风扇吹起来。
    const QVector<qint64> pending = m_store->itemsNeedingOcr(100);
    for (qint64 id : pending) {
        enqueue(id);
    }
    logger::info(QStringLiteral("clip"), QStringLiteral("图片文字识别已启动，待处理 %1 张").arg(pending.size()));
    pump();
}

void ClipOcr::stop()
{
    m_running = false;
    m_queue.clear();
    m_queued.clear();
}

void ClipOcr::reloadConfig()
{
    if (m_config == nullptr) {
        return;
    }
    const bool on = m_config->getBool(QStringLiteral("clipboard.enabled"), true)
                    && m_config->getBool(QStringLiteral("clipboard.ocr_images"), true);
    if (on) {
        start();
    } else {
        stop();
    }
}

void ClipOcr::enqueue(qint64 id)
{
    if (!m_running || id <= 0 || m_queued.contains(id)) {
        return;
    }
    m_queued.insert(id);
    m_queue.enqueue(id);
    pump();
}

void ClipOcr::pump()
{
    if (!m_running || m_watcher != nullptr || m_queue.isEmpty()) {
        return;
    }
    const qint64 id = m_queue.dequeue();
    m_currentId = id;
    const QString path = m_store->item(id).imagePath;
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        m_queued.remove(id);
        m_currentId = 0;
        pump();
        return;
    }

    auto* watcher = new QFutureWatcher<OcrOutcome>(this);
    m_watcher = watcher;
    connect(watcher, &QFutureWatcher<OcrOutcome>::finished, this, &ClipOcr::handleFinished);
    watcher->setFuture(QtConcurrent::run(&ClipOcr::recognizeFile, id, path));
}

void ClipOcr::handleFinished()
{
    QFutureWatcher<OcrOutcome>* watcher = m_watcher;
    m_watcher = nullptr;
    if (watcher == nullptr) {
        return;
    }
    const OcrOutcome outcome = watcher->result();
    watcher->deleteLater();

    // watcher 的属性里没有 id，从队列对应的那一张找回；用 map 记一下太绕，改成从 future 结果取不到时放弃。
    // 这里靠 m_currentId 记录当前那张图。
    if (m_currentId > 0) {
        if (outcome.error.isEmpty()) {
            if (m_store != nullptr && m_store->setOcrText(m_currentId, outcome.text, outcome.lang)) {
                logger::info(QStringLiteral("clip"),
                             QStringLiteral("图片文字识别完成：id=%1，%2 字，语言 %3")
                                 .arg(m_currentId).arg(outcome.text.size()).arg(outcome.lang));
            }
        } else {
            logger::warn(QStringLiteral("clip"),
                         QStringLiteral("图片文字识别失败：id=%1，%2").arg(m_currentId).arg(outcome.error));
        }
        const qint64 done = m_currentId;
        m_currentId = 0;
        m_queued.remove(done);
        emit finished(done);
    }
    pump();
}

OcrOutcome ClipOcr::recognizeFile(qint64 id, const QString& path)
{
    Q_UNUSED(id);
    OcrOutcome out;
#ifdef Q_OS_WIN
    const QFileInfo info(path);
    if (!info.isFile()) {
        out.error = QStringLiteral("找不到图片文件。");
        return out;
    }
    if (info.size() > 10LL * 1024 * 1024) {
        out.error = QStringLiteral("图片超过 10 MB，跳过。");
        return out;
    }
    try {
        ensureApartment();
        auto file = winrt::Windows::Storage::StorageFile::GetFileFromPathAsync(
            winrt::hstring(QDir::toNativeSeparators(path).toStdWString())).get();
        auto stream = file.OpenAsync(winrt::Windows::Storage::FileAccessMode::Read).get();
        auto decoder = winrt::Windows::Graphics::Imaging::BitmapDecoder::CreateAsync(stream).get();
        const qint64 pixels = static_cast<qint64>(decoder.PixelWidth())
                              * static_cast<qint64>(decoder.PixelHeight());
        if (pixels > 40000000LL) {
            out.error = QStringLiteral("图片超过 4000 万像素，跳过。");
            return out;
        }
        auto bitmap = decoder.GetSoftwareBitmapAsync().get();

        auto engine = winrt::Windows::Media::Ocr::OcrEngine::TryCreateFromUserProfileLanguages();
        if (!engine) {
            // 系统没装中文识别就退到英文，至少能认出数字和字母。
            engine = winrt::Windows::Media::Ocr::OcrEngine::TryCreateFromLanguage(
                winrt::Windows::Globalization::Language(L"en-US"));
        }
        if (!engine) {
            out.error = QStringLiteral("系统没有可用的文字识别语言包。");
            return out;
        }
        out.lang = QString::fromWCharArray(engine.RecognizerLanguage().LanguageTag().c_str());
        auto result = engine.RecognizeAsync(bitmap).get();

        QStringList lines;
        for (const auto& line : result.Lines()) {
            const QString text = QString::fromWCharArray(line.Text().c_str()).trimmed();
            if (!text.isEmpty()) {
                lines << text;
            }
        }
        out.text = lines.join(QLatin1Char('\n')).trimmed();
    } catch (const winrt::hresult_error& error) {
        out.error = QStringLiteral("识别失败：%1").arg(winrtMessage(error));
    } catch (...) {
        out.error = QStringLiteral("识别失败：系统接口出错。");
    }
#else
    Q_UNUSED(path);
    out.error = QStringLiteral("这个系统不支持本机文字识别。");
#endif
    return out;
}
