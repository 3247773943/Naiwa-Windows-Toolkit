// 备忘：先在服务上试 deep_boost，只有服务明确成功才算深度成功；服务没装/没响应/任一步失败都降级普通加速。
// 提醒（Qt）：这是同步函数，必须放在线程池里跑（BoostTask::run 已经是线程池）。
#include "services/boost_gateway.h"

#include "core/boost.h"
#include "core/log.h"
#include "services/deep_client.h"

#include <QJsonObject>

namespace {

BoostOutcome fromNormal(const BoostResult& normal, const QString& note) {
    BoostOutcome outcome;
    outcome.source = QStringLiteral("normal");
    outcome.ok = normal.ok;
    outcome.releasedMB = normal.freedMB;
    outcome.skipped = normal.skipped;
    outcome.failed = normal.failed;
    outcome.processes = normal.processes;
    outcome.cacheFreedMB = normal.cacheFreedMB;
    outcome.costMs = normal.elapsedMs;
    outcome.beforeMB = normal.beforeMB;
    outcome.afterMB = normal.afterMB;
    outcome.percentBefore = normal.percentBefore;
    outcome.percentAfter = normal.percentAfter;
    outcome.note = note;
    return outcome;
}

int failedSteps(const DeepBoostResult& deep) {
    int failed = 0;
    for (const DeepStep& step : deep.steps) {
        if (!step.ok) {
            ++failed;
        }
    }
    return failed;
}

}  // namespace

namespace boost_gateway {

BoostOutcome run(const QString& strength) {
    QString note;
    if (deep_client::serviceAvailable(&note)) {
        QString transportError;
        const QJsonObject payload = deep_client::deepBoost(strength, 15000, &transportError);
        if (!transportError.isEmpty() || payload.isEmpty()) {
            note = QStringLiteral("深度加速失败（%1），已降级普通加速").arg(
                transportError.isEmpty() ? QStringLiteral("服务没有返回结果") : transportError);
            logger::warn("boost", note);
        } else {
            const DeepBoostResult deep = DeepBoostResult::fromJson(
                payload.value(QStringLiteral("result")).toObject());
            const bool serviceOk = payload.value(QStringLiteral("ok")).toBool();
            if (serviceOk && deep.ok()) {
                BoostOutcome outcome;
                outcome.source = QStringLiteral("deep");
                outcome.ok = true;
                outcome.releasedMB = deep.freedMB();
                outcome.cacheFreedMB = deep.cacheFreedMB();
                outcome.failed = failedSteps(deep);
                outcome.processes = 0;
                outcome.costMs = deep.costMs;
                outcome.beforeMB = deep.availBeforeMB;
                outcome.afterMB = deep.availAfterMB;
                outcome.percentBefore = deep.percentBefore;
                outcome.percentAfter = deep.percentAfter;
                outcome.note = QStringLiteral("深度加速（%1）").arg(deep.strength);
                outcome.deep = deep;
                logger::info("boost", QStringLiteral("深度加速完成：source=%1 释放=%2 MB 耗时=%3 ms")
                                          .arg(outcome.source)
                                          .arg(outcome.releasedMB)
                                          .arg(outcome.costMs));
                return outcome;
            }
            QString reason = payload.value(QStringLiteral("error")).toString();
            if (reason.isEmpty()) {
                reason = deep.error;
            }
            if (reason.isEmpty() && !deep.steps.isEmpty()) {
                reason = deep.describe();
            }
            if (reason.isEmpty()) {
                reason = QStringLiteral("服务没有返回可用的加速结果");
            }
            note = QStringLiteral("深度加速未完成（%1），已降级普通加速").arg(reason);
            logger::warn("boost", note);
        }
    } else if (note.isEmpty()) {
        note = QStringLiteral("深度加速服务未运行，这次走普通加速");
    }

    const BoostResult normal = runBoostNow();
    logger::info("boost", QStringLiteral("普通加速完成：ok=%1 释放=%2 MB 耗时=%3 ms")
                              .arg(normal.ok)
                              .arg(normal.freedMB)
                              .arg(normal.elapsedMs));
    return fromNormal(normal, note);
}

}  // namespace boost_gateway
