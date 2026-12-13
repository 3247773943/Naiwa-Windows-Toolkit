#pragma once

#include <QPixmap>
#include <QString>
#include <QWidget>

// 备忘：工作台背景单独画，图片按窗口裁切铺满，再压一层深色遮罩保证文字可读。
class BackgroundWidget : public QWidget {
public:
    explicit BackgroundWidget(QWidget* parent = nullptr);

    void setBackground(const QString& path, int dimPercent);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QPixmap m_pixmap;
    QString m_path;
    int m_dimPercent = 45;
};
