#pragma once

#include <QString>
#include <QtGlobal>

struct MemInfo {
    bool valid = false;
    quint64 totalBytes = 0;
    quint64 availBytes = 0;
    quint64 totalMB = 0;
    quint64 availMB = 0;
    int percent = 0;
};

MemInfo readMemInfo();
MemInfo sampleMem();
QString formatBytes(quint64 bytes);
