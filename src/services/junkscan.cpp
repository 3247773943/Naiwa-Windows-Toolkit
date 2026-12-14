#include "services/junkscan.h"

#include "core/log.h"
#include "core/paths.h"

#include <QDateTime>
#include <QDir>
#include <QHash>

#include <algorithm>

namespace junkscan {

namespace {

int tierRank(const QString& tier) {
    if (tier == clean_rules::RISK_GREEN) {
        return 0;
    }
    if (tier == clean_rules::RISK_YELLOW) {
        return 1;
    }
    return 2;
}

QString actionForChannel(const QString& channel) {
    if (channel == clean_rules::CHANNEL_DELETABLE) {
        return QStringLiteral("永久删除（仅限白名单内的临时文件）");
    }
    if (channel == clean_rules::CHANNEL_QUARANTINE) {
        return QStringLiteral("移入隔离区，可还原");
    }
    return QStringLiteral("移入回收站，可还原");
}

}  // namespace

QString tierTitle(const QString& tier) {
    if (tier == clean_rules::RISK_GREEN) {
        return QStringLiteral("● 绿色 —— 可自动清理（默认已勾选，放心删）");
    }
    if (tier == clean_rules::RISK_YELLOW) {
        return QStringLiteral("● 黄色 —— 需你人工判断（默认不勾，看完说明再决定）");
    }
    return QStringLiteral("● 红色 —— 谨慎清理（默认不勾；你可以自己勾选，动了可能影响系统或正在用的软件）");
}

JunkReport scan(bool deep, clean_exec::ProgressFn progress, clean_exec::CancelFn cancel) {
    JunkReport report;
    report.mode = deep ? QStringLiteral("deep") : QStringLiteral("fast");
    const QDateTime started = QDateTime::currentDateTime();

    QString error;
    const QVector<clean_rules::RuleGroup> groups = clean_rules::loadRules(clean_rules::defaultRulesPath(), &error);
    if (!error.isEmpty()) {
        report.error = error;
        logger::warn("junkscan", error);
    }

    QHash<QString, clean_rules::RuleItem> rulesById;
    for (const clean_rules::RuleGroup& group : groups) {
        for (const clean_rules::RuleItem& item : group.items) {
            rulesById.insert(item.id, item);
        }
    }

    const QVector<clean_exec::CleanItem> found = clean_exec::scan(groups, progress, cancel);
    for (const clean_exec::CleanItem& raw : found) {
        JunkItem item;
        item.key = raw.ruleId + QLatin1Char('|') + raw.path;
        item.name = raw.name;
        item.kind = raw.groupName;
        item.path = raw.path;
        item.tier = raw.risk;
        item.channel = raw.channel;
        item.app = raw.app;
        item.isDir = raw.isDir;
        item.size = raw.size;
        item.files = raw.files;
        item.blocked = raw.blocked;
        const clean_rules::RuleItem rule = rulesById.value(raw.ruleId);
        item.why = rule.note;
        QStringList bits;
        if (!raw.groupName.isEmpty()) {
            bits << raw.groupName;
        }
        if (!raw.app.isEmpty()) {
            bits << raw.app;
        }
        if (!rule.note.isEmpty()) {
            bits << rule.note;
        }
        if (!raw.blocked.isEmpty()) {
            bits << QStringLiteral("已被安全规则拦下：%1").arg(raw.blocked);
        }
        item.profile = bits.join(QStringLiteral(" · "));
        item.action = actionForChannel(raw.channel);
        if (!raw.app.isEmpty()) {
            item.closeFirst << raw.app;
        }

        report.items << item;
        if (raw.risk == clean_rules::RISK_GREEN) {
            ++report.greenCount;
            report.greenBytes += raw.size;
        } else if (raw.risk == clean_rules::RISK_YELLOW) {
            ++report.yellowCount;
            report.yellowBytes += raw.size;
        } else {
            ++report.redCount;
            report.redBytes += raw.size;
        }
    }

    report.cancelled = cancel && cancel();
    std::sort(report.items.begin(), report.items.end(), [](const JunkItem& a, const JunkItem& b) {
        const int ra = tierRank(a.tier);
        const int rb = tierRank(b.tier);
        if (ra != rb) {
            return ra < rb;
        }
        if (a.size != b.size) {
            return a.size > b.size;
        }
        return a.name < b.name;
    });

    report.elapsedMs = started.msecsTo(QDateTime::currentDateTime());
    logger::info("junkscan", QStringLiteral("扫描完成（%1）：绿 %2 / 黄 %3 / 红 %4，用时 %5 ms")
                                .arg(report.mode)
                                .arg(report.greenCount)
                                .arg(report.yellowCount)
                                .arg(report.redCount)
                                .arg(report.elapsedMs));
    return report;
}

}  // namespace junkscan
