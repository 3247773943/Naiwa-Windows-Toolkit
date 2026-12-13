#include "services/convert/office_engine.h"

#include "services/convert/pdf_engine.h"
#include "services/convert/pdf_render.h"
#include "services/convert/plugin_manager.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextStream>
#include <QUrl>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace convert {
namespace {

void configureProcess(QProcess& process) {
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
}

QString suffixOf(const QString& path) {
    return QFileInfo(path).suffix().toLower();
}

bool isTextDocument(const QString& path) {
    const QString suffix = suffixOf(path);
    return suffix == QStringLiteral("txt") || suffix == QStringLiteral("md") || suffix == QStringLiteral("markdown");
}

ConversionResult failure(const QString& code, const QString& message) {
    ConversionResult result;
    result.errorCode = code;
    result.errorMessage = message;
    return result;
}

QString powershellQuote(const QString& value) {
    QString escaped = value;
    escaped.replace(QLatin1Char('\''), QStringLiteral("''"));
    return QStringLiteral("'") + escaped + QStringLiteral("'");
}

bool runPowerShell(const QString& script, int timeoutMs, QString* error) {
    QTemporaryDir temp;
    if (!temp.isValid()) {
        if (error) *error = QStringLiteral("临时目录建不了。");
        return false;
    }
    const QString path = QDir(temp.path()).filePath(QStringLiteral("office-convert.ps1"));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) *error = QStringLiteral("临时脚本写不了。");
        return false;
    }
    file.write(QByteArray::fromHex("EFBBBF"));
    file.write(script.toUtf8());
    file.close();

    QProcess process;
    configureProcess(process);
    process.setProgram(QStringLiteral("C:/Windows/System32/WindowsPowerShell/v1.0/powershell.exe"));
    process.setArguments({QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
                          QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"),
                          QStringLiteral("-File"), path});
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start();
    if (!process.waitForStarted(5000)) {
        if (error) *error = QStringLiteral("无法启动 Office 转换脚本。");
        return false;
    }
    if (!process.waitForFinished(timeoutMs)) {
        process.kill();
        process.waitForFinished(2000);
        if (error) *error = QStringLiteral("Office 转换超时，文件可能太大。");
        return false;
    }
    const QString output = QString::fromLocal8Bit(process.readAll()).trimmed();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        if (error) {
            *error = output.isEmpty()
                ? QStringLiteral("Office 转换失败（退出码 %1）。").arg(process.exitCode())
                : QStringLiteral("Office 转换失败：%1").arg(output.left(600));
        }
        return false;
    }
    return true;
}

QString comScript(const QString& input, const QString& output) {
    const QString source = powershellQuote(QDir::toNativeSeparators(input));
    const QString target = powershellQuote(QDir::toNativeSeparators(output));
    const QString suffix = suffixOf(input);
    if (suffix == QStringLiteral("doc") || suffix == QStringLiteral("docx") || suffix == QStringLiteral("odt") ||
        suffix == QStringLiteral("rtf")) {
        return QStringLiteral(
            "$ErrorActionPreference='Stop'\n"
            "function SaveWord([string]$progId) {\n"
            "  $app=$null; $doc=$null\n"
            "  try {\n"
            "    $app=New-Object -ComObject $progId\n"
            "    $app.Visible=$false; $app.DisplayAlerts=0\n"
            "    $doc=$app.Documents.Open(%1, $false, $true)\n"
            "    $doc.SaveAs([ref]%2, [ref]17)\n"
            "    $doc.Close($false); $doc=$null\n"
            "    $app.Quit(); $app=$null\n"
            "  } finally {\n"
            "    if ($doc -ne $null) { try { $doc.Close($false) } catch {} }\n"
            "    if ($app -ne $null) { try { $app.Quit() } catch {} }\n"
            "  }\n"
            "}\n"
            "try { SaveWord 'Word.Application'; exit 0 } catch {}\n"
            "try { SaveWord 'KWPS.Application'; exit 0 } catch {}\n"
            "Write-Error '这台电脑没有可用的 Word/WPS。'; exit 2\n").arg(source, target);
    }
    if (suffix == QStringLiteral("xls") || suffix == QStringLiteral("xlsx") || suffix == QStringLiteral("ods")) {
        return QStringLiteral(
            "$ErrorActionPreference='Stop'\n"
            "function SaveExcel([string]$progId) {\n"
            "  $app=$null; $book=$null\n"
            "  try {\n"
            "    $app=New-Object -ComObject $progId\n"
            "    $app.Visible=$false; $app.DisplayAlerts=$false\n"
            "    $book=$app.Workbooks.Open(%1)\n"
            "    $book.ExportAsFixedFormat(0, %2)\n"
            "    $book.Close($false); $book=$null\n"
            "    $app.Quit(); $app=$null\n"
            "  } finally {\n"
            "    if ($book -ne $null) { try { $book.Close($false) } catch {} }\n"
            "    if ($app -ne $null) { try { $app.Quit() } catch {} }\n"
            "  }\n"
            "}\n"
            "try { SaveExcel 'Excel.Application'; exit 0 } catch {}\n"
            "try { SaveExcel 'KET.Application'; exit 0 } catch {}\n"
            "try { SaveExcel 'KWPS.Application'; exit 0 } catch {}\n"
            "Write-Error '这台电脑没有可用的 Excel/WPS 表格。'; exit 2\n").arg(source, target);
    }
    if (suffix == QStringLiteral("ppt") || suffix == QStringLiteral("pptx") || suffix == QStringLiteral("odp")) {
        return QStringLiteral(
            "$ErrorActionPreference='Stop'\n"
            "function SavePpt([string]$progId) {\n"
            "  $app=$null; $deck=$null\n"
            "  try {\n"
            "    $app=New-Object -ComObject $progId\n"
            "    $deck=$app.Presentations.Open(%1, $true, $false, $false)\n"
            "    $deck.SaveAs(%2, 32)\n"
            "    $deck.Close(); $deck=$null\n"
            "    $app.Quit(); $app=$null\n"
            "  } finally {\n"
            "    if ($deck -ne $null) { try { $deck.Close() } catch {} }\n"
            "    if ($app -ne $null) { try { $app.Quit() } catch {} }\n"
            "  }\n"
            "}\n"
            "try { SavePpt 'PowerPoint.Application'; exit 0 } catch {}\n"
            "try { SavePpt 'KWPP.Application'; exit 0 } catch {}\n"
            "Write-Error '这台电脑没有可用的 PowerPoint/WPS 演示。'; exit 2\n").arg(source, target);
    }
    return QString();
}

ConversionResult convertWithCom(const QString& input, const QString& output) {
    const QString script = comScript(input, output);
    if (script.isEmpty()) return failure(QStringLiteral("unsupported"), QStringLiteral("这个文档格式暂时不能转 PDF。"));
    QString error;
    if (!runPowerShell(script, 10 * 60 * 1000, &error)) return failure(QStringLiteral("office_failed"), error);
    if (!QFileInfo(output).isFile() || QFileInfo(output).size() == 0) {
        return failure(QStringLiteral("office_failed"), QStringLiteral("Office 没有生成 PDF，可能是文档损坏或被占用。"));
    }
    return ConversionResult{true, output, QFileInfo(output).size(), {}, {}};
}

ConversionResult convertWithLibreOffice(const QString& input, const QString& output, QString* error) {
    const QString soffice = PluginManager::libreOfficePath();
    if (soffice.isEmpty()) {
        if (error) *error = QStringLiteral("还没有 LibreOffice 便携版。");
        return failure(QStringLiteral("plugin_missing:libreoffice"), QStringLiteral("还没有 LibreOffice 便携版。"));
    }
    QTemporaryDir temp;
    if (!temp.isValid()) return failure(QStringLiteral("output_denied"), QStringLiteral("临时目录建不了。"));
    const QString profile = QDir(temp.path()).filePath(QStringLiteral("profile"));
    QDir().mkpath(profile);
    const QString profileUrl = QUrl::fromLocalFile(profile).toString();
    QProcess process;
    configureProcess(process);
    process.setProgram(soffice);
    process.setArguments({QStringLiteral("--headless"), QStringLiteral("--nologo"), QStringLiteral("--nodefault"),
                          QStringLiteral("--norestore"), QStringLiteral("-env:UserInstallation=") + profileUrl,
                          QStringLiteral("--convert-to"), QStringLiteral("pdf"), QStringLiteral("--outdir"),
                          temp.path(), QDir::toNativeSeparators(input)});
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start();
    if (!process.waitForStarted(8000)) {
        if (error) *error = QStringLiteral("LibreOffice 启动失败。");
        return failure(QStringLiteral("office_failed"), QStringLiteral("LibreOffice 启动失败。"));
    }
    if (!process.waitForFinished(10 * 60 * 1000)) {
        process.kill();
        process.waitForFinished(3000);
        if (error) *error = QStringLiteral("LibreOffice 转换超时。");
        return failure(QStringLiteral("office_failed"), QStringLiteral("LibreOffice 转换超时。"));
    }
    const QString detail = QString::fromLocal8Bit(process.readAll()).trimmed();
    QString generated = QDir(temp.path()).filePath(QFileInfo(input).completeBaseName() + QStringLiteral(".pdf"));
    if (!QFileInfo(generated).isFile()) {
        const QFileInfoList pdfs = QDir(temp.path()).entryInfoList({QStringLiteral("*.pdf")}, QDir::Files);
        if (!pdfs.isEmpty()) generated = pdfs.first().absoluteFilePath();
    }
    if (!QFileInfo(generated).isFile()) {
        if (error) *error = detail.isEmpty() ? QStringLiteral("LibreOffice 没有生成 PDF。") : detail.left(600);
        return failure(QStringLiteral("office_failed"), error ? *error : QStringLiteral("LibreOffice 没有生成 PDF。"));
    }
    QDir().mkpath(QFileInfo(output).absolutePath());
    QFile::remove(output);
    if (!QFile::copy(generated, output)) {
        if (error) *error = QStringLiteral("PDF 放不到目标位置：%1").arg(output);
        return failure(QStringLiteral("output_denied"), error ? *error : QStringLiteral("PDF 放不到目标位置。"));
    }
    return ConversionResult{true, output, QFileInfo(output).size(), {}, {}};
}

} // namespace

bool OfficeEngine::available() {
    return PluginManager::officeAvailable() || !PluginManager::libreOfficePath().isEmpty();
}

bool OfficeEngine::comAvailable() {
    return PluginManager::officeComAvailable();
}

QString OfficeEngine::engineName() {
    if (!PluginManager::libreOfficePath().isEmpty()) return QStringLiteral("LibreOffice");
    if (PluginManager::officeComAvailable()) {
        const QString name = PluginManager::officeName();
        return name.isEmpty() ? QStringLiteral("Office/WPS") : name;
    }
    return QString();
}

QStringList OfficeEngine::supportedExtensions() {
    return {QStringLiteral("doc"), QStringLiteral("docx"), QStringLiteral("xls"), QStringLiteral("xlsx"),
            QStringLiteral("ppt"), QStringLiteral("pptx"), QStringLiteral("odt"), QStringLiteral("ods"),
            QStringLiteral("odp"), QStringLiteral("rtf"), QStringLiteral("txt"), QStringLiteral("md"),
            QStringLiteral("markdown")};
}

ConversionResult OfficeEngine::toPdf(const QString& inputPath, const QString& outputPdf) {
    if (!QFileInfo(inputPath).isFile()) return failure(QStringLiteral("input_missing"), QStringLiteral("找不到这个文档。"));
    if (outputPdf.trimmed().isEmpty()) return failure(QStringLiteral("output_denied"), QStringLiteral("没有输出路径。"));
    QDir().mkpath(QFileInfo(outputPdf).absolutePath());
    QFile::remove(outputPdf);

    if (isTextDocument(inputPath)) {
        ConversionResult text = PdfEngine::textToPdf(inputPath, outputPdf);
        if (text.ok) return text;
        return text;
    }

    const QString soffice = PluginManager::libreOfficePath();
    if (!soffice.isEmpty()) {
        QString loError;
        ConversionResult converted = convertWithLibreOffice(inputPath, outputPdf, &loError);
        if (converted.ok) return converted;
        if (!PluginManager::officeComAvailable()) return converted;
    }
    if (PluginManager::officeComAvailable()) {
        return convertWithCom(inputPath, outputPdf);
    }
    return failure(QStringLiteral("plugin_missing:office"),
                   QStringLiteral("转换 Word/Excel/PPT 需要 Office、WPS 或 LibreOffice 便携版。"));
}

ConversionResult OfficeEngine::toImages(const QString& inputPath, const QString& outputDir, const QString& format,
                                        int dpi, QStringList* outputs) {
    const QString suffix = suffixOf(inputPath);
    if (suffix != QStringLiteral("ppt") && suffix != QStringLiteral("pptx") && suffix != QStringLiteral("odp")) {
        return failure(QStringLiteral("unsupported"), QStringLiteral("只有 PPT/PPTX 能直接导出每页图片。"));
    }
    if (!available()) {
        return failure(QStringLiteral("plugin_missing:office"),
                       QStringLiteral("PPT 转图片需要 Office、WPS 或 LibreOffice 便携版。"));
    }
    QTemporaryDir temp;
    if (!temp.isValid()) return failure(QStringLiteral("output_denied"), QStringLiteral("临时目录建不了。"));
    const QString pdf = QDir(temp.path()).filePath(QStringLiteral("slides.pdf"));
    ConversionResult converted = toPdf(inputPath, pdf);
    if (!converted.ok) return converted;
    QString error;
    if (!PdfRender::renderPages(pdf, outputDir, format, dpi, 2000, outputs, &error)) {
        return failure(QStringLiteral("render_failed"), error);
    }
    ConversionResult result;
    result.ok = true;
    result.outputPath = outputDir;
    if (outputs) {
        for (const QString& path : *outputs) result.outputBytes += QFileInfo(path).size();
    }
    return result;
}

} // namespace convert
