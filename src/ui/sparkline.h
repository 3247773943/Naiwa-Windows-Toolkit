#pragma once

#include <QColor>
#include <QVector>
#include <QWidget>

// 备忘：内存趋势只画折线，不做动画，避免每 5 秒刷新还耗 CPU。
class Sparkline : public QWidget {
public:
    explicit Sparkline(QWidget* parent = nullptr);

    void setValues(const QVector<int>& values);
    void setLineColor(const QColor& color);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QVector<int> m_values;
    QColor m_color;
};
