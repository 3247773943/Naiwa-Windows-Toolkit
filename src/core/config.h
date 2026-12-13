#pragma once

#include <QJsonObject>
#include <QJsonValue>
#include <QString>

class Config {
public:
    explicit Config(const QString& filePath = QString());

    void load();
    void save();

    QJsonValue get(const QString& key, const QJsonValue& fallback = QJsonValue()) const;
    bool getBool(const QString& key, bool fallback = false) const;
    int getInt(const QString& key, int fallback = 0) const;
    QString getString(const QString& key, const QString& fallback = QString()) const;
    void set(const QString& key, const QJsonValue& value);

    QJsonObject raw() const { return m_data; }
    QString filePath() const { return m_path; }

    static QJsonObject defaults();

private:
    QString m_path;
    QJsonObject m_data;
};
