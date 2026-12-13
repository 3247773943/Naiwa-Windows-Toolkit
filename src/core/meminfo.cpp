// 备忘：内存只读 GlobalMemoryStatusEx，百分比直接用系统给的 load，不自己算。
#include "core/meminfo.h"

#include <windows.h>

MemInfo readMemInfo() {
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (!GlobalMemoryStatusEx(&status)) {
        return {};
    }
    MemInfo info;
    info.valid = true;
    info.totalBytes = static_cast<quint64>(status.ullTotalPhys);
    info.availBytes = static_cast<quint64>(status.ullAvailPhys);
    info.totalMB = info.totalBytes / (1024ull * 1024ull);
    info.availMB = info.availBytes / (1024ull * 1024ull);
    info.percent = static_cast<int>(status.dwMemoryLoad);
    return info;
}

MemInfo sampleMem() {
    return readMemInfo();
}

QString formatBytes(quint64 bytes) {
    const double gb = static_cast<double>(bytes) / 1024.0 / 1024.0 / 1024.0;
    if (gb >= 1.0) {
        return QString::number(gb, 'f', 1) + QStringLiteral(" GB");
    }
    const double mb = static_cast<double>(bytes) / 1024.0 / 1024.0;
    return QString::number(mb, 'f', 0) + QStringLiteral(" MB");
}
