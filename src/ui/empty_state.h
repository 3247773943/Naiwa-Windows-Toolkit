#pragma once

#include <QWidget>

class QLabel;
class QPushButton;

// 备忘：空状态只负责好看和说清楚下一步，不参与滚动区高度竞争；窗口太矮时收起插画。
class EmptyState : public QWidget {
    Q_OBJECT

public:
    explicit EmptyState(const QString& image, const QString& title, const QString& text,
                        const QString& action = QString(), QWidget* parent = nullptr);

    void setMessage(const QString& title, const QString& text);
    void setCompact(bool compact);
    QPushButton* actionButton() const;

protected:
    void showEvent(QShowEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void refreshImage();

    QString m_base;
    QLabel* m_image = nullptr;
    QLabel* m_title = nullptr;
    QLabel* m_text = nullptr;
    QPushButton* m_action = nullptr;
    bool m_compact = false;
};
