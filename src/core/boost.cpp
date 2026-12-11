#include "core/boost.h"

#include "core/log.h"
#include "core/meminfo.h"
#include "services/boost_gateway.h"

#include <QElapsedTimer>

#include <windows.h>
#include <psapi.h>

BoostTask::BoostTask(const QString& strength, QObject* parent)
    : QObject(parent), m_strength(strength) {
    setAutoDelete(true);
}

void BoostTask::run() {
    const BoostOutcome outcome = boost_gateway::run(m_strength);

    BoostResult r;
    r.ok = outcome.ok;
    r.beforeMB = outcome.beforeMB;
    r.afterMB = outcome.afterMB;
    r.freedMB = outcome.releasedMB;
    r.percentBefore = outcome.percentBefore;
    r.percentAfter = outcome.percentAfter;
    r.elapsedMs = outcome.costMs;
    r.processes = outcome.processes;
    r.skipped = outcome.skipped;
    r.failed = outcome.failed;
    r.cacheFreedMB = outcome.cacheFreedMB;
    r.source = outcome.source;
    r.note = outcome.note;
    if (!outcome.ok) {
        r.error = outcome.note.isEmpty() ? QStringLiteral("加速没有完成") : outcome.note;
    }
    emit finished(r);
}

BoostResult runBoostNow() {
    QElapsedTimer timer;
    timer.start();

    BoostResult r;
    const MemInfo before = sampleMem();
    r.beforeMB = before.availMB;
    r.percentBefore = before.percent;

    DWORD pids[2048];
    DWORD needed = 0;
    if (!EnumProcesses(pids, sizeof(pids), &needed)) {
        r.error = QStringLiteral("进程枚举失败");
        return r;
    }
    const DWORD count = needed / sizeof(DWORD);
    for (DWORD i = 0; i < count; ++i) {
        if (pids[i] == 0) {
            continue;
        }
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_QUOTA, FALSE, pids[i]);
        if (h == nullptr) {
            ++r.skipped;
            continue;
        }
        if (EmptyWorkingSet(h)) {
            ++r.processes;
        } else {
            ++r.skipped;
        }
        CloseHandle(h);
    }

    Sleep(120);
    const MemInfo after = sampleMem();
    r.afterMB = after.availMB;
    r.percentAfter = after.percent;
    r.freedMB = r.afterMB > r.beforeMB ? r.afterMB - r.beforeMB : 0;
    r.elapsedMs = static_cast<int>(timer.elapsed());
    r.ok = true;
    logger::info("boost", QStringLiteral("普通加速完成：释放 %1 MB，处理 %2 个进程，跳过 %3，耗时 %4 ms")
                              .arg(r.freedMB).arg(r.processes).arg(r.skipped).arg(r.elapsedMs));
    return r;
}
