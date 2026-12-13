#include "services/convert/pdf_render.h"

#include "services/convert/output_naming.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#ifdef Q_OS_WIN
#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Pdf.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winrt/Windows.UI.h>
#pragma comment(lib, "windowsapp")
#endif

namespace convert {

#ifdef Q_OS_WIN

namespace {

void ensureApartment() {
    static thread_local bool initialized = false;
    if (initialized) return;
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (const winrt::hresult_error&) {
        // 线程已经初始化过就别重复初始化。
    }
    initialized = true;
}

QString winrtMessage(const winrt::hresult_error& error) {
    return QString::fromWCharArray(error.message().c_str());
}

winrt::Windows::Storage::StorageFile openStorageFile(const QString& path) {
    return winrt::Windows::Storage::StorageFile::GetFileFromPathAsync(
        winrt::hstring(path.toStdWString())).get();
}

} // namespace

bool PdfRender::available() {
    return true;
}

int PdfRender::pageCount(const QString& pdfPath, QString* error) {
    if (!QFileInfo(pdfPath).isFile()) {
        if (error) *error = QStringLiteral("找不到这个 PDF。");
        return -1;
    }
    try {
        ensureApartment();
        auto file = openStorageFile(QDir::toNativeSeparators(pdfPath));
        auto document = winrt::Windows::Data::Pdf::PdfDocument::LoadFromFileAsync(file).get();
        return static_cast<int>(document.PageCount());
    } catch (const winrt::hresult_error& e) {
        if (error) *error = QStringLiteral("读取 PDF 失败：%1").arg(winrtMessage(e));
        return -1;
    }
}

bool PdfRender::renderPages(const QString& pdfPath, const QString& outputDir, const QString& imageFormat,
                            int dpi, int maxPages, QStringList* outputs, QString* error) {
    if (!QFileInfo(pdfPath).isFile()) {
        if (error) *error = QStringLiteral("找不到这个 PDF。");
        return false;
    }
    const QString format = imageFormat.toLower() == QStringLiteral("jpg") ? QStringLiteral("jpg")
                                                                           : QStringLiteral("png");
    if (!QDir().mkpath(outputDir)) {
        if (error) *error = QStringLiteral("输出文件夹建不了：%1").arg(outputDir);
        return false;
    }
    try {
        ensureApartment();
        auto file = openStorageFile(QDir::toNativeSeparators(pdfPath));
        auto document = winrt::Windows::Data::Pdf::PdfDocument::LoadFromFileAsync(file).get();
        const int total = static_cast<int>(document.PageCount());
        const int limit = qBound(1, maxPages > 0 ? maxPages : total, 2000);
        const int count = qMin(total, limit);
        if (count <= 0) {
            if (error) *error = QStringLiteral("这个 PDF 没有页面。");
            return false;
        }
        if (outputs) outputs->clear();
        const double scale = qBound(0.2, dpi / 72.0, 8.0);
        for (int index = 0; index < count; ++index) {
            auto page = document.GetPage(static_cast<uint32_t>(index));
            const auto size = page.Size();
            const int pixelWidth = qBound(1, static_cast<int>(size.Width * scale + 0.5), 12000);
            const int pixelHeight = qBound(1, static_cast<int>(size.Height * scale + 0.5), 12000);
            winrt::Windows::Data::Pdf::PdfPageRenderOptions options;
            options.DestinationWidth(static_cast<uint32_t>(pixelWidth));
            options.DestinationHeight(static_cast<uint32_t>(pixelHeight));
            options.BackgroundColor(winrt::Windows::UI::Colors::White());

            winrt::Windows::Storage::Streams::InMemoryRandomAccessStream stream;
            page.RenderToStreamAsync(stream, options).get();
            stream.Seek(0);
            auto decoder = winrt::Windows::Graphics::Imaging::BitmapDecoder::CreateAsync(stream).get();
            auto bitmap = decoder.GetSoftwareBitmapAsync().get();

            const QString name = QStringLiteral("%1.%2").arg(index + 1, 3, 10, QLatin1Char('0')).arg(format);
            const QString path = QDir(outputDir).filePath(name);
            QFile placeholder(path);
            if (!placeholder.open(QIODevice::WriteOnly)) {
                if (error) *error = QStringLiteral("写不了文件：%1").arg(path);
                return false;
            }
            placeholder.close();

            auto outFile = openStorageFile(QDir::toNativeSeparators(path));
            auto outStream = outFile.OpenAsync(winrt::Windows::Storage::FileAccessMode::ReadWrite).get();
            auto encoder = winrt::Windows::Graphics::Imaging::BitmapEncoder::CreateAsync(
                format == QStringLiteral("jpg")
                    ? winrt::Windows::Graphics::Imaging::BitmapEncoder::JpegEncoderId()
                    : winrt::Windows::Graphics::Imaging::BitmapEncoder::PngEncoderId(),
                outStream).get();
            encoder.SetSoftwareBitmap(bitmap);
            encoder.FlushAsync().get();
            outStream.Close();
            if (outputs) outputs->append(path);
        }
        return true;
    } catch (const winrt::hresult_error& e) {
        if (error) *error = QStringLiteral("PDF 渲染失败：%1").arg(winrtMessage(e));
        return false;
    }
}

#else

bool PdfRender::available() { return false; }
int PdfRender::pageCount(const QString&, QString* error) {
    if (error) *error = QStringLiteral("这个平台暂时不能渲染 PDF。");
    return -1;
}
bool PdfRender::renderPages(const QString&, const QString&, const QString&, int, int, QStringList*, QString* error) {
    if (error) *error = QStringLiteral("这个平台暂时不能渲染 PDF。");
    return false;
}

#endif

} // namespace convert
