#pragma once

#include <QtGlobal>

struct MemInfo {
    quint64 totalMB = 0;
    quint64 availMB = 0;
    int percent = 0;
    bool valid = false;
};

MemInfo sampleMem();

struct DiskInfo {
    int freePercent = 100;
    bool valid = false;
};

DiskInfo sampleSystemDisk();
