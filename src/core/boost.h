#pragma once

#include <QString>
#include <QtGlobal>

struct BoostResult {
    int processes = 0;
    int skipped = 0;
    qint64 freedBytes = 0;
    int beforePercent = 0;
    int afterPercent = 0;
    qint64 elapsedMs = 0;
    QString error;

    bool ok() const { return error.isEmpty(); }
};

BoostResult runBoost();
