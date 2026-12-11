// 备忘：四个 MemoryList 子命令都要显式开特权，管理员令牌默认是「禁用」状态。
// 提醒（Qt）：这里只依赖 QtCore 的字符串/JSON，不建 QApplication；服务入口也能安全调用。
#include "core/deep_boost.h"

#include "core/meminfo.h"

#include <QElapsedTimer>
#include <QJsonArray>

#include <windows.h>
#include <psapi.h>

namespace {

constexpr int kMemoryEmptyWorkingSets = 2;
constexpr int kMemoryFlushModifiedList = 3;
constexpr int kMemoryPurgeStandbyList = 4;
constexpr int kMemoryPurgeLowPriorityStandbyList = 5;
constexpr int kSystemMemoryListInformation = 0x50;
constexpr quint32 kStatusSuccess = 0;
constexpr quint32 kStatusPrivilegeNotHeld = 0xC0000061;

constexpr int kSettleMaxMs = 2200;
constexpr int kSettlePollMs = 100;
constexpr int kSettleStableHits = 3;

QString stepName(int command) {
    switch (command) {
    case kMemoryEmptyWorkingSets:
        return QStringLiteral("清系统工作集");
    case kMemoryFlushModifiedList:
        return QStringLiteral("清已修改页列表");
    case kMemoryPurgeStandbyList:
        return QStringLiteral("清待机列表");
    case kMemoryPurgeLowPriorityStandbyList:
        return QStringLiteral("清低优先级待机页");
    default:
        return QStringLiteral("未知步骤 %1").arg(command);
    }
}

using NtSetSystemInformationFn = LONG(NTAPI*)(ULONG, PVOID, ULONG);

NtSetSystemInformationFn ntSetSystemInformation() {
    static NtSetSystemInformationFn fn = []() -> NtSetSystemInformationFn {
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (ntdll == nullptr) {
            ntdll = LoadLibraryW(L"ntdll.dll");
        }
        if (ntdll == nullptr) {
            return nullptr;
        }
        return reinterpret_cast<NtSetSystemInformationFn>(
            GetProcAddress(ntdll, "NtSetSystemInformation"));
    }();
    return fn;
}

quint32 setMemoryList(int command) {
    const auto fn = ntSetSystemInformation();
    if (fn == nullptr) {
        return kStatusPrivilegeNotHeld;
    }
    ULONG arg = static_cast<ULONG>(command);
    const LONG status = fn(kSystemMemoryListInformation, &arg, sizeof(arg));
    return static_cast<quint32>(status) & 0xFFFFFFFFu;
}

QStringList defaultPrivileges() {
    return {QStringLiteral("SeProfileSingleProcessPrivilege"),
            QStringLiteral("SeIncreaseQuotaPrivilege")};
}

}  // namespace

quint64 DeepBoostResult::freedMB() const {
    return availAfterMB > availBeforeMB ? availAfterMB - availBeforeMB : 0;
}

int DeepBoostResult::cacheFreedMB() const {
    if (cacheBeforeMB < 0 || cacheAfterMB < 0) {
        return 0;
    }
    return cacheBeforeMB > cacheAfterMB ? cacheBeforeMB - cacheAfterMB : 0;
}

bool DeepBoostResult::ok() const {
    for (const DeepStep& step : steps) {
        if (step.ok) {
            return true;
        }
    }
    return false;
}

QString DeepBoostResult::describe() const {
    QStringList parts;
    if (freedMB() > 0) {
        parts << QStringLiteral("可用内存 +%1 MB").arg(freedMB());
    }
    if (cacheFreedMB() > 0) {
        parts << QStringLiteral("系统缓存 -%1 MB").arg(cacheFreedMB());
    }
    if (parts.isEmpty()) {
        parts << QStringLiteral("本次释放不明显（内存可能已经很低，或系统立刻又把缓存拉了回来）");
    }
    parts << QStringLiteral("占用 %1% -> %2%").arg(percentBefore).arg(percentAfter);
    QStringList done;
    QStringList failed;
    for (const DeepStep& step : steps) {
        if (step.ok) {
            done << step.name;
        } else {
            failed << QStringLiteral("%1：%2").arg(step.name, step.status);
        }
    }
    if (!done.isEmpty()) {
        parts << QStringLiteral("已清理：") + done.join(QStringLiteral("、"));
    }
    if (!failed.isEmpty()) {
        parts << QStringLiteral("未完成 %1 项（%2）").arg(failed.size()).arg(failed.first());
    }
    return parts.join(QStringLiteral("，"));
}

QJsonObject DeepBoostResult::toJson() const {
    QJsonObject object;
    object.insert(QStringLiteral("elevated"), elevated);
    QJsonObject priv;
    for (auto it = privileges.constBegin(); it != privileges.constEnd(); ++it) {
        priv.insert(it.key(), it.value());
    }
    object.insert(QStringLiteral("privileges"), priv);
    object.insert(QStringLiteral("avail_before_mb"), static_cast<qint64>(availBeforeMB));
    object.insert(QStringLiteral("avail_after_mb"), static_cast<qint64>(availAfterMB));
    object.insert(QStringLiteral("percent_before"), percentBefore);
    object.insert(QStringLiteral("percent_after"), percentAfter);
    object.insert(QStringLiteral("cache_before_mb"),
                  cacheBeforeMB < 0 ? QJsonValue(QJsonValue::Null) : QJsonValue(cacheBeforeMB));
    object.insert(QStringLiteral("cache_after_mb"),
                  cacheAfterMB < 0 ? QJsonValue(QJsonValue::Null) : QJsonValue(cacheAfterMB));
    QJsonArray stepArray;
    for (const DeepStep& step : steps) {
        QJsonObject one;
        one.insert(QStringLiteral("name"), step.name);
        one.insert(QStringLiteral("status"), step.status);
        one.insert(QStringLiteral("ok"), step.ok);
        stepArray.append(one);
    }
    object.insert(QStringLiteral("steps"), stepArray);
    object.insert(QStringLiteral("cost_ms"), costMs);
    object.insert(QStringLiteral("strength"), strength);
    object.insert(QStringLiteral("error"), error);
    object.insert(QStringLiteral("freed_mb"), static_cast<qint64>(freedMB()));
    return object;
}

DeepBoostResult DeepBoostResult::fromJson(const QJsonObject& object) {
    DeepBoostResult result;
    result.elevated = object.value(QStringLiteral("elevated")).toBool();
    const QJsonObject priv = object.value(QStringLiteral("privileges")).toObject();
    for (auto it = priv.constBegin(); it != priv.constEnd(); ++it) {
        result.privileges.insert(it.key(), it.value().toBool());
    }
    result.availBeforeMB = static_cast<quint64>(object.value(QStringLiteral("avail_before_mb")).toDouble());
    result.availAfterMB = static_cast<quint64>(object.value(QStringLiteral("avail_after_mb")).toDouble());
    result.percentBefore = object.value(QStringLiteral("percent_before")).toInt();
    result.percentAfter = object.value(QStringLiteral("percent_after")).toInt();
    result.cacheBeforeMB = object.value(QStringLiteral("cache_before_mb")).isNull()
        ? -1 : object.value(QStringLiteral("cache_before_mb")).toInt();
    result.cacheAfterMB = object.value(QStringLiteral("cache_after_mb")).isNull()
        ? -1 : object.value(QStringLiteral("cache_after_mb")).toInt();
    for (const QJsonValue& value : object.value(QStringLiteral("steps")).toArray()) {
        const QJsonObject one = value.toObject();
        DeepStep step;
        step.name = one.value(QStringLiteral("name")).toString();
        step.status = one.value(QStringLiteral("status")).toString();
        step.ok = one.value(QStringLiteral("ok")).toBool();
        result.steps.append(step);
    }
    result.costMs = object.value(QStringLiteral("cost_ms")).toInt();
    result.strength = object.value(QStringLiteral("strength")).toString(QStringLiteral("standard"));
    result.error = object.value(QStringLiteral("error")).toString();
    return result;
}

namespace deep_boost {

QString defaultStrength() {
    return QStringLiteral("standard");
}

QStringList strengths() {
    return {QStringLiteral("gentle"), QStringLiteral("standard"), QStringLiteral("full")};
}

QVector<QPair<QString, int>> planFor(const QString& strength) {
    const QString key = strengths().contains(strength) ? strength : defaultStrength();
    QVector<int> commands;
    if (key == QStringLiteral("gentle")) {
        commands = {kMemoryFlushModifiedList, kMemoryPurgeLowPriorityStandbyList};
    } else if (key == QStringLiteral("full")) {
        commands = {kMemoryFlushModifiedList, kMemoryPurgeLowPriorityStandbyList,
                    kMemoryPurgeStandbyList, kMemoryEmptyWorkingSets};
    } else {
        commands = {kMemoryFlushModifiedList, kMemoryEmptyWorkingSets};
    }
    QVector<QPair<QString, int>> plan;
    for (int command : commands) {
        plan.append(qMakePair(stepName(command), command));
    }
    return plan;
}

QString statusText(quint32 status) {
    switch (status) {
    case kStatusSuccess:
        return QStringLiteral("成功");
    case kStatusPrivilegeNotHeld:
        return QStringLiteral("权限不足（需要管理员）");
    default:
        return QStringLiteral("失败 0x%1").arg(static_cast<qulonglong>(status), 8, 16, QLatin1Char('0'));
    }
}

bool isElevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_ELEVATION elevation{};
    DWORD size = sizeof(elevation);
    const BOOL ok = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size);
    CloseHandle(token);
    return ok != FALSE && elevation.TokenIsElevated != 0;
}

QHash<QString, bool> enablePrivileges(const QStringList& names) {
    const QStringList wanted = names.isEmpty() ? defaultPrivileges() : names;
    QHash<QString, bool> out;
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        for (const QString& name : wanted) {
            out.insert(name, false);
        }
        return out;
    }
    for (const QString& name : wanted) {
        LUID luid{};
        if (!LookupPrivilegeValueW(nullptr, reinterpret_cast<LPCWSTR>(name.utf16()), &luid)) {
            out.insert(name, false);
            continue;
        }
        TOKEN_PRIVILEGES privileges{};
        privileges.PrivilegeCount = 1;
        privileges.Privileges[0].Luid = luid;
        privileges.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        SetLastError(ERROR_SUCCESS);
        const BOOL ok = AdjustTokenPrivileges(token, FALSE, &privileges, 0, nullptr, nullptr);
        out.insert(name, ok != FALSE && GetLastError() == ERROR_SUCCESS);
    }
    CloseHandle(token);
    return out;
}

int systemCacheMB() {
    PERFORMANCE_INFORMATION info{};
    info.cb = sizeof(info);
    if (!GetPerformanceInfo(&info, sizeof(info))) {
        return -1;
    }
    const qint64 bytes = static_cast<qint64>(info.SystemCache) * static_cast<qint64>(info.PageSize);
    return static_cast<int>(bytes / (1024 * 1024));
}

DeepBoostResult deepBoost(const QString& strength) {
    DeepBoostResult result;
    result.strength = strengths().contains(strength) ? strength : defaultStrength();
    result.elevated = isElevated();
    const MemInfo before = sampleMem();
    result.availBeforeMB = before.availMB;
    result.percentBefore = before.percent;
    result.cacheBeforeMB = systemCacheMB();
    result.privileges = enablePrivileges();
    const auto plan = planFor(result.strength);
    if (plan.isEmpty()) {
        result.error = QStringLiteral("没有可执行的深度加速步骤");
        return result;
    }

    QElapsedTimer timer;
    timer.start();
    bool clearedWorkingSets = false;
    for (const auto& step : plan) {
        const quint32 status = setMemoryList(step.second);
        const bool stepOk = status == kStatusSuccess;
        result.steps.append(DeepStep{step.first, statusText(status), stepOk});
        if (step.second == kMemoryEmptyWorkingSets && stepOk) {
            clearedWorkingSets = true;
        }
    }

    MemInfo after = sampleMem();
    if (clearedWorkingSets) {
        // 清完工作集后页不是立刻回到可用列表，取 2.2 秒窗口内的最高点。
        MemInfo best = after;
        int stable = 0;
        QElapsedTimer settle;
        settle.start();
        while (settle.elapsed() < kSettleMaxMs) {
            Sleep(kSettlePollMs);
            const MemInfo current = sampleMem();
            if (!current.valid) {
                break;
            }
            if (current.availMB > best.availMB) {
                best = current;
                stable = 0;
            } else if (++stable >= kSettleStableHits) {
                break;
            }
        }
        after = best;
    }
    result.availAfterMB = after.availMB;
    result.percentAfter = after.percent;
    result.cacheAfterMB = systemCacheMB();
    result.costMs = static_cast<int>(timer.elapsed());
    if (!result.ok() && result.error.isEmpty()) {
        result.error = QStringLiteral("所有深度加速步骤都未成功（可能没有管理员权限）");
    }
    return result;
}

}  // namespace deep_boost
