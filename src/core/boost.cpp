// 备忘：普通加速只做工作集整理（EmptyWorkingSet），不杀进程、不停服务。深度加速留给 W2 服务。
#include "core/boost.h"

#include "core/meminfo.h"

#include <QElapsedTimer>

#include <windows.h>
#include <psapi.h>

BoostResult runBoost() {
    BoostResult result;
    QElapsedTimer timer;
    timer.start();

    const MemInfo before = readMemInfo();
    result.beforePercent = before.percent;

    DWORD pids[2048]{};
    DWORD needed = 0;
    if (!EnumProcesses(pids, sizeof(pids), &needed)) {
        result.error = QStringLiteral("无法枚举进程");
        return result;
    }

    const DWORD count = needed / sizeof(DWORD);
    const DWORD self = GetCurrentProcessId();
    for (DWORD i = 0; i < count; ++i) {
        const DWORD pid = pids[i];
        if (pid == 0 || pid == 4 || pid == self) {
            continue;
        }

        HANDLE process = OpenProcess(PROCESS_SET_QUOTA | PROCESS_QUERY_INFORMATION, FALSE, pid);
        if (process == nullptr) {
            process = OpenProcess(PROCESS_SET_QUOTA | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        }
        if (process == nullptr) {
            ++result.skipped;
            continue;
        }

        PROCESS_MEMORY_COUNTERS beforeCounters{};
        const bool haveBefore = GetProcessMemoryInfo(process, &beforeCounters, sizeof(beforeCounters)) != FALSE;
        const bool trimmed = EmptyWorkingSet(process) != FALSE;
        if (haveBefore && trimmed) {
            PROCESS_MEMORY_COUNTERS afterCounters{};
            if (GetProcessMemoryInfo(process, &afterCounters, sizeof(afterCounters)) != FALSE) {
                if (beforeCounters.WorkingSetSize > afterCounters.WorkingSetSize) {
                    result.freedBytes += static_cast<qint64>(beforeCounters.WorkingSetSize - afterCounters.WorkingSetSize);
                }
            }
            ++result.processes;
        } else {
            ++result.skipped;
        }
        CloseHandle(process);
    }

    const MemInfo after = readMemInfo();
    result.afterPercent = after.percent;
    result.elapsedMs = timer.elapsed();
    return result;
}
