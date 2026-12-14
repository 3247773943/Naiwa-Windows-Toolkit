#include "services/convert/ffmpeg_engine.h"

#include "core/paths.h"
#include "services/convert/archive_engine.h"
#include "services/convert/output_naming.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextStream>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace convert {
namespace {

QString tail(QString text, int maxChars = 1600) {
    text = text.trimmed();
    if (text.size() <= maxChars) return text;
    return QStringLiteral("…") + text.right(maxChars);
}

void configureProcess(QProcess& process) {
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->flags |= CREATE_NO_WINDOW;
    });
#endif
}

bool runFfmpeg(const QStringList& args, int timeoutMs,
               const std::function<void(int)>& frameProgress,
               QString* error, int* exitCode = nullptr) {
    const QString path = FfmpegEngine::executablePath();
    if (path.isEmpty()) {
        if (error) *error = QStringLiteral("FFmpeg 还没有准备好。");
        return false;
    }
    QProcess process;
    configureProcess(process);
    process.setProgram(path);
    process.setArguments(args);
    process.start();
    if (!process.waitForStarted(5000)) {
        if (error) *error = QStringLiteral("FFmpeg 启动失败。");
        return false;
    }
    if (!process.waitForFinished(timeoutMs)) {
        process.kill();
        process.waitForFinished(2000);
        if (error) *error = QStringLiteral("处理超时了，文件可能太长。");
        return false;
    }
    const QString out = QString::fromUtf8(process.readAllStandardOutput());
    const QString err = QString::fromUtf8(process.readAllStandardError());
    if (exitCode) *exitCode = process.exitCode();
    if (frameProgress) {
        static const QRegularExpression frameRe(QStringLiteral("(?:^|\\n)frame=(\\d+)"));
        auto it = frameRe.globalMatch(out);
        while (it.hasNext()) {
            const auto match = it.next();
            frameProgress(match.captured(1).toInt());
        }
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        if (error) {
            const QString detail = tail(err);
            *error = detail.isEmpty()
                ? QStringLiteral("FFmpeg 处理失败（退出码 %1）。").arg(process.exitCode())
                : QStringLiteral("FFmpeg 处理失败：%1").arg(detail);
        }
        return false;
    }
    return true;
}

QString frameDirFor(const ConversionJob& job) {
    const QFileInfo input(job.inputPath);
    QString base = input.completeBaseName();
    if (base.isEmpty()) base = QStringLiteral("视频");
    QString root = job.options.outputDir.trimmed();
    if (root.isEmpty()) root = input.absolutePath();
    QDir().mkpath(root);
    // 每个源文件一个同名子文件夹：输出/课程/001.png。
    QString dir = QDir(root).filePath(base);
    return OutputNaming::uniquePath(dir);
}

QString archiveOutputFor(const ConversionJob& job, const QString& extension) {
    const QFileInfo input(job.inputPath);
    QString base = input.completeBaseName();
    if (base.isEmpty()) base = QStringLiteral("视频");
    QString root = job.options.outputDir.trimmed();
    if (root.isEmpty()) root = input.absolutePath();
    QDir().mkpath(root);
    QString candidate = QDir(root).filePath(base + QLatin1Char('.') + extension);
    return OutputNaming::uniquePath(candidate);
}


double probeDurationSeconds(const QString& path) {
    QProcess process;
    configureProcess(process);
    process.setProgram(FfmpegEngine::executablePath());
    process.setArguments({QStringLiteral("-hide_banner"), QStringLiteral("-i"), path});
    process.start();
    if (!process.waitForStarted(4000)) return 0.0;
    if (!process.waitForFinished(10000)) {
        process.kill();
        process.waitForFinished(1000);
        return 0.0;
    }
    const QString text = QString::fromUtf8(process.readAllStandardError());
    static const QRegularExpression re(QStringLiteral("Duration:\\s*(\\d+):(\\d+):(\\d+(?:\\.\\d+)?)"));
    const auto match = re.match(text);
    if (!match.hasMatch()) return 0.0;
    return match.captured(1).toDouble() * 3600.0 + match.captured(2).toDouble() * 60.0
           + match.captured(3).toDouble();
}

ConversionResult fail(const QString& code, const QString& message) {
    ConversionResult result;
    result.ok = false;
    result.errorCode = code;
    result.errorMessage = message;
    return result;
}

} // namespace

QString FfmpegEngine::executablePath() {
    const QStringList candidates = {
        QDir(paths::programDir()).filePath(QStringLiteral("tools/ffmpeg/ffmpeg.exe")),
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("tools/ffmpeg/ffmpeg.exe")),
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("ffmpeg.exe")),
    };
    for (const QString& path : candidates) {
        if (QFileInfo(path).isFile()) return QDir::toNativeSeparators(path);
    }
    const QString found = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    return found.isEmpty() ? QString() : QDir::toNativeSeparators(found);
}

bool FfmpegEngine::available() {
    return !executablePath().isEmpty();
}

QString FfmpegEngine::version() {
    const QString path = executablePath();
    if (path.isEmpty()) return QString();
    QProcess process;
    configureProcess(process);
    process.setProgram(path);
    process.setArguments({QStringLiteral("-version")});
    process.start();
    if (!process.waitForStarted(4000) || !process.waitForFinished(8000)) {
        process.kill();
        return QStringLiteral("FFmpeg");
    }
    const QString first = QString::fromUtf8(process.readAllStandardOutput()).split(QLatin1Char('\n')).value(0);
    static const QRegularExpression re(QStringLiteral("ffmpeg version ([^ ]+)"));
    const auto match = re.match(first);
    return match.hasMatch() ? QStringLiteral("FFmpeg %1").arg(match.captured(1)) : QStringLiteral("FFmpeg");
}

ConversionResult FfmpegEngine::extractFrames(const ConversionJob& job, ProgressFn progress) {
    if (!available()) return fail(QStringLiteral("engine_missing"), QStringLiteral("缺少 FFmpeg，暂时不能取帧。"));
    if (!QFileInfo::exists(job.inputPath)) return fail(QStringLiteral("input_missing"), QStringLiteral("原视频找不到了。"));
    const QString target = job.options.targetFormat.toLower();
    const bool jpg = target == QStringLiteral("frames-jpg");
    const bool toArchive = target == QStringLiteral("frames-zip") || target == QStringLiteral("frames-7z");
    const int limit = qBound(1, job.options.frameLimit, 2000);
    const double interval = qBound(0.05, job.options.frameInterval, 600.0);

    QTemporaryDir temp;
    QString frameDir;
    if (toArchive) {
        if (!temp.isValid()) return fail(QStringLiteral("output_denied"), QStringLiteral("临时文件夹建不了。"));
        frameDir = temp.path();
    } else {
        frameDir = frameDirFor(job);
        if (!QDir().mkpath(frameDir)) return fail(QStringLiteral("output_denied"), QStringLiteral("输出文件夹建不了。"));
    }

    const QString pattern = QDir(frameDir).filePath(QStringLiteral("%03d.") + (jpg ? QStringLiteral("jpg") : QStringLiteral("png")));
    QStringList args = {
        QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
        QStringLiteral("-nostdin"), QStringLiteral("-y"),
        QStringLiteral("-progress"), QStringLiteral("pipe:1"), QStringLiteral("-nostats"),
        QStringLiteral("-i"), job.inputPath,
        QStringLiteral("-vf"), QStringLiteral("fps=1/%1").arg(interval, 0, 'f', 4),
        QStringLiteral("-frames:v"), QString::number(limit),
    };
    if (jpg) args << QStringLiteral("-q:v") << QStringLiteral("2");
    else args << QStringLiteral("-compression_level") << QStringLiteral("6");
    args << pattern;

    QString error;
    auto report = [&](int frame) {
        if (progress && limit > 0) progress(qBound(0, frame * 100 / limit, 99));
    };
    if (!runFfmpeg(args, 15 * 60 * 1000, report, &error)) return fail(QStringLiteral("engine_failed"), error);

    const QDir dir(frameDir);
    const QStringList files = dir.entryList({QStringLiteral("*.") + (jpg ? QStringLiteral("jpg") : QStringLiteral("png"))},
                                            QDir::Files, QDir::Name);
    if (files.isEmpty()) return fail(QStringLiteral("frame_failed"), QStringLiteral("没有取到画面，可能视频太短或格式不支持。"));

    ConversionResult result;
    result.ok = true;
    result.outputPath = frameDir;
    for (const QString& name : files) result.outputBytes += QFileInfo(dir.filePath(name)).size();
    if (toArchive) {
        // target 是 frames-zip / frames-7z，打包引擎只认 zip 和 7z，必须先换成扩展名。
        const QString ext = target == QStringLiteral("frames-7z") ? QStringLiteral("7z") : QStringLiteral("zip");
        ConversionResult archived = ArchiveEngine::createFromDirectory(frameDir, ext, archiveOutputFor(job, ext));
        if (!archived.ok) return archived;
        result.outputPath = archived.outputPath;
        result.outputBytes = archived.outputBytes;
    }
    if (progress) progress(100);
    return result;
}

ConversionResult FfmpegEngine::extractAudio(const ConversionJob& job, ProgressFn progress) {
    if (!available()) return fail(QStringLiteral("engine_missing"), QStringLiteral("缺少 FFmpeg，暂时不能提取声音。"));
    if (!QFileInfo::exists(job.inputPath)) return fail(QStringLiteral("input_missing"), QStringLiteral("原文件找不到了。"));
    if (job.outputPath.isEmpty()) return fail(QStringLiteral("output_denied"), QStringLiteral("没有输出路径。"));
    QDir().mkpath(QFileInfo(job.outputPath).absolutePath());
    QStringList args = {
        QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
        QStringLiteral("-nostdin"), QStringLiteral("-y"),
        QStringLiteral("-progress"), QStringLiteral("pipe:1"), QStringLiteral("-nostats"),
        QStringLiteral("-i"), job.inputPath,
        QStringLiteral("-vn"), QStringLiteral("-c:a"), QStringLiteral("libmp3lame"),
        QStringLiteral("-b:a"), QStringLiteral("192k"), job.outputPath,
    };
    QString error;
    auto report = [&](int) { if (progress) progress(30); };
    if (!runFfmpeg(args, 15 * 60 * 1000, report, &error)) {
        QFile::remove(job.outputPath);
        const QString lower = error.toLower();
        if (lower.contains(QStringLiteral("does not contain any stream"))
            || lower.contains(QStringLiteral("matches no streams"))) {
            return fail(QStringLiteral("no_audio"),
                        QStringLiteral("这个文件里没有音轨，提取不了声音。换一个有声音的视频试试。"));
        }
        if (lower.contains(QStringLiteral("invalid data found"))) {
            return fail(QStringLiteral("bad_input"),
                        QStringLiteral("这个文件读不出来，可能已经损坏，或者并不是真正的视频。"));
        }
        return fail(QStringLiteral("engine_failed"), error);
    }
    if (progress) progress(100);
    ConversionResult result;
    result.ok = true;
    result.outputPath = job.outputPath;
    result.outputBytes = QFileInfo(job.outputPath).size();
    return result;
}

ConversionResult FfmpegEngine::toGif(const ConversionJob& job, ProgressFn progress) {
    if (!available()) return fail(QStringLiteral("engine_missing"), QStringLiteral("缺少 FFmpeg，暂时不能转 GIF。"));
    if (!QFileInfo::exists(job.inputPath)) return fail(QStringLiteral("input_missing"), QStringLiteral("原视频找不到了。"));
    if (job.outputPath.isEmpty()) return fail(QStringLiteral("output_denied"), QStringLiteral("没有输出路径。"));
    QDir().mkpath(QFileInfo(job.outputPath).absolutePath());
    const int fps = qBound(2, job.options.gifFps, 30);
    const QString filter = QStringLiteral("fps=%1,scale=480:-1:flags=lanczos,split[s0][s1];[s0]palettegen=max_colors=256[p];[s1][p]paletteuse")
                               .arg(fps);
    QStringList args = {
        QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
        QStringLiteral("-nostdin"), QStringLiteral("-y"),
        QStringLiteral("-progress"), QStringLiteral("pipe:1"), QStringLiteral("-nostats"),
        QStringLiteral("-i"), job.inputPath,
        QStringLiteral("-vf"), filter, QStringLiteral("-loop"), QStringLiteral("0"), job.outputPath,
    };
    QString error;
    auto report = [&](int) { if (progress) progress(40); };
    if (!runFfmpeg(args, 20 * 60 * 1000, report, &error)) return fail(QStringLiteral("engine_failed"), error);
    if (progress) progress(100);
    ConversionResult result;
    result.ok = true;
    result.outputPath = job.outputPath;
    result.outputBytes = QFileInfo(job.outputPath).size();
    return result;
}

ConversionResult FfmpegEngine::transcode(const ConversionJob& job, ProgressFn progress) {
    if (!available()) return fail(QStringLiteral("engine_missing"), QStringLiteral("缺少 FFmpeg，暂时不能转换音视频。"));
    if (!QFileInfo::exists(job.inputPath)) return fail(QStringLiteral("input_missing"), QStringLiteral("原文件找不到了。"));
    if (job.outputPath.isEmpty()) return fail(QStringLiteral("output_denied"), QStringLiteral("没有输出路径。"));
    QDir().mkpath(QFileInfo(job.outputPath).absolutePath());
    const QString target = job.options.targetFormat.toLower();
    const bool videoTarget = target == QStringLiteral("mp4") || target == QStringLiteral("webm")
                             || target == QStringLiteral("mkv");
    QStringList args = {
        QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
        QStringLiteral("-nostdin"), QStringLiteral("-y"),
        QStringLiteral("-progress"), QStringLiteral("pipe:1"), QStringLiteral("-nostats"),
        QStringLiteral("-i"), job.inputPath,
    };
    if (target == QStringLiteral("mp3")) {
        args << QStringLiteral("-vn") << QStringLiteral("-c:a") << QStringLiteral("libmp3lame")
             << QStringLiteral("-q:a") << QStringLiteral("2");
    } else if (target == QStringLiteral("wav")) {
        args << QStringLiteral("-vn") << QStringLiteral("-c:a") << QStringLiteral("pcm_s16le");
    } else if (target == QStringLiteral("m4a")) {
        args << QStringLiteral("-vn") << QStringLiteral("-c:a") << QStringLiteral("aac")
             << QStringLiteral("-b:a") << QStringLiteral("192k");
    } else if (target == QStringLiteral("flac")) {
        args << QStringLiteral("-vn") << QStringLiteral("-c:a") << QStringLiteral("flac");
    } else if (videoTarget) {
        // 视频转视频：先缩放，再按 CRF 或目标体积选码率。
        if (job.options.videoMaxHeight > 0) {
            args << QStringLiteral("-vf")
                 << QStringLiteral("scale=-2:min(ih\\,%1)").arg(job.options.videoMaxHeight);
        }
        qint64 targetBitrate = 0;
        if (job.options.videoTargetBytes > 0) {
            const double duration = probeDurationSeconds(job.inputPath);
            if (duration > 0.5) {
                const double raw = job.options.videoTargetBytes * 8.0 / duration - 128000.0;
                targetBitrate = static_cast<qint64>(qBound(300000.0, raw, 20000000.0));
            }
        }
        if (target == QStringLiteral("webm")) {
            args << QStringLiteral("-c:v") << QStringLiteral("libvpx-vp9");
            if (targetBitrate > 0) {
                args << QStringLiteral("-b:v") << QString::number(targetBitrate)
                     << QStringLiteral("-maxrate") << QString::number(targetBitrate * 3 / 2)
                     << QStringLiteral("-bufsize") << QString::number(targetBitrate * 2);
            } else {
                const int crf = job.options.videoCrf > 0 ? job.options.videoCrf : 32;
                args << QStringLiteral("-crf") << QString::number(crf) << QStringLiteral("-b:v") << QStringLiteral("0");
            }
            args << QStringLiteral("-c:a") << QStringLiteral("libopus")
                 << QStringLiteral("-b:a") << QStringLiteral("128k");
        } else {
            args << QStringLiteral("-c:v") << QStringLiteral("libx264")
                 << QStringLiteral("-preset") << QStringLiteral("medium");
            if (targetBitrate > 0) {
                args << QStringLiteral("-b:v") << QString::number(targetBitrate)
                     << QStringLiteral("-maxrate") << QString::number(targetBitrate * 3 / 2)
                     << QStringLiteral("-bufsize") << QString::number(targetBitrate * 2);
            } else {
                const int crf = job.options.videoCrf > 0 ? job.options.videoCrf : 23;
                args << QStringLiteral("-crf") << QString::number(crf);
            }
            args << QStringLiteral("-c:a") << QStringLiteral("aac")
                 << QStringLiteral("-b:a") << QStringLiteral("128k");
            if (target == QStringLiteral("mp4")) {
                args << QStringLiteral("-movflags") << QStringLiteral("+faststart");
            }
        }
    } else {
        args << QStringLiteral("-c:v") << QStringLiteral("libx264") << QStringLiteral("-crf") << QStringLiteral("23")
             << QStringLiteral("-preset") << QStringLiteral("medium") << QStringLiteral("-c:a") << QStringLiteral("aac")
             << QStringLiteral("-b:a") << QStringLiteral("192k") << QStringLiteral("-movflags") << QStringLiteral("+faststart");
    }
    args << job.outputPath;
    QString error;
    auto report = [&](int) { if (progress) progress(30); };
    if (!runFfmpeg(args, 30 * 60 * 1000, report, &error)) return fail(QStringLiteral("engine_failed"), error);
    if (progress) progress(100);
    ConversionResult result;
    result.ok = true;
    result.outputPath = job.outputPath;
    result.outputBytes = QFileInfo(job.outputPath).size();
    if (videoTarget && job.options.videoMaxHeight > 0) {
        result.note = QStringLiteral("已限制在 %1p").arg(job.options.videoMaxHeight);
    }
    return result;
}

} // namespace convert
