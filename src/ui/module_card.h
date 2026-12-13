#pragma once

#include <QColor>
#include <QFrame>
#include <QPoint>

class QLabel;
class QPushButton;

class ModuleCard : public QFrame {
    Q_OBJECT

public:
    ModuleCard(const QString& title, const QString& description, const QString& badge,
               const QColor& accent, QWidget* parent = nullptr);

    void setStatus(const QString& text);
    void setActionText(const QString& text);
    void setBadge(const QString& text);
    void setModuleId(const QString& id);
    void setPinned(bool pinned);
    QString moduleId() const { return m_moduleId; }

signals:
    void activated();
    void pinRequested(const QString& id, bool pinned);
    void dragged(const QString& id, const QPoint& globalPos);

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    QLabel* m_status = nullptr;
    QPushButton* m_action = nullptr;
    QLabel* m_badge = nullptr;
    QString m_moduleId;
    QPoint m_dragStart;
    bool m_pinned = false;
    bool m_dragging = false;
    bool m_ignoreRelease = false;
};
