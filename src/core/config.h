// 备忘：键名跟 Python 版一模一样，改了旧配置就读不出来，别自作聪明改名。
// 提醒（数据结构）：m_data 是 QJsonObject 原文，schema 在 config.cpp 里，type 用 0=string 1=int 2=bool 编码。
#pragma once

#include <QJsonObject>
#include <QObject>
#include <QPoint>
#include <QString>
#include <QVariant>

class Config : public QObject {
    Q_OBJECT

public:
    explicit Config(QObject* parent = nullptr);
    ~Config() override;

    QVariant get(const QString& key) const;
    int getInt(const QString& key) const;
    bool getBool(const QString& key) const;
    QString getString(const QString& key) const;
    // 取 int 项的合法区间；键不存在或不是 int 项时返回 false
    bool intRange(const QString& key, int* lo, int* hi) const;
    bool set(const QString& key, const QVariant& value);

    QPoint ballPos() const;
    void setBallPos(const QPoint& pos);

    bool load();
    bool save();
    QJsonObject raw() const { return m_data; }

signals:
    void changed(const QString& key);

private:
    QVariant coerce(const QString& key, const QVariant& value, bool* ok) const;
    void fillDefaults();
    QJsonObject m_data;
};
