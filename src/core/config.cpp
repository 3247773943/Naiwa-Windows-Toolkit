// 备忘：配置是嵌套 JSON，读写都用点号路径，升级时只补默认值、不覆盖用户值。
#include "core/config.h"

#include "core/paths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStringList>

namespace {

QJsonValue lookup(const QJsonObject& obj, const QStringList& parts, int index) {
    if (index >= parts.size()) {
        return QJsonValue();
    }
    const QJsonValue next = obj.value(parts.at(index));
    if (index == parts.size() - 1) {
        return next;
    }
    if (!next.isObject()) {
        return QJsonValue();
    }
    return lookup(next.toObject(), parts, index + 1);
}

void assign(QJsonObject& obj, const QStringList& parts, int index, const QJsonValue& value) {
    if (index >= parts.size()) {
        return;
    }
    if (index == parts.size() - 1) {
        obj.insert(parts.at(index), value);
        return;
    }
    QJsonObject child = obj.value(parts.at(index)).toObject();
    assign(child, parts, index + 1, value);
    obj.insert(parts.at(index), child);
}

void mergeDefaults(QJsonObject& target, const QJsonObject& defaults) {
    for (auto it = defaults.begin(); it != defaults.end(); ++it) {
        if (it.value().isObject()) {
            QJsonObject child = target.value(it.key()).toObject();
            mergeDefaults(child, it.value().toObject());
            target.insert(it.key(), child);
        } else if (!target.contains(it.key())) {
            target.insert(it.key(), it.value());
        }
    }
}

} // namespace

Config::Config(const QString& filePath)
    : m_path(filePath.isEmpty() ? paths::configFile() : filePath) {
}

void Config::load() {
    m_data = defaults();
    QFile file(m_path);
    if (!file.exists()) {
        return;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        return;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (doc.isObject()) {
        m_data = doc.object();
        mergeDefaults(m_data, defaults());
    }
}

void Config::save() {
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly)) {
        return;
    }
    file.write(QJsonDocument(m_data).toJson(QJsonDocument::Indented));
    file.commit();
}

QJsonValue Config::get(const QString& key, const QJsonValue& fallback) const {
    const QJsonValue value = lookup(m_data, key.split(QLatin1Char('.')), 0);
    return value.isUndefined() ? fallback : value;
}

bool Config::getBool(const QString& key, bool fallback) const {
    return get(key, fallback).toBool(fallback);
}

int Config::getInt(const QString& key, int fallback) const {
    return get(key, fallback).toInt(fallback);
}

QString Config::getString(const QString& key, const QString& fallback) const {
    return get(key, fallback).toString(fallback);
}

void Config::set(const QString& key, const QJsonValue& value) {
    assign(m_data, key.split(QLatin1Char('.')), 0, value);
}

QJsonObject Config::defaults() {
    QJsonObject workbench;
    workbench.insert(QStringLiteral("autostart"), true);
    workbench.insert(QStringLiteral("close_action"), QStringLiteral("destroy_ui"));
    workbench.insert(QStringLiteral("start_page"), QStringLiteral("overview"));
    workbench.insert(QStringLiteral("theme"), QStringLiteral("dark"));
    workbench.insert(QStringLiteral("user_name"), QStringLiteral("书写晴天"));
    workbench.insert(QStringLiteral("first_run"), true);
    workbench.insert(QStringLiteral("background"), QString());
    workbench.insert(QStringLiteral("background_dim"), 45);
    workbench.insert(QStringLiteral("pinned"), QString());
    workbench.insert(QStringLiteral("sidebar_collapsed"), false);
    workbench.insert(QStringLiteral("page_animation"), true);
    workbench.insert(QStringLiteral("mica"), false);

    QJsonObject ball;
    ball.insert(QStringLiteral("enabled"), true);
    ball.insert(QStringLiteral("start_mode"), QStringLiteral("follow"));
    ball.insert(QStringLiteral("skin"), QStringLiteral("naiva"));
    ball.insert(QStringLiteral("size"), 88);
    ball.insert(QStringLiteral("show_percent"), true);
    ball.insert(QStringLiteral("bubble"), true);
    ball.insert(QStringLiteral("sound"), true);
    ball.insert(QStringLiteral("volume"), 70);
    ball.insert(QStringLiteral("x"), -1);
    ball.insert(QStringLiteral("y"), -1);

    QJsonObject skin;
    skin.insert(QStringLiteral("bubble"), true);
    skin.insert(QStringLiteral("sound"), true);
    skin.insert(QStringLiteral("volume"), 70);

    QJsonObject boost;
    boost.insert(QStringLiteral("min_interval_ms"), 800);
    boost.insert(QStringLiteral("deep_strength"), QStringLiteral("standard"));
    boost.insert(QStringLiteral("auto_enabled"), false);
    boost.insert(QStringLiteral("auto_threshold"), 85);
    boost.insert(QStringLiteral("auto_cooldown_s"), 300);

    QJsonObject mem;
    mem.insert(QStringLiteral("alert_enabled"), true);
    mem.insert(QStringLiteral("alert_percent"), 85);

    QJsonObject clipboard;
    clipboard.insert(QStringLiteral("listen_mode"), QStringLiteral("resident"));
    clipboard.insert(QStringLiteral("max_items"), 2000);
    clipboard.insert(QStringLiteral("max_items_migrated"), false);
    clipboard.insert(QStringLiteral("hotkey_enabled"), true);
    clipboard.insert(QStringLiteral("hotkey"), QStringLiteral("Ctrl+Alt+V"));
    clipboard.insert(QStringLiteral("hotkey_target"), QStringLiteral("small"));
    clipboard.insert(QStringLiteral("ball_menu"), true);
    clipboard.insert(QStringLiteral("popup_position"), QStringLiteral("mouse"));
    clipboard.insert(QStringLiteral("enabled"), true);
    clipboard.insert(QStringLiteral("capture_images"), true);
    clipboard.insert(QStringLiteral("capture_files"), true);
    clipboard.insert(QStringLiteral("ocr_images"), true);
    clipboard.insert(QStringLiteral("plain_text_paste"), true);
    clipboard.insert(QStringLiteral("mark_sensitive"), true);
    clipboard.insert(QStringLiteral("legacy_imported"), false);
    clipboard.insert(QStringLiteral("legacy_import_version"), 0);

    QJsonObject cursor;
    cursor.insert(QStringLiteral("enabled"), false);
    cursor.insert(QStringLiteral("lifecycle"), QStringLiteral("resident"));
    cursor.insert(QStringLiteral("theme"), QStringLiteral("naiwa"));
    cursor.insert(QStringLiteral("update_auto"), true);
    cursor.insert(QStringLiteral("update_delay_ms"), 30000);

    QJsonObject campus;
    campus.insert(QStringLiteral("auto_login"), false);
    campus.insert(QStringLiteral("portal_id"), QStringLiteral("swcvc"));
    campus.insert(QStringLiteral("reconnect_enabled"), true);
    campus.insert(QStringLiteral("reconnect_interval_s"), 30);
    campus.insert(QStringLiteral("reconnect_max_failures"), 5);
    campus.insert(QStringLiteral("reconnect_cooldown_min"), 10);

    QJsonObject projector;
    projector.insert(QStringLiteral("setup_done"), false);
    projector.insert(QStringLiteral("last_device"), QString());
    projector.insert(QStringLiteral("device_names"), QJsonObject());
    projector.insert(QStringLiteral("device_history"), QJsonObject());
    projector.insert(QStringLiteral("fps"), 60);
    projector.insert(QStringLiteral("bitrate"), 8000000);
    projector.insert(QStringLiteral("max_size"), 1920);
    projector.insert(QStringLiteral("audio_mode"), QStringLiteral("pc_only"));
    projector.insert(QStringLiteral("window_mode"), QStringLiteral("embedded"));
    projector.insert(QStringLiteral("osd_fps"), true);
    projector.insert(QStringLiteral("osd_traffic"), true);
    projector.insert(QStringLiteral("media_keys"), true);
    projector.insert(QStringLiteral("wireless_port"), 5555);
    projector.insert(QStringLiteral("turn_screen_off"), false);
    projector.insert(QStringLiteral("migrated"), false);

    QJsonObject converterImage;
    converterImage.insert(QStringLiteral("quality"), 85);
    converterImage.insert(QStringLiteral("max_dimension"), 0);
    converterImage.insert(QStringLiteral("strip_metadata"), true);
    QJsonObject converterOptions;
    converterOptions.insert(QStringLiteral("image"), converterImage);
    QJsonObject converterTargets;
    converterTargets.insert(QStringLiteral("image"), QStringLiteral("jpg"));
    QJsonObject converter;
    converter.insert(QStringLiteral("preset"), QStringLiteral("balanced"));
    converter.insert(QStringLiteral("output_dir"), QString());
    converter.insert(QStringLiteral("options"), converterOptions);
    converter.insert(QStringLiteral("last_targets"), converterTargets);

    QJsonObject clean;
    clean.insert(QStringLiteral("quarantine_dir"), QString());

    QJsonObject update;
    update.insert(QStringLiteral("auto_check"), true);
    update.insert(QStringLiteral("check_delay_ms"), 8000);
    update.insert(QStringLiteral("skipped_version"), QString());
    update.insert(QStringLiteral("repo"), QStringLiteral("Naiwa-Windows-Toolkit"));

    QJsonObject window;
    window.insert(QStringLiteral("width"), 1280);
    window.insert(QStringLiteral("height"), 820);

    QJsonObject root;
    root.insert(QStringLiteral("workbench"), workbench);
    root.insert(QStringLiteral("ball"), ball);
    root.insert(QStringLiteral("skin"), skin);
    root.insert(QStringLiteral("boost"), boost);
    root.insert(QStringLiteral("mem"), mem);
    root.insert(QStringLiteral("clipboard"), clipboard);
    root.insert(QStringLiteral("cursor"), cursor);
    root.insert(QStringLiteral("campus"), campus);
    root.insert(QStringLiteral("projector"), projector);
    root.insert(QStringLiteral("convert"), converter);
    root.insert(QStringLiteral("clean"), clean);
    root.insert(QStringLiteral("update"), update);
    root.insert(QStringLiteral("window"), window);
    return root;
}
