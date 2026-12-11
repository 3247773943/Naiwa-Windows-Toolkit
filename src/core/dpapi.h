// 备忘：校园网密码可选 DPAPI 加密，密文只有当前 Windows 用户能解开；解不开就让用户重填，不静默退回明文。
#pragma once

#include <QString>

namespace dpapi {

bool available();
bool isEncrypted(const QString& value);
QString protect(const QString& text, QString* error = nullptr);
QString unprotect(const QString& value, QString* error = nullptr);

}  // namespace dpapi
