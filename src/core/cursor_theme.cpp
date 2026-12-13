// 备忘：只改 HKCU 的 Cursors，不动系统目录；装之前先把原来的 17 个值备份。
// Windows 会优先用 .cur 里自带的最接近帧，不会按 CursorBaseSize 缩放自定义 .cur，
// 所以这里按目标尺寸重新生成单帧 .cur，热点按原图比例缩放。
#include "core/cursor_theme.h"

#include "core/log.h"
#include "core/paths.h"

#include <QBuffer>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSettings>

#include <iterator>

#include <windows.h>

namespace cursor_theme {
namespace {

QSettings cursorSettings() {
    return QSettings(QStringLiteral("HKEY_CURRENT_USER\\Control Panel\\Cursors"),
                     QSettings::NativeFormat);
}

QSettings schemeSettings() {
    return QSettings(QStringLiteral("HKEY_CURRENT_USER\\Control Panel\\Cursors\\Schemes"),
                     QSettings::NativeFormat);
}

QString readDefaultScheme() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\Cursors", 0, KEY_READ, &key)
        != ERROR_SUCCESS) {
        return QString();
    }
    DWORD type = 0;
    DWORD bytes = 0;
    LONG result = RegQueryValueExW(key, nullptr, nullptr, &type, nullptr, &bytes);
    QString value;
    if (result == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ)
        && bytes >= sizeof(wchar_t)) {
        QByteArray buffer(int(bytes), '\0');
        result = RegQueryValueExW(key, nullptr, nullptr, &type,
                                  reinterpret_cast<LPBYTE>(buffer.data()), &bytes);
        if (result == ERROR_SUCCESS) {
            value = QString::fromWCharArray(
                reinterpret_cast<const wchar_t*>(buffer.constData()));
        }
    }
    RegCloseKey(key);
    return value;
}

bool writeDefaultScheme(const QString& name) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Control Panel\\Cursors", 0, nullptr,
                        REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &key, nullptr)
        != ERROR_SUCCESS) {
        return false;
    }
    const DWORD bytes = DWORD((name.size() + 1) * sizeof(wchar_t));
    const LONG result = RegSetValueExW(key, nullptr, 0, REG_SZ,
                                       reinterpret_cast<const BYTE*>(name.utf16()), bytes);
    RegCloseKey(key);
    return result == ERROR_SUCCESS;
}

// Windows 自带方案“Windows Default”里 17 个角色的先后顺序：注册表按这个顺序用逗号拼起来。
const char* const kSchemeRoles[] = {
    "Arrow",   "Help",       "AppStarting", "Wait",     "Crosshair", "IBeam",
    "NWPen",   "No",         "SizeNS",      "SizeWE",   "SizeNWSE",  "SizeNESW",
    "SizeAll", "UpArrow",    "Hand",        "Pin",      "Person",
};

QString expandEnvironmentPath(const QString& path) {
    if (path.isEmpty()) {
        return QString();
    }
    wchar_t expanded[32768] = {};
    const DWORD length = ExpandEnvironmentStringsW(
        reinterpret_cast<LPCWSTR>(path.utf16()), expanded,
        static_cast<DWORD>(std::size(expanded)));
    return (length > 0 && length < std::size(expanded))
               ? QString::fromWCharArray(expanded, int(length - 1))
               : path;
}

QString resolveExistingFile(const QString& path) {
    const QString native = QDir::toNativeSeparators(expandEnvironmentPath(path));
    return (!native.isEmpty() && QFileInfo::exists(native)) ? native : QString();
}

// 各角色对应的 Windows 自带光标文件；方案里留空（表示“用系统内置”）时靠这张表兜底。
QString builtinNativeCursorName(const QString& role) {
    if (role == QStringLiteral("Arrow")) return QStringLiteral("aero_arrow.cur");
    if (role == QStringLiteral("Help")) return QStringLiteral("aero_helpsel.cur");
    if (role == QStringLiteral("AppStarting")) return QStringLiteral("aero_working.ani");
    if (role == QStringLiteral("Wait")) return QStringLiteral("aero_busy.ani");
    if (role == QStringLiteral("Crosshair")) return QStringLiteral("cross_r.cur");
    if (role == QStringLiteral("IBeam")) return QStringLiteral("beam_r.cur");
    if (role == QStringLiteral("NWPen")) return QStringLiteral("aero_pen.cur");
    if (role == QStringLiteral("No")) return QStringLiteral("aero_unavail.cur");
    if (role == QStringLiteral("SizeNS")) return QStringLiteral("aero_ns.cur");
    if (role == QStringLiteral("SizeWE")) return QStringLiteral("aero_ew.cur");
    if (role == QStringLiteral("SizeNWSE")) return QStringLiteral("aero_nwse.cur");
    if (role == QStringLiteral("SizeNESW")) return QStringLiteral("aero_nesw.cur");
    if (role == QStringLiteral("SizeAll")) return QStringLiteral("aero_move.cur");
    if (role == QStringLiteral("UpArrow")) return QStringLiteral("aero_up.cur");
    if (role == QStringLiteral("Hand")) return QStringLiteral("aero_link.cur");
    if (role == QStringLiteral("Pin")) return QStringLiteral("aero_pin.cur");
    if (role == QStringLiteral("Person")) return QStringLiteral("aero_person.cur");
    return QString();
}

QString defaultNativeCursorFile(const QString& role) {
    const QString root = qEnvironmentVariable("SystemRoot", QStringLiteral("C:\\Windows"));
    const QString dir = QDir(root).filePath(QStringLiteral("Cursors"));

    int index = -1;
    for (int i = 0; i < int(std::size(kSchemeRoles)); ++i) {
        if (role == QLatin1String(kSchemeRoles[i])) {
            index = i;
            break;
        }
    }
    // 优先读系统自己的“Windows Default”方案：不同 Windows 版本的自带文件名不全一样。
    if (index >= 0) {
        const QStringList scheme =
            QSettings(QStringLiteral("HKEY_CURRENT_USER\\Control Panel\\Cursors\\Schemes"),
                      QSettings::NativeFormat)
                .value(QStringLiteral("Windows Default"))
                .toString()
                .split(QLatin1Char(','), Qt::KeepEmptyParts);
        if (index < scheme.size()) {
            const QString file = resolveExistingFile(scheme.at(index));
            if (!file.isEmpty()) {
                return file;
            }
        }
    }
    const QString name = builtinNativeCursorName(role);
    return name.isEmpty() ? QString() : resolveExistingFile(QDir(dir).filePath(name));
}

QString errorText(const QString& text) {
    return text.isEmpty() ? QStringLiteral("未知错误") : text;
}

struct CursorSource {
    int width = 32;
    int height = 32;
    int hotX = 0;
    int hotY = 0;
};

bool readCursorSource(const QString& path, CursorSource* out, QString* error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error != nullptr) {
            *error = QStringLiteral("内置光标缺失：%1").arg(path);
        }
        return false;
    }
    const QByteArray bytes = file.readAll();
    if (bytes.size() < 22 || quint8(bytes.at(0)) != 0 || quint8(bytes.at(1)) != 0
        || quint8(bytes.at(2)) != 2) {
        if (error != nullptr) {
            *error = QStringLiteral("内置光标格式不对：%1").arg(path);
        }
        return false;
    }
    const int count = quint8(bytes.at(4)) | (quint8(bytes.at(5)) << 8);
    if (count <= 0 || bytes.size() < 6 + count * 16) {
        if (error != nullptr) {
            *error = QStringLiteral("内置光标没有可用帧：%1").arg(path);
        }
        return false;
    }
    int best = -1;
    int bestSize = -1;
    for (int i = 0; i < count; ++i) {
        const int offset = 6 + i * 16;
        const int width = quint8(bytes.at(offset)) == 0 ? 256 : quint8(bytes.at(offset));
        const int height = quint8(bytes.at(offset + 1)) == 0 ? 256 : quint8(bytes.at(offset + 1));
        const int dimension = qMin(width, height);
        if (dimension > bestSize) {
            bestSize = dimension;
            best = i;
        }
    }
    if (best < 0) {
        return false;
    }
    const int offset = 6 + best * 16;
    out->width = quint8(bytes.at(offset)) == 0 ? 256 : quint8(bytes.at(offset));
    out->height = quint8(bytes.at(offset + 1)) == 0 ? 256 : quint8(bytes.at(offset + 1));
    out->hotX = quint8(bytes.at(offset + 4)) | (quint8(bytes.at(offset + 5)) << 8);
    out->hotY = quint8(bytes.at(offset + 6)) | (quint8(bytes.at(offset + 7)) << 8);
    return true;
}

QByteArray makeCursorFrame(const QImage& sourceImage, const CursorSource& source, int pixels) {
    const QImage image = sourceImage.convertToFormat(QImage::Format_ARGB32)
                             .scaled(pixels, pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const int maskRow = ((pixels + 31) / 32) * 4;
    const int maskBytes = maskRow * pixels;
    const int imageBytes = pixels * pixels * 4;

    QByteArray frame;
    QDataStream stream(&frame, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    stream << quint32(40) << qint32(pixels) << qint32(pixels * 2) << quint16(1)
           << quint16(32) << quint32(0) << quint32(imageBytes);
    stream << qint32(0) << qint32(0) << quint32(0) << quint32(0);

    for (int y = pixels - 1; y >= 0; --y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = 0; x < pixels; ++x) {
            const QRgb pixel = row[x];
            const uchar alpha = qAlpha(pixel);
            stream << quint8(alpha == 0 ? 0 : qBlue(pixel))
                   << quint8(alpha == 0 ? 0 : qGreen(pixel))
                   << quint8(alpha == 0 ? 0 : qRed(pixel))
                   << quint8(alpha);
        }
    }
    frame.append(QByteArray(maskBytes, '\0'));
    return frame;
}

QByteArray makeCursor(const Role& role, int pixels, QString* error) {
    CursorSource source;
    if (!readCursorSource(QStringLiteral(":/cursors/") + role.file, &source, error)) {
        return QByteArray();
    }
    const QString preview = QStringLiteral(":/cursors/preview/")
                                + QFileInfo(role.file).completeBaseName() + QStringLiteral(".png");
    const QImage image(preview);
    if (image.isNull()) {
        if (error != nullptr) {
            *error = QStringLiteral("内置光标预览缺失：%1").arg(preview);
        }
        return QByteArray();
    }

    // 提醒（Windows）：系统会按当前光标尺寸挑 .cur 里最接近的一帧；如果文件里同时放 32，
    // 用户在 96 px 时仍会拿到 32。这里只生成用户要的那一帧，系统没有别的尺寸可选。
    const int size = pixels;
    const QByteArray frame = makeCursorFrame(image, source, size);

    QByteArray out;
    QDataStream header(&out, QIODevice::WriteOnly);
    header.setByteOrder(QDataStream::LittleEndian);
    header << quint16(0) << quint16(2) << quint16(1);
    const int hotX = qBound(0, qRound(double(source.hotX) * size / qMax(1, source.width)), size - 1);
    const int hotY = qBound(0, qRound(double(source.hotY) * size / qMax(1, source.height)), size - 1);
    header << quint8(size >= 256 ? 0 : size) << quint8(size >= 256 ? 0 : size)
           << quint8(0) << quint8(0);
    header << quint16(hotX) << quint16(hotY);
    header << quint32(frame.size()) << quint32(22);
    out.append(frame);
    return out;
}

}  // namespace

const QVector<Role>& roles() {
    static const QVector<Role> list = {
        {QStringLiteral("Arrow"), QStringLiteral("正常选择"), QStringLiteral("normal_select.cur")},
        {QStringLiteral("IBeam"), QStringLiteral("文本选择"), QStringLiteral("text_select.cur")},
        {QStringLiteral("Hand"), QStringLiteral("链接选择"), QStringLiteral("link_select.cur")},
        {QStringLiteral("AppStarting"), QStringLiteral("后台运行"), QStringLiteral("working_in_background.cur")},
        {QStringLiteral("SizeNS"), QStringLiteral("垂直调整"), QStringLiteral("vertical_resize.cur")},
        {QStringLiteral("SizeWE"), QStringLiteral("水平调整"), QStringLiteral("horizontal_resize.cur")},
        {QStringLiteral("SizeNWSE"), QStringLiteral("斜向调整 1"), QStringLiteral("diagonal_resize_nwse.cur")},
        {QStringLiteral("SizeNESW"), QStringLiteral("斜向调整 2"), QStringLiteral("diagonal_resize_nesw.cur")},
        {QStringLiteral("SizeAll"), QStringLiteral("移动"), QStringLiteral("move.cur")},
        {QStringLiteral("Help"), QStringLiteral("帮助选择"), QStringLiteral("help_select.cur")},
        {QStringLiteral("No"), QStringLiteral("不可用"), QStringLiteral("unavailable.cur")},
        {QStringLiteral("Wait"), QStringLiteral("忙碌"), QStringLiteral("busy.cur")},
        {QStringLiteral("UpArrow"), QStringLiteral("候选选择"), QStringLiteral("alternate_select.cur")},
        {QStringLiteral("Crosshair"), QStringLiteral("精确选择"), QStringLiteral("precision_select.cur")},
        {QStringLiteral("NWPen"), QStringLiteral("手写"), QStringLiteral("handwriting.cur")},
        {QStringLiteral("Pin"), QStringLiteral("位置选择"), QStringLiteral("location_select.cur")},
        {QStringLiteral("Person"), QStringLiteral("个人选择"), QStringLiteral("person_select.cur")},
    };
    return list;
}

namespace {
constexpr int kCacheSchema = 2;

int expectedCursorFileSize(int pixels) {
    const int maskRow = ((pixels + 31) / 32) * 4;
    return 22 + 40 + pixels * pixels * 4 + maskRow * pixels;
}

bool cursorCacheValid(const QString& dir, int pixels) {
    QFile stamp(QDir(dir).filePath(QStringLiteral(".cache")));
    if (!stamp.open(QIODevice::ReadOnly)
        || stamp.readAll().trimmed() != QByteArray::number(kCacheSchema)) {
        return false;
    }
    const qint64 expected = expectedCursorFileSize(pixels);
    for (const Role& role : roles()) {
        const QFileInfo info(QDir(dir).filePath(role.file));
        if (!info.exists() || info.size() != expected) {
            return false;
        }
    }
    return true;
}
}  // namespace

QString installDir() {
    return QDir(paths::cursorDir()).filePath(QStringLiteral("NaiwaCursors"));
}

QString backupFile() {
    return QDir(paths::cursorDir()).filePath(QStringLiteral("backup/previous.json"));
}

QString currentArrowPath() {
    QSettings s = cursorSettings();
    return s.value(QStringLiteral("Arrow")).toString();
}

int size() {
    QSettings s = cursorSettings();
    const int value = s.value(QStringLiteral("CursorBaseSize"), 32).toInt();
    return qBound(kMinSize, value, kMaxSize);
}

UINT systemCursorId(const QString& key) {
    if (key == QLatin1String("Arrow")) {
        return 32512u;  // OCR_NORMAL
    }
    if (key == QLatin1String("IBeam")) {
        return 32513u;  // OCR_IBEAM
    }
    if (key == QLatin1String("Wait")) {
        return 32514u;  // OCR_WAIT
    }
    if (key == QLatin1String("Crosshair")) {
        return 32515u;  // OCR_CROSS
    }
    if (key == QLatin1String("UpArrow")) {
        return 32516u;  // OCR_UP
    }
    if (key == QLatin1String("SizeNWSE")) {
        return 32642u;  // OCR_SIZENWSE
    }
    if (key == QLatin1String("SizeNESW")) {
        return 32643u;  // OCR_SIZENESW
    }
    if (key == QLatin1String("SizeWE")) {
        return 32644u;  // OCR_SIZEWE
    }
    if (key == QLatin1String("SizeNS")) {
        return 32645u;  // OCR_SIZENS
    }
    if (key == QLatin1String("SizeAll")) {
        return 32646u;  // OCR_SIZEALL
    }
    if (key == QLatin1String("No")) {
        return 32648u;  // OCR_NO
    }
    if (key == QLatin1String("Hand")) {
        return 32649u;  // OCR_HAND
    }
    if (key == QLatin1String("AppStarting")) {
        return 32650u;  // OCR_APPSTARTING
    }
    if (key == QLatin1String("Help")) {
        return 32651u;  // OCR_HELP
    }
    if (key == QLatin1String("Pin")) {
        return 32671u;  // OCR_PIN
    }
    if (key == QLatin1String("Person")) {
        return 32672u;  // OCR_PERSON
    }
    // NWPen 没有独立的 SetSystemCursor 槽位，保留注册表值即可。
    return 0;
}

int nativeCursorPixels(int logicalPixels) {
    // 提醒（光标）：SetSystemCursor 不会替我们做 DPI 缩放；Windows 原生光标在
    // 150% 缩放下的等效尺寸是 32 逻辑 px 的 1.5 倍。这里只用于“还原原生”，
    // 不参与奶娃光标的生成尺寸，避免把用户选过的 96 px 当成原生大小。
    const UINT dpi = GetDpiForSystem();
    const int logical = qBound(kMinSize, logicalPixels > 0 ? logicalPixels : kMinSize, kMaxSize);
    const int scaled = qRound(double(logical) * (dpi > 0 ? dpi : 96) / 96.0);
    return qBound(kMinSize, scaled, kMaxSize);
}

int applyCursorEntries(int pixels, bool useDefaultForEmpty) {
    QSettings settings = cursorSettings();
    // 提醒（光标）：LoadImageW 传 0 会按当前系统光标尺寸缩放，旧会话是 64 时会永远装回 64。
    const int value = qBound(kMinSize, pixels > 0 ? pixels : size(), kMaxSize);
    int applied = 0;
    for (const Role& role : roles()) {
        const UINT id = systemCursorId(role.key);
        if (id == 0) {
            continue;
        }
        const QString configured = settings.value(role.key).toString();
        QString native;
        HCURSOR icon = nullptr;
        if (!configured.isEmpty()) {
            wchar_t expanded[32768] = {};
            const DWORD length = ExpandEnvironmentStringsW(
                reinterpret_cast<LPCWSTR>(configured.utf16()), expanded,
                static_cast<DWORD>(std::size(expanded)));
            native = (length > 0 && length < std::size(expanded))
                         ? QString::fromWCharArray(expanded, int(length - 1))
                         : configured;
            native = QDir::toNativeSeparators(native);

            // 提醒（Windows）：LoadCursorFromFile 会按系统当前光标尺寸缩放；这里用
            // LoadImageW 取 .cur 自带的那一帧，再用 SetSystemCursor 逐项替换。
            // KB5120998 之后 SPI_SETCURSORS 会返回 FALSE/6，不能再作为唯一刷新路径。
            icon = static_cast<HCURSOR>(LoadImageW(
                nullptr, reinterpret_cast<LPCWSTR>(native.utf16()), IMAGE_CURSOR, value, value,
                LR_LOADFROMFILE));
            if (icon == nullptr) {
                applog::warn(QStringLiteral("光标文件加载失败：%1（%2）")
                                 .arg(native)
                                 .arg(GetLastError()));
            }
        }

        if (icon == nullptr && useDefaultForEmpty) {
            // 备份里的空值表示系统默认角色，只能按系统自带文件还原。SetSystemCursor 换过之后
            // LoadCursor 拿回来的就是被换上去的那一枚，拿它兜底等于把奶娃光标又装一遍——
            // “恢复系统光标”点了没反应，箭头一直是奶娃的，原因就在这里。
            const QString fallback = defaultNativeCursorFile(role.key);
            if (!fallback.isEmpty()) {
                icon = static_cast<HCURSOR>(LoadImageW(
                    nullptr, reinterpret_cast<LPCWSTR>(fallback.utf16()), IMAGE_CURSOR,
                    value, value, LR_LOADFROMFILE));
            }
            if (icon == nullptr) {
                applog::warn(QStringLiteral("没有找到 %1 的系统默认光标文件，这一项先跳过")
                                 .arg(role.key));
            }
        }
        if (icon == nullptr) {
            continue;
        }
        if (!SetSystemCursor(icon, id)) {
            const DWORD code = GetLastError();
            DestroyCursor(icon);
            applog::warn(QStringLiteral("SetSystemCursor 失败：%1（%2）").arg(role.key).arg(code));
            continue;
        }
        ++applied;
    }
    return applied;
}

int applySystemCursors(int pixels) {
    return applyCursorEntries(pixels, false);
}

int applyNativeCursors(int pixels) {
    return applyCursorEntries(pixels, true);
}

bool install(QString* error, int pixels) {
    const int value = qBound(kMinSize, pixels > 0 ? pixels : size(), kMaxSize);
    const QString dir = QDir(installDir()).filePath(QString::number(value));
    if (!QDir().mkpath(dir)) {
        if (error != nullptr) {
            *error = QStringLiteral("无法创建光标目录：%1").arg(dir);
        }
        return false;
    }

    QStringList installedPaths;
    const bool cached = cursorCacheValid(dir, value);
    if (!cached) {
        for (const Role& role : roles()) {
            const QByteArray data = makeCursor(role, value, error);
            if (data.isEmpty()) {
                return false;
            }
            const QString target = QDir(dir).filePath(role.file);
            QSaveFile out(target);
            if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size()
                || !out.commit()) {
                if (error != nullptr) {
                    *error = QStringLiteral("写入光标失败：%1").arg(target);
                }
                return false;
            }
        }
        // 只在整目录写完后落 stamp；中途失败下次会重新生成，避免半套光标被复用。
        QSaveFile stamp(QDir(dir).filePath(QStringLiteral(".cache")));
        if (stamp.open(QIODevice::WriteOnly)) {
            stamp.write(QByteArray::number(kCacheSchema));
            stamp.commit();
        }
    }
    for (const Role& role : roles()) {
        installedPaths << QDir::toNativeSeparators(QDir(dir).filePath(role.file));
    }

    if (!QFile::exists(backupFile())) {
        QJsonObject backup;
        QSettings s = cursorSettings();
        for (const Role& role : roles()) {
            backup.insert(role.key, s.value(role.key).toString());
        }
        backup.insert(QStringLiteral("_base_size"), s.value(QStringLiteral("CursorBaseSize"), 32).toInt());
        backup.insert(QStringLiteral("_default_scheme"), readDefaultScheme());
        QSaveFile file(backupFile());
        if (!file.open(QIODevice::WriteOnly)) {
            if (error != nullptr) {
                *error = QStringLiteral("无法保存原光标备份：%1").arg(backupFile());
            }
            return false;
        }
        file.write(QJsonDocument(backup).toJson(QJsonDocument::Indented));
        if (!file.commit()) {
            if (error != nullptr) {
                *error = QStringLiteral("原光标备份提交失败");
            }
            return false;
        }
    }

    QSettings s = cursorSettings();
    for (int i = 0; i < roles().size(); ++i) {
        s.setValue(roles().at(i).key, installedPaths.at(i));
    }
    s.setValue(QStringLiteral("CursorBaseSize"), value);
    s.sync();

    QSettings schemes = schemeSettings();
    schemes.setValue(QStringLiteral("NaiwaCursors"), installedPaths.join(QLatin1Char(',')));
    schemes.sync();

    const int applied = applySystemCursors(value);
    if (applied <= 0) {
        if (error != nullptr) {
            *error = QStringLiteral("光标文件已写入，但系统没有接受任何一项；请确认当前账户有权修改鼠标指针。");
        }
        return false;
    }
    // 提醒（光标）：广播刷新不能阻塞 UI；SetSystemCursor 已即时生效，通知只是让
    // 仍缓存窗口光标的程序尽快刷新，用异步版本，避免全屏程序把启用按钮卡住。
    SendNotifyMessageW(HWND_BROADCAST, WM_SETTINGCHANGE, SPI_SETCURSORS, 0);
    applog::info(QStringLiteral("奶娃光标已启用：%1 px，%2，系统接受 %3 项")
                     .arg(value)
                     .arg(dir)
                     .arg(applied));
    return true;
}

bool setSize(int pixels, QString* error) {
    const int value = qBound(kMinSize, pixels, kMaxSize);
    QSettings s = cursorSettings();
    s.setValue(QStringLiteral("CursorBaseSize"), value);
    s.sync();
    if (isInstalled()) {
        return install(error, value);
    }
    // 未安装奶娃光标时只改注册表；系统光标方案刷新失败不再冒充整体失败。
    SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
    applog::info(QStringLiteral("光标大小：%1 px").arg(value));
    return true;
}

bool isInstalled() {
    const QString arrow = currentArrowPath();
    if (!arrow.contains(QStringLiteral("NaiwaCursors"), Qt::CaseInsensitive)) {
        return false;
    }
    return QFileInfo::exists(arrow);
}

bool restore(QString* error) {
    QFile file(backupFile());
    if (!file.open(QIODevice::ReadOnly)) {
        if (error != nullptr) {
            *error = QStringLiteral("没有找到原光标备份，请到 Windows 鼠标设置里点“使用默认值”。");
        }
        return false;
    }
    const QJsonObject backup = QJsonDocument::fromJson(file.readAll()).object();
    if (backup.isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("原光标备份为空，请到 Windows 鼠标设置里恢复默认。");
        }
        return false;
    }

    QSettings s = cursorSettings();
    // 提醒（光标）：旧备份没有 _base_size，按 Windows 默认 32 逻辑 px 收回；
    // 实际 SetSystemCursor 的位图要按系统 DPI 放大，否则 150% 下会明显偏小。
    const int baseSize = backup.contains(QStringLiteral("_base_size"))
                             ? backup.value(QStringLiteral("_base_size")).toInt(32)
                             : 32;
    const int nativePixels = nativeCursorPixels(baseSize);
    s.setValue(QStringLiteral("CursorBaseSize"), qBound(kMinSize, baseSize, kMaxSize));

    // 提醒（光标）：旧版还原只写回 17 个角色，没有处理 (Default) 方案名；
    // 如果之前测试把 (Default) 留成了 NaiwaCursors，Windows 下次刷新仍会混入奶娃光标。
    QString targetDefault = backup.value(QStringLiteral("_default_scheme")).toString();
    if (targetDefault.contains(QStringLiteral("NaiwaCursors"), Qt::CaseInsensitive)) {
        targetDefault.clear();
    }
    if (targetDefault.isEmpty()) {
        const QString currentDefault = readDefaultScheme();
        targetDefault = currentDefault.contains(QStringLiteral("NaiwaCursors"), Qt::CaseInsensitive)
                            ? QStringLiteral("Windows Default")
                            : currentDefault;
    }
    if (targetDefault.isEmpty()) {
        targetDefault = QStringLiteral("Windows Default");
    }
    writeDefaultScheme(targetDefault);

    for (const Role& role : roles()) {
        QString value = backup.value(role.key).toString();
        // 备份若被上一次“启用”污染成奶娃路径，按空值处理，交给系统默认角色兜底。
        if (value.contains(QStringLiteral("NaiwaCursors"), Qt::CaseInsensitive)) {
            value.clear();
        }
        if (value.isEmpty()) {
            s.remove(role.key);
        } else {
            s.setValue(role.key, value);
        }
    }
    s.sync();

    QSettings schemes = schemeSettings();
    schemes.remove(QStringLiteral("NaiwaCursors"));
    schemes.sync();

    const int applied = applyNativeCursors(nativePixels);
    if (applied <= 0) {
        SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
    }
    SendNotifyMessageW(HWND_BROADCAST, WM_SETTINGCHANGE, SPI_SETCURSORS, 0);
    applog::info(QStringLiteral("奶娃光标已恢复，系统接受 %1 项（原尺寸 %2 px，DPI 后 %3 px，方案 %4）")
                     .arg(applied)
                     .arg(baseSize)
                     .arg(nativePixels)
                     .arg(targetDefault));
    return true;
}

}  // namespace cursor_theme
