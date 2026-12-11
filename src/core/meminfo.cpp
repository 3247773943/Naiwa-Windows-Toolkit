#include "core/meminfo.h"

#include <QString>

#include <windows.h>

MemInfo sampleMem() {
    MEMORYSTATUSEX st{};
    st.dwLength = sizeof(st);
    MemInfo info;
    if (!GlobalMemoryStatusEx(&st)) {
        return info;
    }
    info.totalMB = st.ullTotalPhys / (1024ULL * 1024ULL);
    info.availMB = st.ullAvailPhys / (1024ULL * 1024ULL);
    info.percent = info.totalMB > 0 ? static_cast<int>(100ULL * (info.totalMB - info.availMB) / info.totalMB) : 0;
    info.valid = true;
    return info;
}

DiskInfo sampleSystemDisk() {
    wchar_t sys[MAX_PATH]{};
    if (GetWindowsDirectoryW(sys, MAX_PATH) == 0) {
        return {};
    }
    QString drive = QString::fromWCharArray(sys, 3);
    wchar_t root[8]{};
    const auto chars = drive.toWCharArray(root);
    root[chars] = L'\0';
    root[2] = L'\\';
    ULARGE_INTEGER avail{}, total{}, free{};
    if (!GetDiskFreeSpaceExW(root, &avail, &total, &free) || total.QuadPart == 0) {
        return {};
    }
    DiskInfo info;
    info.freePercent = static_cast<int>(100ULL * avail.QuadPart / total.QuadPart);
    info.valid = true;
    return info;
}
