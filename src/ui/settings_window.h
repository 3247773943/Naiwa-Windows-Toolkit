// 备忘：设置窗口按页分，每页就是几张卡片；改完立刻写配置，不用点保存。
// 提醒（Qt）：卡片用 QFrame + 内联 QSS 画，颜色一律 theme::style("{muted}") 取，别在这里写死。
#pragma once

#include <QHash>
#include <QList>
#include <QPair>
#include <QString>
#include <QWidget>

class Config;
namespace updater { struct UpdateInfo; }
class QCheckBox;
class QComboBox;
class QFrame;
class QJsonObject;
class QGridLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSlider;
class QSpinBox;
class QStackedWidget;
class QTimer;

template <typename T>
class QFutureWatcher;

class SettingsWindow : public QWidget {
    Q_OBJECT

public:
    explicit SettingsWindow(Config* config, QWidget* parent = nullptr);
    void reloadFromConfig();
    void showPage(const QString& name);
    // 直接展开「高级」页（截图与自检用）
    void showAdvancedPage();

private:
    QWidget* makePage(const QList<QWidget*>& groups);
    void addPage(const QString& name, const QList<QWidget*>& groups);
    void fitNavHeight();
    void onPageChanged(int row);
    void toggleAdvanced(bool shown);

    QFrame* makeGroup(const QString& title, QGridLayout** grid);
    QSpinBox* addInt(QGridLayout* grid, int row, const QString& label, const QString& key,
                     const QString& suffix = QString());
    QCheckBox* addBool(QGridLayout* grid, int row, const QString& label, const QString& key,
                       bool readonly = false, const QString& note = QString());
    QComboBox* addChoice(QGridLayout* grid, int row, const QString& label, const QString& key,
                         const QList<QPair<QString, QString>>& choices);
    QLineEdit* addPathRow(QGridLayout* grid, int row, const QString& label, const QString& key);

    QFrame* groupBall();
    QFrame* groupSnap();
    QFrame* groupBoost();
    QFrame* groupClip();
    QFrame* groupClean();
    QFrame* groupData();
    QFrame* groupStartup();
    QFrame* groupAuthor();
    QFrame* groupUpdate();
    QFrame* groupAdvanced();

    void setValue(const QString& key, const QVariant& value);
    void setRowVisible(const QString& key, bool visible);
    void applySkinVisibility();
    void updateSizeLabel();
    void refreshStartupState();
    void refreshServiceState();
    void checkUpdatesNow();
    void resetSkippedVersion();
    void refreshSkippedState();
    void runServiceAction(const QString& action);
    void onServiceActionFinished();
    void flashStatus(const QString& text);
    QLabel* makeTip(const QString& text, QGridLayout* grid, int row);

    Config* m_config = nullptr;
    QListWidget* m_nav = nullptr;
    QStackedWidget* m_stack = nullptr;
    QPushButton* m_btnAdvanced = nullptr;
    QWidget* m_advancedPage = nullptr;
    QFrame* m_snapBox = nullptr;
    QLabel* m_sizeLabel = nullptr;
    QLabel* m_status = nullptr;
    QCheckBox* m_chkStartup = nullptr;
    QLabel* m_startupNote = nullptr;
    QLineEdit* m_dataNext = nullptr;
    QLabel* m_serviceStatus = nullptr;
    QPushButton* m_btnServiceInstall = nullptr;
    QPushButton* m_btnServiceRemove = nullptr;
    QFutureWatcher<QJsonObject>* m_serviceWatcher = nullptr;
    QFutureWatcher<updater::UpdateInfo>* m_updateWatcher = nullptr;
    QPushButton* m_btnCheckUpdate = nullptr;
    QPushButton* m_btnSkipReset = nullptr;
    QLabel* m_updateStatus = nullptr;
    QLabel* m_skipStatus = nullptr;
    QString m_serviceAction;

    QHash<QString, QWidget*> m_widgets;
    QHash<QString, QSlider*> m_sliders;
    QHash<QString, QList<QWidget*>> m_rows;
    bool m_loading = true;
    QTimer* m_statusTimer = nullptr;
};
