// 备忘：清理的安全边界都在这一个文件里，动任何文件之前必须先过 resolveChannel。
// 提醒（Qt）：路径归一用 QFileInfo::canonicalFilePath，比较时统一小写并把反斜杠换成正斜杠，Windows 下才靠谱。
#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace clean_rules {

// 提醒（数据结构）：三色风险与三条通道是字符串常量而不是 enum，因为规则 JSON 里写的就是这些词，直接比对最省事。
struct RuleItem {
    QString id;
    QString name;
    QString risk;      // green / yellow / red
    QString channel;   // deletable / recyclable / quarantine
    QString note;
    QString groupId;
    QString groupName;
    QString app;
    QStringList paths;
};

struct RuleGroup {
    QString id;
    QString name;
    QVector<RuleItem> items;
};

inline const QString RISK_GREEN = QStringLiteral("green");
inline const QString RISK_YELLOW = QStringLiteral("yellow");
inline const QString RISK_RED = QStringLiteral("red");

inline const QString CHANNEL_DELETABLE = QStringLiteral("deletable");
inline const QString CHANNEL_RECYCLABLE = QStringLiteral("recyclable");
inline const QString CHANNEL_QUARANTINE = QStringLiteral("quarantine");

QString riskLabel(const QString& risk);
bool canDeleteAll(const QString& risk);

QString systemRoot();
QStringList programFilesRoots();
QString selfRoot();
QStringList forbiddenRoots();
QStringList deletableRoots();
QStringList wechatQqMarkers();

QString normalizePath(const QString& path);
bool isUnder(const QString& path, const QString& root);

bool isForbiddenPath(const QString& path, QString* hit = nullptr);
bool isProgramFilesPath(const QString& path, QString* hit = nullptr);
bool isDeletablePath(const QString& path, QString* hit = nullptr);
bool isWechatQqPath(const QString& path, QString* hit = nullptr);

QStringList expandPaths(const QString& pattern);

QVector<RuleGroup> loadRules(const QString& path, QString* error);
QString defaultRulesPath();

// 成功返回生效通道（deletable/recyclable/quarantine）；被拦下返回空串并写入 error。
QString resolveChannel(const QString& path, const RuleItem& rule, QString* error);

}  // namespace clean_rules
