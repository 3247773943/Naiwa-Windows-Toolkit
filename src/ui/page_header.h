#pragma once

#include <QColor>
#include <QString>
#include <QWidget>

class QHBoxLayout;
class QLabel;

// 备忘：页头只放标题、副标题、右侧操作和徽标，页面内容仍由各页面自己排。
class PageHeader : public QWidget {
    Q_OBJECT

public:
    explicit PageHeader(const QString& title, const QString& subtitle = QString(),
                        const QString& badge = QString(), QWidget* parent = nullptr);

    QHBoxLayout* actions() const { return m_actions; }
    void setBadge(const QString& text, const QColor& color = QColor());

private:
    QLabel* m_title = nullptr;
    QLabel* m_subtitle = nullptr;
    QLabel* m_badge = nullptr;
    QHBoxLayout* m_actions = nullptr;
};
