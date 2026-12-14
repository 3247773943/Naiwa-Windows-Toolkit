#pragma once

#include "services/boost_gateway.h"
#include "services/deep_client.h"

#include <QVector>
#include <QWidget>

class Config;
class QComboBox;
class QLabel;
class QPushButton;
class Sparkline;

class BallPage : public QWidget {
    Q_OBJECT

public:
    explicit BallPage(Config* config, QWidget* parent = nullptr);

    void refresh();
    void setMemoryHistory(const QVector<int>& history, int percent, quint64 usedMB, quint64 totalMB);
    void showOutcome(const BoostOutcome& outcome);
    void showDeepNote(const QString& note);
    void setBallVisible(bool visible);
    void setServiceState(const deep_client::ServiceDiagnosis& state);
    void setBusy(bool busy);
    void setServiceBusy(bool busy);

signals:
    void ballToggled(bool enabled);
    void boostRequested();
    void deepBoostRequested(const QString& strength);
    void serviceActionRequested(const QString& action);
    void openSettingsRequested();

private:
    void syncFromConfig();

    Config* m_config = nullptr;
    QLabel* m_state = nullptr;
    QLabel* m_memoryNow = nullptr;
    Sparkline* m_spark = nullptr;
    QLabel* m_skin = nullptr;
    QPushButton* m_toggle = nullptr;
    QPushButton* m_settings = nullptr;
    QPushButton* m_boost = nullptr;
    QLabel* m_result = nullptr;
    QComboBox* m_startMode = nullptr;
    QComboBox* m_strength = nullptr;
    QPushButton* m_deepBoost = nullptr;
    QLabel* m_deepResult = nullptr;
    QLabel* m_serviceState = nullptr;
    QLabel* m_serviceDetail = nullptr;
    QPushButton* m_installService = nullptr;
    QPushButton* m_startService = nullptr;
    QPushButton* m_recheckService = nullptr;
    QString m_serviceAction = QStringLiteral("install");
    bool m_ballVisible = false;
    bool m_busy = false;
    bool m_serviceBusy = false;
    bool m_startServiceEnabled = false;
};
