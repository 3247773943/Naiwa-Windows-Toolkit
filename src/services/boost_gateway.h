// 备忘：能走服务就走服务，服务没装/没响应/失败都降级普通加速，绝不弹失败框吓人。
// 提醒（数据结构）：BoostOutcome 是界面唯一需要看的「结果」，source 区分深度/普通，note 说明为什么降级。
#pragma once

#include "core/deep_boost.h"

#include <QString>

struct BoostOutcome {
    QString source = QStringLiteral("normal");
    bool ok = false;
    quint64 releasedMB = 0;
    int cacheFreedMB = 0;
    int skipped = 0;
    int failed = 0;
    int processes = 0;
    int costMs = 0;
    quint64 beforeMB = 0;
    quint64 afterMB = 0;
    int percentBefore = 0;
    int percentAfter = 0;
    QString note;
    DeepBoostResult deep;

    bool isDeep() const { return source == QStringLiteral("deep"); }
};

namespace boost_gateway {

BoostOutcome run(const QString& strength = QStringLiteral("standard"));

}  // namespace boost_gateway
