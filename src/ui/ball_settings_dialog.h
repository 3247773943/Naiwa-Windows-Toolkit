#pragma once

#include "services/deep_client.h"

#include <QDialog>

class Config;
class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;

class BallSettingsDialog : public QDialog {
    Q_OBJECT

public:
    BallSettingsDialog(Config* config, const deep_client::ServiceDiagnosis& service, QWidget* parent = nullptr);

    void setServiceState(const deep_client::ServiceDiagnosis& service);
    void prepareAsPage();

signals:
    void animationRequested(const QString& name);
    void serviceActionRequested(const QString& action);
    void settingsChanged();

private:
    void buildUi();
    void syncFromConfig();
    void saveValue(const QString& key, const QVariant& value);
    void resetDefaults();
    void refreshService();

    Config* m_config = nullptr;
    deep_client::ServiceDiagnosis m_service;
    QSlider* m_size = nullptr;
    QLabel* m_sizeValue = nullptr;
    QCheckBox* m_bubble = nullptr;
    QCheckBox* m_sound = nullptr;
    QSlider* m_volume = nullptr;
    QLabel* m_volumeValue = nullptr;
    QComboBox* m_startMode = nullptr;
    QComboBox* m_strength = nullptr;
    QSpinBox* m_minInterval = nullptr;
    QCheckBox* m_autoBoost = nullptr;
    QSpinBox* m_autoThreshold = nullptr;
    QSpinBox* m_autoCooldown = nullptr;
    QLabel* m_serviceState = nullptr;
    QLabel* m_serviceDetail = nullptr;
    QPushButton* m_install = nullptr;
    QPushButton* m_start = nullptr;
    QPushButton* m_check = nullptr;
};
