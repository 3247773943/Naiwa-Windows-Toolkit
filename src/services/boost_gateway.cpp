// 备忘：能走服务就走服务，服务没装/没响应/失败都降级普通加速，绝不弹失败框吓人。
// 提醒（Qt）：这是同步函数，必须放到线程池里跑，避免 15 秒深度步骤卡住界面。
#include "services/boost_gateway.h"

#include "core/boost.h"
#include "core/log.h"
#include "services/deep_client.h"

#include <QJsonObject>

namespace {

BoostOutcome fromNormal(const BoostResult& normal, const QString& note) {
    BoostOutcome outcome;
    outcome.source = QStringLiteral("normal");
    outcome.ok = normal.ok();
    outcome.releasedMB = static_cast<quint64>(qMax<qint64>(0, normal.freedBytes) / (1024 * 1024));
    outcome.skipped = normal.skipped;
    outcome.processes = normal.processes;
    outcome.costMs = static_cast<int>(normal.elapsedMs);
    outcome.percentBefore = normal.beforePercent;
    outcome.percentAfter = normal.afterPercent;
    outcome.note = note;
    if (!normal.ok() && !normal.error.isEmpty()) {
        outcome.note = outcome.note.isEmpty() ? normal.error
                                               : outcome.note + QStringLiteral("；") + normal.error;
    }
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

} // namespace

namespace boost_gateway {

BoostOutcome run(const QString& strength) {
    QString note;
    if (deep_client::serviceAvailable(&note)) {
        QString transportError;
        const QJsonObject payload = deep_client::deepBoost(strength, 15000, &transportError);
        if (!transportError.isEmpty() || payload.isEmpty()) {
            note = QStringLiteral("深度加速失败（%1），已降级普通加速")
                       .arg(transportError.isEmpty() ? QStringLiteral("服务没有返回结果")
                                                     : transportError);
            applog::warn(QStringLiteral("boost: ") + note);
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
                outcome.costMs = deep.costMs;
                outcome.beforeMB = deep.availBeforeMB;
                outcome.afterMB = deep.availAfterMB;
                outcome.percentBefore = deep.percentBefore;
                outcome.percentAfter = deep.percentAfter;
                outcome.note = QStringLiteral("深度加速（%1）").arg(deep.strength);
                outcome.deep = deep;
                applog::info(QStringLiteral("boost: 深度加速完成：释放=%1 MB 耗时=%2 ms")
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
            applog::warn(QStringLiteral("boost: ") + note);
        }
    } else if (note.isEmpty()) {
        note = QStringLiteral("深度加速服务未运行，这次走普通加速");
    }

    const BoostResult normal = runBoost();
    applog::info(QStringLiteral("boost: 普通加速完成：ok=%1 释放=%2 MB 耗时=%3 ms")
                     .arg(normal.ok())
                     .arg(normal.freedBytes / (1024 * 1024))
                     .arg(normal.elapsedMs));
    return fromNormal(normal, note);
}

} // namespace boost_gateway
