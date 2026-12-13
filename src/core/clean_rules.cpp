#include "core/clean_rules.h"

#include "core/log.h"
#include "core/paths.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

namespace clean_rules {

namespace {

QString expandEnv(const QString& input) {
    static const QRegularExpression re(QStringLiteral("%([A-Za-z_][A-Za-z0-9_()]*)%"));
    QString out;
    int last = 0;
    auto it = re.globalMatch(input);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        out += input.mid(last, m.capturedStart() - last);
        const QString name = m.captured(1);
        const QString value = qEnvironmentVariable(name.toUtf8().constData());
        out += value.isEmpty() ? m.captured(0) : value;
        last = m.capturedEnd();
    }
    out += input.mid(last);
    return out;
}

QString uniqueLower(const QString& path) {
    const QString normalized = normalizePath(path);
    if (normalized.isEmpty()) {
        return QString();
    }
    return QDir::fromNativeSeparators(normalized).toLower();
}

}  // namespace

QString riskLabel(const QString& risk) {
    if (risk == RISK_GREEN) {
        return QStringLiteral("可自动清理");
    }
    if (risk == RISK_YELLOW) {
        return QStringLiteral("需人工判断");
    }
    if (risk == RISK_RED) {
        return QStringLiteral("谨慎清理");
    }
    return risk;
}

bool canDeleteAll(const QString& risk) { return risk != RISK_RED; }

QString systemRoot() {
    QString root = qEnvironmentVariable("SystemRoot");
    if (root.isEmpty()) {
        root = QStringLiteral("C:\\Windows");
    }
    return root;
}

QStringList programFilesRoots() {
    QStringList roots;
    const char* const names[] = {"ProgramFiles", "ProgramFiles(x86)", "ProgramW6432"};
    for (const char* name : names) {
        const QString value = qEnvironmentVariable(name);
        if (!value.isEmpty()) {
            roots << value;
        }
    }
    roots.removeDuplicates();
    return roots;
}

QString selfRoot() { return paths::programDir(); }

QStringList forbiddenRoots() {
    const QString sys = systemRoot();
    QStringList roots;
    roots << sys;
    roots << sys + QStringLiteral("/System32");
    roots << sys + QStringLiteral("/SysWOW64");
    roots << sys + QStringLiteral("/WinSxS");
    roots << sys + QStringLiteral("/assembly");
    roots << sys + QStringLiteral("/Microsoft.NET");
    roots << sys + QStringLiteral("/Installer");
    const QString programData = qEnvironmentVariable("ProgramData");
    if (!programData.isEmpty()) {
        roots << programData + QStringLiteral("/Microsoft");
    }
    roots << selfRoot();
    roots.removeDuplicates();
    return roots;
}

QStringList deletableRoots() {
    QStringList roots;
    const char* const names[] = {"TEMP", "TMP"};
    for (const char* name : names) {
        const QString value = qEnvironmentVariable(name);
        if (!value.isEmpty()) {
            roots << value;
        }
    }
    const QString localAppData = qEnvironmentVariable("LOCALAPPDATA");
    if (!localAppData.isEmpty()) {
        roots << localAppData + QStringLiteral("/Temp");
    }
    roots << systemRoot() + QStringLiteral("/Temp");
    roots.removeDuplicates();
    return roots;
}

QStringList wechatQqMarkers() {
    return {QStringLiteral("wechat files"), QStringLiteral("xwechat_files"), QStringLiteral("wechat"),
            QStringLiteral("weixin"),        QStringLiteral("tencent files"),  QStringLiteral("tencent/qq"),
            QStringLiteral("tencent\\qq"),   QStringLiteral("qq"),             QStringLiteral("tim")};
}

QString normalizePath(const QString& path) {
    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty()) {
        return QString();
    }
    QString value = expandEnv(trimmed);
    value.replace(QLatin1Char('/'), QLatin1Char('\\'));
    value = QDir::cleanPath(value);
    const QString canonical = QFileInfo(value).canonicalFilePath();
    if (!canonical.isEmpty()) {
        value = canonical;
    }
    value = QDir::cleanPath(value);
    while (value.size() > 3 && (value.endsWith(QLatin1Char('\\')) || value.endsWith(QLatin1Char('/')))) {
        value.chop(1);
    }
    return value;
}

bool isUnder(const QString& path, const QString& root) {
    const QString a = uniqueLower(path);
    QString b = uniqueLower(root);
    if (a.isEmpty() || b.isEmpty()) {
        return false;
    }
    if (a == b) {
        return true;
    }
    if (!b.endsWith(QLatin1Char('/'))) {
        b += QLatin1Char('/');
    }
    return a.startsWith(b);
}

bool isForbiddenPath(const QString& path, QString* hit) {
    for (const QString& root : forbiddenRoots()) {
        if (isUnder(path, root)) {
            if (hit) {
                *hit = root;
            }
            return true;
        }
    }
    return false;
}

bool isProgramFilesPath(const QString& path, QString* hit) {
    for (const QString& root : programFilesRoots()) {
        if (isUnder(path, root)) {
            if (hit) {
                *hit = root;
            }
            return true;
        }
    }
    return false;
}

bool isDeletablePath(const QString& path, QString* hit) {
    for (const QString& root : deletableRoots()) {
        if (isUnder(path, root)) {
            if (hit) {
                *hit = root;
            }
            return true;
        }
    }
    return false;
}

bool isWechatQqPath(const QString& path, QString* hit) {
    const QString lower = QDir::fromNativeSeparators(normalizePath(path)).toLower();
    if (lower.isEmpty()) {
        return false;
    }
    for (const QString& marker : wechatQqMarkers()) {
        if (lower.contains(marker)) {
            if (hit) {
                *hit = marker;
            }
            return true;
        }
    }
    return false;
}

QStringList expandPaths(const QString& pattern) {
    const QString expanded = expandEnv(pattern);
    int wildcard = -1;
    for (int i = 0; i < expanded.size(); ++i) {
        const QChar ch = expanded.at(i);
        if (ch == QLatin1Char('*') || ch == QLatin1Char('?')) {
            wildcard = i;
            break;
        }
    }
    if (wildcard < 0) {
        QString value = normalizePath(expanded);
        if (value.isEmpty()) {
            return {};
        }
        return {value};
    }

    // 只展开第一层通配：取通配符所在那一段的父目录，枚举后再做一次名称匹配（与 Python 版一致）
    int sep = expanded.lastIndexOf(QLatin1Char('\\'), wildcard);
    const int sepSlash = expanded.lastIndexOf(QLatin1Char('/'), wildcard);
    sep = qMax(sep, sepSlash);
    if (sep < 0) {
        return {};
    }
    const QString parent = normalizePath(expanded.left(sep));
    const QString namePattern = expanded.mid(sep + 1);
    QDir dir(parent);
    if (!dir.exists()) {
        return {};
    }
    const QRegularExpression re(QRegularExpression::wildcardToRegularExpression(
                                    namePattern, QRegularExpression::UnanchoredWildcardConversion),
                                QRegularExpression::CaseInsensitiveOption);
    QStringList out;
    const QFileInfoList entries = dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden,
                                                    QDir::Name);
    for (const QFileInfo& info : entries) {
        if (re.match(info.fileName()).hasMatch()) {
            out << QDir::cleanPath(info.absoluteFilePath());
        }
    }
    return out;
}

QString defaultRulesPath() { return paths::resourceFile(QStringLiteral("清理规则.json")); }

QVector<RuleGroup> loadRules(const QString& path, QString* error) {
    QVector<RuleGroup> groups;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = QStringLiteral("清理规则读取失败：%1").arg(path);
        }
        return groups;
    }
    const QByteArray raw = file.readAll();
    file.close();

    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
    if (doc.isNull() || !doc.isObject()) {
        if (error) {
            *error = QStringLiteral("清理规则不是合法 JSON：%1").arg(parseError.errorString());
        }
        return groups;
    }

    const QJsonArray groupArray = doc.object().value(QStringLiteral("groups")).toArray();
    for (const QJsonValue& groupValue : groupArray) {
        const QJsonObject groupObject = groupValue.toObject();
        RuleGroup group;
        group.id = groupObject.value(QStringLiteral("id")).toString();
        group.name = groupObject.value(QStringLiteral("name")).toString();
        if (group.id.isEmpty() || group.name.isEmpty()) {
            logger::warn("clean_rules", QStringLiteral("跳过缺少 id/name 的规则组"));
            continue;
        }
        const QJsonArray itemArray = groupObject.value(QStringLiteral("items")).toArray();
        for (const QJsonValue& itemValue : itemArray) {
            const QJsonObject itemObject = itemValue.toObject();
            RuleItem item;
            item.id = itemObject.value(QStringLiteral("id")).toString();
            item.name = itemObject.value(QStringLiteral("name")).toString();
            item.risk = itemObject.value(QStringLiteral("risk")).toString();
            item.channel = itemObject.value(QStringLiteral("channel")).toString();
            item.note = itemObject.value(QStringLiteral("note")).toString();
            item.app = itemObject.value(QStringLiteral("app")).toString();
            item.groupId = group.id;
            item.groupName = group.name;
            const QJsonArray pathArray = itemObject.value(QStringLiteral("paths")).toArray();
            for (const QJsonValue& pathValue : pathArray) {
                const QString entry = pathValue.toString();
                if (!entry.isEmpty()) {
                    item.paths << entry;
                }
            }
            const bool riskOk = item.risk == RISK_GREEN || item.risk == RISK_YELLOW || item.risk == RISK_RED;
            const bool channelOk = item.channel == CHANNEL_DELETABLE || item.channel == CHANNEL_RECYCLABLE ||
                                   item.channel == CHANNEL_QUARANTINE;
            if (item.id.isEmpty() || !riskOk || !channelOk || item.paths.isEmpty()) {
                logger::warn("clean_rules", QStringLiteral("跳过非法规则项：%1").arg(item.id));
                continue;
            }
            if (item.name.isEmpty()) {
                item.name = item.id;
            }
            group.items << item;
        }
        groups << group;
    }
    if (groups.isEmpty() && error) {
        *error = QStringLiteral("清理规则里没有任何有效分组");
    }
    return groups;
}

QString resolveChannel(const QString& path, const RuleItem& rule, QString* error) {
    QString marker;
    if (isWechatQqPath(path, &marker)) {
        if (error) {
            *error = QStringLiteral("微信 / QQ 数据目录，永不代删：%1").arg(path);
        }
        return QString();
    }
    QString hit;
    if (isForbiddenPath(path, &hit)) {
        if (error) {
            *error = QStringLiteral("命中系统禁区，拒绝操作：%1（禁区根 %2）").arg(path, hit);
        }
        return QString();
    }
    if (isProgramFilesPath(path)) {
        return CHANNEL_QUARANTINE;
    }
    const QString normalized = normalizePath(path);
    if (rule.channel == CHANNEL_DELETABLE) {
        if (isDeletablePath(normalized)) {
            return CHANNEL_DELETABLE;
        }
        logger::warn("clean_rules", QStringLiteral("规则 %1 声明可永久删除但不在白名单，降级为回收站：%2")
                                        .arg(rule.id, normalized));
        return CHANNEL_RECYCLABLE;
    }
    return CHANNEL_RECYCLABLE;
}

}  // namespace clean_rules
