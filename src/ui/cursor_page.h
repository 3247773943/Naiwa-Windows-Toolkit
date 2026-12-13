#pragma once

#include <QWidget>

class Config;
class CursorUpdater;
class QLabel;
class QPushButton;
class QSlider;
class QTimer;

class CursorPage : public QWidget {
    Q_OBJECT

public:
    explicit CursorPage(Config* config, QWidget* parent = nullptr);
    void refreshStatus();

signals:
    void settingsChanged();

private:
    void buildUi();
    enum class Work { Install, Restore, Resize };
    void applySizeValue(int value);
    void startWork(Work work, int targetSize);
    void toggle();
    void checkUpdate(bool automatic);
    void openUpstream();

    Config* m_config = nullptr;
    CursorUpdater* m_updater = nullptr;
    QLabel* m_status = nullptr;
    QLabel* m_detail = nullptr;
    QLabel* m_updateStatus = nullptr;
    QPushButton* m_toggle = nullptr;
    QPushButton* m_check = nullptr;
    QPushButton* m_open = nullptr;
    QSlider* m_size = nullptr;
    QLabel* m_sizeValue = nullptr;
    QString m_updateUrl;
    bool m_busy = false;
    bool m_sizeSyncing = false;
    QTimer* m_applyTimer = nullptr;
    int m_pendingSize = 32;
};
