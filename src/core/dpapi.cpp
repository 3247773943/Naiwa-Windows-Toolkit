#include "core/dpapi.h"

#include <QByteArray>
#include <QString>

#include <windows.h>
#include <wincrypt.h>

namespace dpapi {
namespace {

constexpr const char* kPrefix = "dpapi:";

QString lastErrorText(const char* api) {
    return QStringLiteral("%1 失败（错误码 %2）").arg(QString::fromLatin1(api)).arg(GetLastError());
}

}  // namespace

bool available() { return true; }

bool isEncrypted(const QString& value) { return value.startsWith(QString::fromLatin1(kPrefix)); }

QString protect(const QString& text, QString* error) {
    const QByteArray raw = text.toUtf8();
    DATA_BLOB in{};
    in.cbData = static_cast<DWORD>(raw.size());
    in.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(raw.constData()));
    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"AccelBall campus password", nullptr, nullptr, nullptr, 0, &out)) {
        if (error != nullptr) *error = lastErrorText("CryptProtectData");
        return {};
    }
    const QByteArray cipher(reinterpret_cast<const char*>(out.pbData), static_cast<int>(out.cbData));
    LocalFree(out.pbData);
    return QString::fromLatin1(kPrefix) + QString::fromLatin1(cipher.toBase64());
}

QString unprotect(const QString& value, QString* error) {
    if (!isEncrypted(value)) return value;
    const QByteArray cipher = QByteArray::fromBase64(value.mid(static_cast<int>(qstrlen(kPrefix))).toLatin1());
    DATA_BLOB in{};
    in.cbData = static_cast<DWORD>(cipher.size());
    in.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(cipher.constData()));
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, 0, &out)) {
        if (error != nullptr) *error = lastErrorText("CryptUnprotectData");
        return {};
    }
    const QByteArray plain(reinterpret_cast<const char*>(out.pbData), static_cast<int>(out.cbData));
    LocalFree(out.pbData);
    return QString::fromUtf8(plain);
}

}  // namespace dpapi
