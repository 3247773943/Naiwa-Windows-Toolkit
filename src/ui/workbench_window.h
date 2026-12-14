#pragma once

#include "core/boost.h"
#include "services/boost_gateway.h"

#include <QFutureWatcher>
#include <QHash>
#include <QMainWindow>
#include <QPoint>
#include <QStringList>

class Config;
class QAction;
class QFrame;
class QLabel;
class QVBoxLayout;
class QButtonGroup;
class QCloseEvent;
class QDragEnterEvent;
class QDragLeaveEvent;
class QDragMoveEvent;
class QDropEvent;
class QEvent;
class QResizeEvent;
class QPushButton;
class QStackedWidget;
class QSystemTrayIcon;
class BallPage;
class BallSettingsDialog;
class ClipHotkey;
class ClipListener;
class ClipOcr;
class ClipPopup;
class ClipStore;
class ClipWindow;
class BackgroundWidget;
class CleanWindow;
class CursorPage;
class CampusPage;
class CampusWatch;
class ConverterPage;
class FloatingBall;
class MemoryMonitor;
class OverviewPage;
class ProjectorPage;
class SettingsPage;

class WorkbenchWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit WorkbenchWindow(Config* config, QWidget* parent = nullptr);
    ~WorkbenchWindow() override;

    void showPage(QString id);
    void openConverter(const QStringList& paths);
    void showDefaultPage();
    void goBack();
    void showFromTray();
    void setBallVisible(bool visible, bool persist);
    bool ballVisible() const;
    void runBoost();
    void runDeepBoost(const QString& strength);
    void refreshServiceState();
    void handleServiceAction(const QString& action);
    void previewBallAnimation(const QString& name);
    bool captureBallImage(const QString& path);
    void openBallSettings();
    bool cleanBusy() const;
    void startCleanScan();
    bool captureBallSettings(const QString& path);
    void captureSettingsClipboard(const QString& path);
    bool captureClipboardPopup(const QString& path);
    void closeBallSettings();

signals:
    void boostCompleted(const BoostResult& result);
    void boostOutcome(const BoostOutcome& outcome);

protected:
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void buildUi();
    void displayPage(QString id);
    void fadeInPage(QWidget* page);
    void showDropOverlay(bool visible);
    void updateBackBar();
    void ensureUi();
    void destroyUi();
    void buildTray();
    void wirePages();
    void applyOutcome(const BoostOutcome& outcome);
    void handleMemorySample(int percent, quint64 usedMB, quint64 totalMB);
    void refreshOverviewStats();
    void applyBackground();
    void applyTheme();
    void applySidebar();
    void rebuildPinnedNav();
    void animatePinnedIn(QPushButton* button);
    void animatePinnedOut(QPushButton* button);
    void updatePinDropLine();
    void updatePinnedEmptyHint();
    void handleModuleDrop(const QString& id, const QPoint& globalPos, bool fromPinned);
    int pinnedDropIndex(const QString& draggedId, const QPoint& globalPos) const;
    void toggleSidebar();
    void showClipboardQuick();
    void showClipboardPopup();
    ClipPopup* ensureClipPopup();
    void applyClipboardSettings();
    void restoreBackup(const QString& path);
    QPushButton* makeNavButton(const QString& id, const QString& text);

    Config* m_config = nullptr;
    QStackedWidget* m_stack = nullptr;
    QWidget* m_backBar = nullptr;
    QPushButton* m_backButton = nullptr;
    QString m_currentPage;
    QStringList m_history;
    QFrame* m_sidebar = nullptr;
    QVBoxLayout* m_sideLayout = nullptr;
    QWidget* m_brandTextBox = nullptr;
    QLabel* m_brandVersion = nullptr;
    QLabel* m_pinnedLabel = nullptr;
    QWidget* m_pinnedHost = nullptr;
    QVBoxLayout* m_pinnedLayout = nullptr;
    QLabel* m_pinnedHint = nullptr;
    QFrame* m_pinDropLine = nullptr;
    QFrame* m_dropOverlay = nullptr;
    QLabel* m_dropOverlayLabel = nullptr;
    QString m_pinDragId;
    bool m_pinNavReady = false;
    QPushButton* m_collapseButton = nullptr;
    QLabel* m_sidebarFooter = nullptr;
    QHash<QString, QPushButton*> m_pinnedButtons;
    QHash<QString, QWidget*> m_pages;
    QHash<QString, QPushButton*> m_navButtons;
    QSystemTrayIcon* m_tray = nullptr;
    BackgroundWidget* m_background = nullptr;
    QAction* m_trayBallAction = nullptr;
    OverviewPage* m_overview = nullptr;
    BallPage* m_ballPage = nullptr;
    CleanWindow* m_cleanPage = nullptr;
    CursorPage* m_cursorPage = nullptr;
    CampusPage* m_campusPage = nullptr;
    CampusWatch* m_campusWatch = nullptr;
    MemoryMonitor* m_memoryMonitor = nullptr;
    qint64 m_lastBoostAt = 0;
    bool m_autoBoostPending = false;
    int m_autoBoostPercent = 0;
    ProjectorPage* m_projectorPage = nullptr;
    ConverterPage* m_converterPage = nullptr;
    ClipStore* m_clipStore = nullptr;
    ClipListener* m_clipListener = nullptr;
    ClipOcr* m_clipOcr = nullptr;
    ClipWindow* m_clipPage = nullptr;
    ClipHotkey* m_clipHotkey = nullptr;
    ClipPopup* m_clipPopup = nullptr;
    SettingsPage* m_settingsPage = nullptr;
    FloatingBall* m_ball = nullptr;
    BallSettingsDialog* m_ballDialog = nullptr;
    QFutureWatcher<BoostResult>* m_normalWatcher = nullptr;
    QFutureWatcher<BoostOutcome>* m_deepWatcher = nullptr;
    bool m_boostRunning = false;
    bool m_serviceBusy = false;
    bool m_sidebarCollapsed = false;
};
