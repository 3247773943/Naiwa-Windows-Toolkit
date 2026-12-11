// 备忘：QSaveFile 提交失败就退回直接写，这是 BUG #2「拒绝访问」的兜底，别删。
// 提醒（Qt）：load() 里读文件的 QFile 必须先 close()，不然 QSaveFile 改名时被自己那个句柄挡住，报 ERROR_ACCESS_DENIED。
#include "core/config.h"

#include "core/log.h"
#include "core/version.h"
#include "core/paths.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

namespace {

// 提醒（数据结构）：Spec 的 type 决定 coerce 怎么转，min/max 是空 QVariant 就表示不夹紧。
struct Spec {
    int type = 0;  // 0=string 1=int 2=bool 3=double
    QVariant def;
    QVariant min;
    QVariant max;
};

const QHash<QString, Spec>& schema() {
    static const QHash<QString, Spec> s = {
        {"ball.size", {1, 88, 64, 160}},
        {"ball.skin", {0, "default", {}, {}}},
        {"ball.show_percent", {2, true, {}, {}}},
        {"ball.morph", {2, true, {}, {}}},
        {"skin.bubble", {2, true, {}, {}}},
        {"skin.sound", {2, true, {}, {}}},
        {"skin.volume", {1, 70, 0, 100}},
        {"ui.reduce_motion", {2, false, {}, {}}},
        {"snap.enabled", {2, true, {}, {}}},
        {"snap.threshold", {1, 20, 4, 60}},
        {"snap.collapse_delay_ms", {1, 1000, 200, 5000}},
        {"boost.min_interval_ms", {1, 800, 200, 5000}},
        {"boost.deep_strength", {0, "standard", {}, {}}},
        {"mem.alert_enabled", {2, true, {}, {}}},
        {"mem.alert_percent", {1, 85, 40, 95}},
        {"mem.alert_cooldown_min", {1, 30, 5, 240}},
        {"disk.warn_percent", {1, 10, 5, 50}},
        {"disk.notify", {2, true, {}, {}}},
        {"notice.auto_show", {2, true, {}, {}}},
        {"update.auto_check", {2, true, {}, {}}},
        {"update.skipped_version", {0, "", {}, {}}},
        {"update.last_check", {0, "", {}, {}}},
        {"clip.enabled", {2, true, {}, {}}},
        {"clip.max_items", {1, 500, 50, 5000}},
        {"clip.mark_sensitive", {2, true, {}, {}}},
        {"clip.capture_images", {2, true, {}, {}}},
        {"clip.capture_files", {2, true, {}, {}}},
        {"clean.quarantine_dir", {0, "", {}, {}}},
        {"clean.confirm_before_delete", {2, true, {}, {}}},
        {"data.dir", {0, "", {}, {}}},
        {"startup.report", {2, false, {}, {}}},
        {"campus.auto_login", {2, false, {}, {}}},
        {"campus.portals", {0, "", {}, {}}},
        {"campus.portal_id", {0, "swcvc", {}, {}}},
        {"campus.last_result", {0, "", {}, {}}},
        {"notice.shown_version", {0, "", {}, {}}},
        {"startup.auto_launch", {2, false, {}, {}}},
        {"quiet.fullscreen", {2, true, {}, {}}},
        {"log.level", {0, "INFO", {}, {}}},
    };
    return s;
}

}  // namespace

Config::Config(QObject* parent) : QObject(parent) { load(); }
Config::~Config() { save(); }

QVariant Config::get(const QString& key) const {
    const auto& s = schema();
    if (key == "ball.pos") {
        const QJsonArray arr = m_data.value("ball.pos").toArray();
        if (arr.size() == 2) {
            return QVariant::fromValue(QPoint(arr.at(0).toInt(), arr.at(1).toInt()));
        }
        return QVariant();
    }
    if (m_data.contains(key)) {
        return m_data.value(key).toVariant();
    }
    auto it = s.constFind(key);
    return it == s.constEnd() ? QVariant() : it->def;
}

int Config::getInt(const QString& key) const { return get(key).toInt(); }
bool Config::getBool(const QString& key) const { return get(key).toBool(); }
QString Config::getString(const QString& key) const { return get(key).toString(); }

bool Config::intRange(const QString& key, int* lo, int* hi) const {
    const auto& s = schema();
    const auto it = s.constFind(key);
    if (it == s.constEnd() || it->type != 1) {
        return false;
    }
    if (lo != nullptr && it->min.isValid()) {
        *lo = it->min.toInt();
    }
    if (hi != nullptr && it->max.isValid()) {
        *hi = it->max.toInt();
    }
    return true;
}

bool Config::set(const QString& key, const QVariant& value) {
    bool ok = false;
    const QVariant v = coerce(key, value, &ok);
    if (!ok) {
        logger::warn("config", QStringLiteral("配置项 %1 的值不合法，已忽略：%2").arg(key, value.toString()));
        return false;
    }
    m_data.insert(key, QJsonValue::fromVariant(v));
    save();
    emit changed(key);
    return true;
}

QPoint Config::ballPos() const {
    const QVariant v = get("ball.pos");
    return v.isValid() ? v.toPoint() : QPoint(-100000, -100000);
}

void Config::setBallPos(const QPoint& pos) {
    m_data.insert("ball.pos", QJsonArray{pos.x(), pos.y()});
    save();
}

QVariant Config::coerce(const QString& key, const QVariant& value, bool* ok) const {
    const auto& s = schema();
    auto it = s.constFind(key);
    *ok = true;
    if (it == s.constEnd()) {
        return value;
    }
    QVariant v = value;
    if (it->type == 1) {
        bool intOk = false;
        int n = value.toInt(&intOk);
        if (!intOk) {
            *ok = false;
            return {};
        }
        if (it->min.isValid()) {
            n = qMax(n, it->min.toInt());
        }
        if (it->max.isValid()) {
            n = qMin(n, it->max.toInt());
        }
        return n;
    }
    if (it->type == 2) {
        if (value.userType() == QMetaType::Bool) {
            return value;
        }
        const QString t = value.toString().toLower();
        if (t == "true" || t == "1" || t == "yes") {
            return true;
        }
        if (t == "false" || t == "0" || t == "no") {
            return false;
        }
        *ok = false;
        return {};
    }
    if (it->type == 0) {
        return value.toString();
    }
    return v;
}

bool Config::load() {
    QFile f(paths::configFile());
    if (!f.exists()) {
        fillDefaults();
        return true;
    }
    if (!f.open(QIODevice::ReadOnly)) {
        logger::warn("config", QStringLiteral("配置文件打不开，使用默认值"));
        return false;
    }
    // 必须先关掉读句柄：fillDefaults() 可能触发 save()，而原子改名要替换这个文件，
    // Windows 下本进程还开着它就会 Access denied。
    const QByteArray raw = f.readAll();
    f.close();
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        logger::warn("config", QStringLiteral("配置文件损坏（%1），使用默认值").arg(err.errorString()));
        return false;
    }
    m_data = doc.object();
    fillDefaults();
    return true;
}

void Config::fillDefaults() {
    bool changed = false;
    for (auto it = schema().constBegin(); it != schema().constEnd(); ++it) {
        if (!m_data.contains(it.key())) {
            m_data.insert(it.key(), QJsonValue::fromVariant(it->def));
            changed = true;
        }
    }
    const QString appVer = QString::fromLatin1(app::VERSION);
    if (m_data.value("version").toString() != appVer) {
        m_data.insert("version", appVer);
        changed = true;
    }
    if (changed) {
        save();
    }
}

bool Config::save() {
    if (!paths::ensureDirs()) {
        return false;
    }
    const QByteArray payload = QJsonDocument(m_data).toJson(QJsonDocument::Indented);
    QString failure;
    {
        QSaveFile f(paths::configFile());
        if (!f.open(QIODevice::WriteOnly)) {
            failure = QStringLiteral("打开临时文件失败：%1").arg(f.errorString());
        } else {
            f.write(payload);
            if (f.commit()) {
                return true;
            }
            failure = f.errorString();
            f.cancelWriting();
        }
    }
    // 兜底：某些目录（杀软扫描、继承 ACL、同步盘过滤驱动）会拒绝原子改名，
    // 此时退回直接覆盖写，至少让配置能落盘。
    QFile direct(paths::configFile());
    if (!direct.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        logger::warn("config", QStringLiteral("配置保存失败（%1），直接写入也失败：%2")
                                  .arg(failure, direct.errorString()));
        return false;
    }
    const qint64 written = direct.write(payload);
    direct.flush();
    direct.close();
    if (written != payload.size()) {
        logger::warn("config", QStringLiteral("配置保存失败（%1），直接写入 %2/%3 字节")
                                  .arg(failure).arg(written).arg(payload.size()));
        return false;
    }
    logger::info("config", QStringLiteral("配置已保存（原子改名被拒：%1，已改用直接写入）").arg(failure));
    return true;
}
