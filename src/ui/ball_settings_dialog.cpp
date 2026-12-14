// 备忘：这是加速球自己的设置，不是工作台设置。右键球点「加速球设置」就开这里。
#include "ui/ball_settings_dialog.h"

#include "ui/page_header.h"
#include "ui/toast.h"

#include "core/config.h"
#include "core/log.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include <utility>

namespace {
QString stateText(const deep_client::ServiceDiagnosis& s) {
    if (!s.installed) return QStringLiteral("未安装");
    if (!s.running) return QStringLiteral("已安装，未运行");
    if (!s.healthy) return QStringLiteral("运行中，但状态异常");
    return QStringLiteral("运行正常");
}
}

BallSettingsDialog::BallSettingsDialog(Config* config, const deep_client::ServiceDiagnosis& service, QWidget* parent)
    : QDialog(parent), m_config(config), m_service(service) {
    setWindowTitle(QStringLiteral("加速球设置"));
    setMinimumWidth(560);
    buildUi();
    syncFromConfig();
    refreshService();
}

void BallSettingsDialog::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(22, 20, 22, 18);
    root->setSpacing(14);

    root->addWidget(new PageHeader(QStringLiteral("加速球设置"),
                                   QStringLiteral("皮肤、拖拽、声音和深度加速；工作台设置里管的是另一套。"),
                                   QString(), this));

    auto* body = new QGroupBox(QStringLiteral("球体与皮肤"), this);
    auto* form = new QFormLayout(body);
    auto* sizeRow = new QHBoxLayout();
    m_size = new QSlider(Qt::Horizontal, body);
    m_size->setRange(64, 160);
    m_sizeValue = new QLabel(body);
    m_sizeValue->setMinimumWidth(56);
    m_sizeValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    sizeRow->addWidget(m_size, 1);
    sizeRow->addWidget(m_sizeValue);
    form->addRow(QStringLiteral("尺寸"), sizeRow);

    m_bubble = new QCheckBox(QStringLiteral("悬浮时显示内存气泡"), body);
    form->addRow(QString(), m_bubble);
    m_sound = new QCheckBox(QStringLiteral("动画带声音"), body);
    form->addRow(QString(), m_sound);
    auto* volRow = new QHBoxLayout();
    m_volume = new QSlider(Qt::Horizontal, body);
    m_volume->setRange(0, 100);
    m_volumeValue = new QLabel(body);
    m_volumeValue->setMinimumWidth(56);
    m_volumeValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    volRow->addWidget(m_volume, 1);
    volRow->addWidget(m_volumeValue);
    form->addRow(QStringLiteral("音量"), volRow);
    root->addWidget(body);

    auto* launch = new QGroupBox(QStringLiteral("启动方式"), this);
    auto* launchForm = new QFormLayout(launch);
    m_startMode = new QComboBox(launch);
    m_startMode->addItem(QStringLiteral("手动打开"), QStringLiteral("manual"));
    m_startMode->addItem(QStringLiteral("跟随工作台"), QStringLiteral("follow"));
    m_startMode->addItem(QStringLiteral("独立开机自启"), QStringLiteral("autostart"));
    launchForm->addRow(QStringLiteral("悬浮球"), m_startMode);
    auto* launchTip = new QLabel(QStringLiteral("独立开机自启只影响悬浮球，不会改变工作台自身的开机自启。"), launch);
    launchTip->setObjectName(QStringLiteral("Muted"));
    launchTip->setWordWrap(true);
    launchForm->addRow(launchTip);
    root->addWidget(launch);

    auto* deep = new QGroupBox(QStringLiteral("深度加速"), this);
    auto* deepForm = new QFormLayout(deep);
    m_strength = new QComboBox(deep);
    m_strength->addItem(QStringLiteral("轻度：只清待机列表"), QStringLiteral("gentle"));
    m_strength->addItem(QStringLiteral("标准：待机列表 + 已修改页"), QStringLiteral("standard"));
    m_strength->addItem(QStringLiteral("完整：再加系统缓存"), QStringLiteral("full"));
    deepForm->addRow(QStringLiteral("力度"), m_strength);
    m_minInterval = new QSpinBox(deep);
    m_minInterval->setRange(200, 10000);
    m_minInterval->setSingleStep(100);
    m_minInterval->setSuffix(QStringLiteral(" ms"));
    m_minInterval->setMinimumWidth(120);
    deepForm->addRow(QStringLiteral("两次加速最小间隔"), m_minInterval);

    m_autoBoost = new QCheckBox(QStringLiteral("内存到阈值时自动普通加速"), deep);
    deepForm->addRow(QString(), m_autoBoost);
    m_autoThreshold = new QSpinBox(deep);
    m_autoThreshold->setRange(70, 95);
    m_autoThreshold->setSuffix(QStringLiteral(" %"));
    m_autoThreshold->setMinimumWidth(120);
    deepForm->addRow(QStringLiteral("触发阈值"), m_autoThreshold);
    m_autoCooldown = new QSpinBox(deep);
    m_autoCooldown->setRange(60, 1800);
    m_autoCooldown->setSingleStep(30);
    m_autoCooldown->setSuffix(QStringLiteral(" 秒"));
    m_autoCooldown->setMinimumWidth(120);
    deepForm->addRow(QStringLiteral("两次自动加速间隔"), m_autoCooldown);
    auto* autoTip = new QLabel(QStringLiteral("全屏游戏、演示或系统忙的时候不触发；同一分钟内最多一次。"), deep);
    autoTip->setObjectName(QStringLiteral("Muted"));
    autoTip->setWordWrap(true);
    deepForm->addRow(autoTip);

    m_serviceState = new QLabel(deep);
    m_serviceState->setObjectName(QStringLiteral("Accent"));
    deepForm->addRow(QStringLiteral("服务状态"), m_serviceState);
    m_serviceDetail = new QLabel(deep);
    m_serviceDetail->setObjectName(QStringLiteral("Muted"));
    m_serviceDetail->setWordWrap(true);
    deepForm->addRow(m_serviceDetail);

    auto* serviceButtons = new QHBoxLayout();
    m_install = new QPushButton(QStringLiteral("安装 / 修复服务"), deep);
    m_install->setObjectName(QStringLiteral("Primary"));
    m_start = new QPushButton(QStringLiteral("启动服务"), deep);
    m_start->setObjectName(QStringLiteral("Ghost"));
    m_check = new QPushButton(QStringLiteral("重新检测"), deep);
    m_check->setObjectName(QStringLiteral("Ghost"));
    serviceButtons->addWidget(m_install);
    serviceButtons->addWidget(m_start);
    serviceButtons->addWidget(m_check);
    serviceButtons->addStretch(1);
    deepForm->addRow(serviceButtons);
    root->addWidget(deep);

    auto* anim = new QGroupBox(QStringLiteral("动画预览"), this);
    auto* animLayout = new QVBoxLayout(anim);
    auto* animHint = new QLabel(
        QStringLiteral("四种预览都在球上播放，不改皮肤和开关。跳舞 1 轻快、跳舞 2 连跳、跳舞 3 慢摇，笑一下是短促的眯眼笑。"),
        anim);
    animHint->setObjectName(QStringLiteral("Tiny"));
    animHint->setWordWrap(true);
    animLayout->addWidget(animHint);
    auto* animRow = new QHBoxLayout;
    for (const auto& pair : {std::pair<QString, QString>{QStringLiteral("跳舞1"), QStringLiteral("dance1")},
                             {QStringLiteral("跳舞2"), QStringLiteral("dance2")},
                             {QStringLiteral("跳舞3"), QStringLiteral("dance3")},
                             {QStringLiteral("笑一下"), QStringLiteral("laugh")}}) {
        auto* b = new QPushButton(pair.first, anim);
        b->setObjectName(QStringLiteral("Ghost"));
        const QString name = pair.second;
        if (name == QStringLiteral("dance1")) {
            b->setToolTip(QStringLiteral("轻快节拍，用来快速看动画流畅度。"));
        } else if (name == QStringLiteral("dance2")) {
            b->setToolTip(QStringLiteral("连续跳两段，动作幅度更大。"));
        } else if (name == QStringLiteral("dance3")) {
            b->setToolTip(QStringLiteral("慢节奏摇摆，不赶时间的时候看。"));
        } else {
            b->setToolTip(QStringLiteral("眯眼笑一下，动画很短，不占太久。"));
        }
        connect(b, &QPushButton::clicked, this, [this, name] { emit animationRequested(name); });
        animRow->addWidget(b);
    }
    animLayout->addLayout(animRow);
    auto* reset = new QPushButton(QStringLiteral("恢复默认"), anim);
    reset->setObjectName(QStringLiteral("Ghost"));
    animRow->addWidget(reset);
    root->addWidget(anim);

    auto* foot = new QDialogButtonBox(QDialogButtonBox::Close, this);
    if (QPushButton* close = foot->button(QDialogButtonBox::Close)) {
        close->setText(QStringLiteral("关闭"));
        close->setMinimumWidth(96);
    }
    root->addWidget(foot);

    connect(m_size, &QSlider::valueChanged, this, [this](int v) {
        m_sizeValue->setText(QStringLiteral("%1 px").arg(v));
        saveValue(QStringLiteral("ball.size"), v);
        emit settingsChanged();
    });
    connect(m_bubble, &QCheckBox::toggled, this, [this](bool on) {
        saveValue(QStringLiteral("skin.bubble"), on);
        saveValue(QStringLiteral("ball.bubble"), on);
        Toast::notify(this, on ? QStringLiteral("悬浮时显示内存气泡：已开启。")
                               : QStringLiteral("悬浮时显示内存气泡：已关闭。"),
                     Toast::Info, 2000);
    });
    connect(m_sound, &QCheckBox::toggled, this, [this](bool on) {
        saveValue(QStringLiteral("skin.sound"), on);
        saveValue(QStringLiteral("ball.sound"), on);
        Toast::notify(this, on ? QStringLiteral("动画声音：已开启。") : QStringLiteral("动画声音：已关闭。"),
                     Toast::Info, 2000);
    });
    connect(m_volume, &QSlider::valueChanged, this, [this](int v) {
        m_volumeValue->setText(QStringLiteral("%1%").arg(v));
        saveValue(QStringLiteral("skin.volume"), v);
        saveValue(QStringLiteral("ball.volume"), v);
    });
    connect(m_startMode, &QComboBox::currentIndexChanged, this, [this](int) {
        saveValue(QStringLiteral("ball.start_mode"), m_startMode->currentData());
        emit settingsChanged();
    });
    connect(m_strength, &QComboBox::currentIndexChanged, this, [this](int) {
        saveValue(QStringLiteral("boost.deep_strength"), m_strength->currentData());
    });
    connect(m_minInterval, &QSpinBox::valueChanged, this, [this](int v) {
        saveValue(QStringLiteral("boost.min_interval_ms"), v);
    });
    connect(m_autoBoost, &QCheckBox::toggled, this, [this](bool on) {
        saveValue(QStringLiteral("boost.auto_enabled"), on);
        m_autoThreshold->setEnabled(on);
        m_autoCooldown->setEnabled(on);
        emit settingsChanged();
        Toast::notify(this, on ? QStringLiteral("内存自动加速：已开启。") : QStringLiteral("内存自动加速：已关闭。"),
                     Toast::Info, 2000);
    });
    connect(m_autoThreshold, &QSpinBox::valueChanged, this, [this](int v) {
        saveValue(QStringLiteral("boost.auto_threshold"), v);
    });
    connect(m_autoCooldown, &QSpinBox::valueChanged, this, [this](int v) {
        saveValue(QStringLiteral("boost.auto_cooldown_s"), v);
    });
    connect(m_install, &QPushButton::clicked, this, [this] {
        const bool installed = m_service.installed;
        Toast::notify(this,
                      installed ? QStringLiteral("正在修复加速服务…") : QStringLiteral("正在安装加速服务…"),
                      Toast::Info, 2000);
        emit serviceActionRequested(installed ? QStringLiteral("repair") : QStringLiteral("install"));
    });
    connect(m_start, &QPushButton::clicked, this, [this] { emit serviceActionRequested(QStringLiteral("start")); });
    connect(m_check, &QPushButton::clicked, this, [this] {
        m_service = deep_client::diagnose();
        refreshService();
    });
    connect(reset, &QPushButton::clicked, this, &BallSettingsDialog::resetDefaults);
    connect(foot, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

void BallSettingsDialog::syncFromConfig() {
    // 载入配置和恢复默认值时不要弹「已开启/已关闭」，只有用户动手才提示。
    const QSignalBlocker bubbleBlocker(m_bubble);
    const QSignalBlocker soundBlocker(m_sound);
    const QSignalBlocker autoBoostBlocker(m_autoBoost);
    m_size->setValue(m_config->getInt(QStringLiteral("ball.size"), 88));
    m_sizeValue->setText(QStringLiteral("%1 px").arg(m_size->value()));
    m_bubble->setChecked(m_config->getBool(QStringLiteral("skin.bubble"), true));
    m_sound->setChecked(m_config->getBool(QStringLiteral("skin.sound"), true));
    m_volume->setValue(m_config->getInt(QStringLiteral("skin.volume"), 70));
    m_volumeValue->setText(QStringLiteral("%1%").arg(m_volume->value()));
    const QString mode = m_config->getString(QStringLiteral("ball.start_mode"), QStringLiteral("follow"));
    int modeIndex = m_startMode->findData(mode);
    m_startMode->setCurrentIndex(modeIndex >= 0 ? modeIndex : 1);
    const QString strength = m_config->getString(QStringLiteral("boost.deep_strength"), QStringLiteral("standard"));
    int strengthIndex = m_strength->findData(strength);
    m_strength->setCurrentIndex(strengthIndex >= 0 ? strengthIndex : 1);
    m_minInterval->setValue(m_config->getInt(QStringLiteral("boost.min_interval_ms"), 800));
    const bool autoOn = m_config->getBool(QStringLiteral("boost.auto_enabled"), false);
    m_autoBoost->setChecked(autoOn);
    m_autoThreshold->setValue(m_config->getInt(QStringLiteral("boost.auto_threshold"), 85));
    m_autoCooldown->setValue(m_config->getInt(QStringLiteral("boost.auto_cooldown_s"), 300));
    m_autoThreshold->setEnabled(autoOn);
    m_autoCooldown->setEnabled(autoOn);
}

void BallSettingsDialog::saveValue(const QString& key, const QVariant& value) {
    m_config->set(key, QJsonValue::fromVariant(value));
    m_config->save();
}

void BallSettingsDialog::resetDefaults() {
    m_config->set(QStringLiteral("ball.size"), 88);
    m_config->set(QStringLiteral("skin.bubble"), true);
    m_config->set(QStringLiteral("skin.sound"), true);
    m_config->set(QStringLiteral("skin.volume"), 70);
    m_config->set(QStringLiteral("ball.start_mode"), QStringLiteral("follow"));
    m_config->set(QStringLiteral("boost.deep_strength"), QStringLiteral("standard"));
    m_config->set(QStringLiteral("boost.min_interval_ms"), 800);
    m_config->set(QStringLiteral("boost.auto_enabled"), false);
    m_config->set(QStringLiteral("boost.auto_threshold"), 85);
    m_config->set(QStringLiteral("boost.auto_cooldown_s"), 300);
    m_config->save();
    syncFromConfig();
    emit settingsChanged();
}

void BallSettingsDialog::refreshService() {
    m_serviceState->setText(stateText(m_service));
    m_serviceDetail->setText(m_service.reason);
    m_start->setEnabled(m_service.installed && !m_service.running);
    m_install->setText(m_service.installed ? QStringLiteral("修复服务") : QStringLiteral("安装服务"));
}

void BallSettingsDialog::setServiceState(const deep_client::ServiceDiagnosis& service) {
    m_service = service;
    refreshService();
}

void BallSettingsDialog::prepareAsPage() {
    setWindowFlags(Qt::Widget);
    if (auto* box = findChild<QDialogButtonBox*>()) {
        box->hide();
    }
}
