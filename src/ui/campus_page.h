// 提醒（Qt）：新增信号后要重新生成 moc，别只靠旧缓存。
// 备忘：校园网页只做界面与线程调度，网络/密码逻辑都在 services/campus 与 core/dpapi。
#pragma once

#include "services/campus.h"

#include <QFutureWatcher>
#include <QJsonObject>
#include <QWidget>

class Config;
class QCheckBox;
class QComboBox;
class QFrame;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;

class CampusPage : public QWidget {
    Q_OBJECT

public:
    explicit CampusPage(Config* config, QWidget* parent = nullptr);

    // 页面切回来时只刷新状态，不重新覆盖用户正在编辑的账号字段。
    void refreshStatus();
    void refreshAll();
    // 自动重连在后台跑，页面只负责把最近一次结果写给人看。
    void setReconnectStatus(const QString& text);

signals:
    void reconnectToggled(bool enabled);
    void manualConnectStarted();

private:
    QFrame* makeCard(const QString& title, QGridLayout** gridOut);
    void addRow(QGridLayout* grid, int row, const QString& label, QWidget* widget,
                const QString& note = {});
    void buildUi();
    void reload();
    void loadPortal(const campus::Portal& portal);
    bool save(bool silent);
    void setBusy(bool busy);
    void connectNow();
    void testNetwork();
    void openLog();
    void clearLog();
    void addPortal();
    void editPortal();
    void deletePortal();
    void toggleStorage();
    void onPortalChanged(int index);
    void onAutoToggled(bool checked);
    void onStartupToggled(bool checked);
    void onReconnectToggled(bool checked);

    Config* m_config = nullptr;
    QComboBox* m_portalCombo = nullptr;
    QLineEdit* m_nameEdit = nullptr;
    QLineEdit* m_baseEdit = nullptr;
    QLineEdit* m_accountEdit = nullptr;
    QLineEdit* m_passwordEdit = nullptr;
    QLineEdit* m_ssidEdit = nullptr;
    QPushButton* m_storageButton = nullptr;
    QPushButton* m_saveButton = nullptr;
    QPushButton* m_connectButton = nullptr;
    QPushButton* m_testButton = nullptr;
    QCheckBox* m_autoCheck = nullptr;
    QCheckBox* m_startupCheck = nullptr;
    QCheckBox* m_reconnectCheck = nullptr;
    QLabel* m_wifiLabel = nullptr;
    QLabel* m_authLabel = nullptr;
    QLabel* m_lastLabel = nullptr;
    QLabel* m_noteLabel = nullptr;
    QLabel* m_statusLabel = nullptr;
    QLabel* m_autoNote = nullptr;
    QLabel* m_reconnectNote = nullptr;
    QLabel* m_reconnectLabel = nullptr;
    QPlainTextEdit* m_logView = nullptr;
    bool m_loading = false;
    bool m_busy = false;
    bool m_encrypt = false;
    QString m_pendingPortalId;

    QFutureWatcher<campus::LoginResult>* m_connectWatcher = nullptr;
    QFutureWatcher<QJsonObject>* m_testWatcher = nullptr;
    QFutureWatcher<QJsonObject>* m_refreshWatcher = nullptr;
};
