// 备忘：剪贴板窗口只管展示和把用户操作转给 ClipStore，复制回剪贴板时记得给监听器打自写标记。
// 提醒（Qt）：表格里用 Qt::UserRole 存数据库 id，别拿行号当 id（排序/筛选一变行号就错位）。
#pragma once

#include "core/clip_store.h"

#include <QWidget>

class ClipListener;
class EmptyState;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QTimer;
class QVBoxLayout;

class ClipWindow : public QWidget {
    Q_OBJECT

public:
    explicit ClipWindow(ClipStore* store, ClipListener* listener, QWidget* parent = nullptr);

    void reload();
    void refreshSources();
    void adoptSettingsPanel(QWidget* panel);

protected:
    void showEvent(QShowEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void buildUi();
    QVector<qint64> selectedIds() const;
    ClipItem selectedItem() const;
    void updateButtons();
    void updateStats();
    void updateOcrPanel();
    void updateEmptyState(bool empty);
    void copyOcrText();

    void copySelected();
    void copyPlainSelected();
    void toggleFavorite();
    void togglePin();
    void deleteSelected();
    void viewOriginal();
    void openLocation();
    void clearHistory();
    void previewImage(const ClipItem& item);
    void showText(const ClipItem& item);

    QVBoxLayout* m_contentLayout = nullptr;
    ClipStore* m_store = nullptr;
    ClipListener* m_listener = nullptr;
    QLineEdit* m_search = nullptr;
    QCheckBox* m_favOnly = nullptr;
    QComboBox* m_source = nullptr;
    QComboBox* m_kind = nullptr;
    QComboBox* m_time = nullptr;
    QTableWidget* m_table = nullptr;
    EmptyState* m_empty = nullptr;
    QLabel* m_status = nullptr;
    QLabel* m_stats = nullptr;
    QWidget* m_ocrPanel = nullptr;
    QPlainTextEdit* m_ocrView = nullptr;
    QPushButton* m_ocrCopy = nullptr;
    QPushButton* m_btnFav = nullptr;
    QPushButton* m_btnPin = nullptr;
    QPushButton* m_btnDelete = nullptr;
    QPushButton* m_btnView = nullptr;
    QTimer* m_debounce = nullptr;
    bool m_filling = false;
};
