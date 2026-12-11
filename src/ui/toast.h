// 备忘：淡入 + 上浮 8px，2.5s / 3.2s 自己消失。
// 提醒（Qt）：无边框 Tool 窗要 WA_TranslucentBackground，不然圆角四周是一圈黑底。
#pragma once

#include <QWidget>

class ToastWindow : public QWidget {
    Q_OBJECT

public:
    explicit ToastWindow(QWidget* parent = nullptr);

    void showToast(const QString& text, const QString& sub, bool large, const QRect& anchor, int edge);
    void hideNow();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString m_text;
    QString m_sub;
    bool m_large = false;
    qreal m_lift = 0.0;
    qreal m_alpha = 1.0;
    int m_introStep = 99;
    QTimer* m_introTimer = nullptr;
    QTimer* m_hideTimer = nullptr;
};
