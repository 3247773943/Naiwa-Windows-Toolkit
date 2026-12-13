#pragma once

#include <QWidget>

// 备忘：全局快捷键靠 RegisterHotKey 挂在隐藏窗口上，工作台界面销毁后热键仍然有效。
class ClipHotkey : public QWidget {
    Q_OBJECT

public:
    explicit ClipHotkey(QWidget* parent = nullptr);
    ~ClipHotkey() override;

    bool configure(bool enabled, const QString& sequenceText, QString* error = nullptr);
    bool registered() const { return m_registered; }
    QString sequenceText() const { return m_sequenceText; }
    QString errorText() const { return m_errorText; }
    bool triggerForTest();

signals:
    void activated();

protected:
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;

private:
    void unregisterHotkey();

    bool m_registered = false;
    QString m_sequenceText;
    QString m_errorText;
};
