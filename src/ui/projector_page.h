// 备忘：投屏器页只负责界面与会话编排；adb/scrcpy 的进程细节都在 services/projector 下。
#pragma once

#include "services/projector/projector_types.h"

#include <QHash>
#include <QRect>
#include <QSet>
#include <QSize>
#include <QVector>
#include <QWidget>

class Config;
class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QScrollArea;
class QScreen;
class QSpinBox;
class QTimer;
class EmptyState;
class ProjectorGuide;
class ProjectorOsd;
class ProjectorOverlay;

namespace projector {
class ProjectorMediaKeys;
class ProjectorSession;
}

class ProjectorPage : public QWidget {
    Q_OBJECT

public:
    explicit ProjectorPage(Config* config, QWidget* parent = nullptr);
    ~ProjectorPage() override;

    void onShown();
    void refreshStatus();
    void shutdown();
    // 全屏时低层键盘钩子回调过来；由页面自己决定是否真的退出。
    void leaveFullscreen();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void buildUi();
    QWidget* buildDevicePanel();
    QWidget* buildWirelessPanel();
    QWidget* buildStagePanel();
    QWidget* buildParamsPanel();
    QWidget* buildToolsPanel();

    projector::Params paramsFromUi() const;
    void loadParams();
    void saveParams();
    QString ensureRecordDir();
    const projector::Device* selectedDevice() const;
    QString deviceLabel(const projector::Device& device) const;
    void refreshDevices(bool force = false);
    void populateDevices();
    void updateDeviceButtons();
    void updateWirelessInputs();
    void updateHistoryCombo();
    void rememberDevice(const projector::Device& device, int port);
    void refreshTools();

    void beginSession();
    void stopSession();
    void restartSession();
    void toggleWindowMode();
    void embedWindow();
    void detachWindow();
    void startMediaKeys();
    void stopMediaKeys();

    void connectWireless();
    void connectHistory();
    void renameDevice();
    void showError(const QString& message);
    void setStatus(const QString& message);
    void updateOsd();
    void positionOsd();
    void installFullscreenEscapeHook();
    void removeFullscreenEscapeHook();
    void showFullscreenHint();
    QRect videoGlobalRect() const;
    void updateStageGeometry();
    void requestPhoneAspect(const QString& serial, bool refresh = false);
    void onVideoSize(const QSize& size);
    void enterFullscreen();
    void exitFullscreen();
    void toggleFullscreen();
    void copyError();

    Config* m_config = nullptr;
    projector::ProjectorSession* m_session = nullptr;
    projector::ProjectorMediaKeys* m_mediaKeys = nullptr;
    ProjectorGuide* m_guide = nullptr;
    ProjectorOsd* m_osd = nullptr;
    ProjectorOverlay* m_overlay = nullptr;
    QTimer* m_osdTimer = nullptr;
    QTimer* m_aspectTimer = nullptr;

    QVector<projector::Device> m_devices;
    QString m_selectedSerial;
    quintptr m_windowHandle = 0;
    QString m_windowMode = QStringLiteral("embedded");
    bool m_embedded = false;
    bool m_refreshing = false;
    bool m_wirelessBusy = false;
    bool m_allowWireless = false;
    QString m_allowedWirelessSerial;
    bool m_guideShown = false;
    qint64 m_lastRefreshMs = 0;
    double m_lastFps = 0.0;
    double m_lastRate = 0.0;
    double m_lastTotal = 0.0;

    QLabel* m_toolsLabel = nullptr;
    QLabel* m_deviceHint = nullptr;
    QLabel* m_deviceFound = nullptr;
    QLabel* m_stateLabel = nullptr;
    QLabel* m_errorLabel = nullptr;
    QLabel* m_audioHint = nullptr;
    QLabel* m_stageHint = nullptr;
    QListWidget* m_deviceList = nullptr;
    EmptyState* m_deviceEmpty = nullptr;
    QLineEdit* m_wirelessIp = nullptr;
    QSpinBox* m_wirelessPort = nullptr;
    QComboBox* m_historyCombo = nullptr;
    QComboBox* m_fpsCombo = nullptr;
    QComboBox* m_bitrateCombo = nullptr;
    QComboBox* m_sizeCombo = nullptr;
    QComboBox* m_audioCombo = nullptr;
    QCheckBox* m_turnOffBox = nullptr;
    QCheckBox* m_osdFpsBox = nullptr;
    QCheckBox* m_osdTrafficBox = nullptr;
    QCheckBox* m_mediaKeysBox = nullptr;
    QCheckBox* m_recordBox = nullptr;
    QLineEdit* m_recordDirEdit = nullptr;
    QLabel* m_recordHint = nullptr;
    QPushButton* m_recordChooseButton = nullptr;
    QPushButton* m_recordOpenButton = nullptr;
    QString m_recordDir;
    QString m_lastRecordingPath;
    QPushButton* m_refreshButton = nullptr;
    QPushButton* m_renameButton = nullptr;
    QPushButton* m_startButton = nullptr;
    QPushButton* m_stopButton = nullptr;
    QPushButton* m_wirelessButton = nullptr;
    QPushButton* m_historyButton = nullptr;
    QPushButton* m_applyButton = nullptr;
    QPushButton* m_modeButton = nullptr;
    QPushButton* m_guideButton = nullptr;
    QPushButton* m_copyErrorButton = nullptr;
    QScrollArea* m_scroll = nullptr;
    QWidget* m_stageHolder = nullptr;
    QFrame* m_stage = nullptr;
    QWidget* m_previewHost = nullptr;

    // 全屏是一层独立的黑底窗口：把同一个 scrcpy 窗口 reparent 进去，绝不重启投屏。
    QWidget* m_fullscreen = nullptr;
    QWidget* m_fullscreenHost = nullptr;
    QPushButton* m_fullscreenButton = nullptr;
    QLabel* m_fullscreenHint = nullptr;
    QTimer* m_fullscreenHintTimer = nullptr;
    bool m_fullscreenActive = false;
    bool m_fullscreenReturnEmbedded = true;
    QRect m_fullscreenReturnRect;

    double m_phoneAspect = 9.0 / 19.5;
    QHash<QString, double> m_aspectCache;
    QSet<QString> m_aspectPending;
};

