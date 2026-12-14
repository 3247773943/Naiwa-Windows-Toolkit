#pragma once

#include "core/update_checker.h"

#include <QWidget>

class ClipStore;
class Config;
class UpdateChecker;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QKeySequenceEdit;
class QPushButton;
class QScrollArea;
class QSlider;
class QSpinBox;
class QTimer;

class SettingsPage : public QWidget {
    Q_OBJECT

public:
    explicit SettingsPage(Config* config, ClipStore* clipStore = nullptr, QWidget* parent = nullptr);

    void refresh();
    void setHotkeyState(bool registered, bool enabled, const QString& detail);
    void scrollToClipboard();
    QWidget* takeClipboardPanel();

public slots:
    void checkUpdate();
    void checkUpdateSilently();

signals:
    void settingsChanged();
    void clipboardSettingsChanged();
    void updateFound(const UpdateInfo& info);
    void restoreRequested(const QString& path);

private:
    void pickBackground();
    void resetBackground();
    void runUpdateCheck(bool automatic);
    void applyClipLimit();
    void saveHotkey();
    void updateHotkeyState();

    Config* m_config = nullptr;
    ClipStore* m_clipStore = nullptr;
    QLabel* m_dataStatus = nullptr;
    QCheckBox* m_backupClipboard = nullptr;
    QLineEdit* m_userName = nullptr;
    QCheckBox* m_autostart = nullptr;
    QComboBox* m_closeAction = nullptr;
    QComboBox* m_startPage = nullptr;
    QComboBox* m_theme = nullptr;
    QCheckBox* m_mica = nullptr;
    QLabel* m_hint = nullptr;
    QLabel* m_backgroundName = nullptr;
    QPushButton* m_pickBackground = nullptr;
    QPushButton* m_resetBackground = nullptr;
    QSlider* m_backgroundDim = nullptr;
    QLabel* m_backgroundDimValue = nullptr;
    QScrollArea* m_scroll = nullptr;
    QWidget* m_clipboardPanel = nullptr;
    QSpinBox* m_clipMax = nullptr;
    QCheckBox* m_clipOcr = nullptr;
    QCheckBox* m_ballMenu = nullptr;
    QCheckBox* m_clipPlain = nullptr;
    QComboBox* m_hotkeyMode = nullptr;
    QKeySequenceEdit* m_hotkeyEdit = nullptr;
    QComboBox* m_hotkeyTarget = nullptr;
    QComboBox* m_popupPosition = nullptr;
    QPushButton* m_hotkeyReset = nullptr;
    QLabel* m_hotkeyState = nullptr;
    bool m_hotkeyRegistered = false;
    QString m_hotkeyDetail;
    QLabel* m_updateStatus = nullptr;
    QLabel* m_updatePending = nullptr;
    QPushButton* m_checkUpdate = nullptr;
    QPushButton* m_openReleases = nullptr;
    UpdateChecker* m_updater = nullptr;
    bool m_syncing = false;
    bool m_updateChecking = false;
    bool m_updateAutomatic = false;
};
