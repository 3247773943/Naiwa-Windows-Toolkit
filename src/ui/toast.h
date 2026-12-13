#pragma once

#include <QFrame>

class QLabel;
class QGraphicsOpacityEffect;
class QPropertyAnimation;
class QTimer;

// 备忘：成功类反馈走这里，不抢焦点、不挡点击；错误仍然留在页面错误条或对话框。
class Toast : public QFrame {
    Q_OBJECT

public:
    enum Kind {
        Info,
        Success,
        Warning,
    };

    static void notify(QWidget* parent, const QString& text, Kind kind = Success, int ms = 2200);

private:
    Toast(QWidget* host, const QString& text, Kind kind, int ms);
    void fadeOut();
    static void repositionAll(QWidget* host);

    QGraphicsOpacityEffect* m_opacity = nullptr;
    QPropertyAnimation* m_animation = nullptr;
    QTimer* m_timer = nullptr;
    int m_ms = 2200;
};
