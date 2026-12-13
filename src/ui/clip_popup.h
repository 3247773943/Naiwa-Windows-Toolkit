#pragma once

#include "core/clip_store.h"

#include <QVector>
#include <QWidget>

class ClipStore;
class ClipListener;
class QLabel;
class QPushButton;
class QTableWidget;

// 备忘：小剪切板只取最近 20 条，表格永远不构建大模型，召唤时不会卡。
class ClipPopup : public QWidget {
    Q_OBJECT

public:
    explicit ClipPopup(ClipStore* store, ClipListener* listener, QWidget* parent = nullptr);

    void popupNearCursor();
    void reload();
    void setPositionMode(const QString& mode);

signals:
    void openFullRequested();

protected:
    void showEvent(QShowEvent* event) override;
    void changeEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void copyCurrent();
    void updateButtons();

    ClipStore* m_store = nullptr;
    ClipListener* m_listener = nullptr;
    QVector<ClipItem> m_items;
    QTableWidget* m_table = nullptr;
    QPushButton* m_copyButton = nullptr;
    QLabel* m_status = nullptr;
    QWidget* m_dragHandle = nullptr;
    QString m_positionMode = QStringLiteral("mouse");
    QPoint m_dragOffset;
    bool m_dragging = false;
    bool m_canAutoHide = false;
};
