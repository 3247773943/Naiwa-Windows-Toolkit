// 备忘：加速球是工作台的一个模块页；普通加速只整理工作集，深度加速必须显式点，失败自动降级。
#include <QSignalBlocker>
#include "ui/ball_page.h"

#include "core/theme.h"

#include "ui/page_header.h"
#include "ui/toast.h"

#include "ui/naiva.h"

#include "core/boost.h"
#include "core/config.h"
#include "core/meminfo.h"
#include "ui/brand.h"
#include "ui/sparkline.h"

#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace {

QString mbText(quint64 mb) {
    return formatBytes(mb * 1024ULL * 1024ULL);
}

}  // namespace

BallPage::BallPage(Config* config, QWidget* parent)
    : QWidget(parent)
    , m_config(config) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    root->addWidget(scroll);

    auto* content = new QWidget(scroll);
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(theme::PAGE_MARGIN, theme::PAGE_MARGIN_TOP,
                               theme::PAGE_MARGIN, theme::PAGE_MARGIN_BOTTOM);
    layout->setSpacing(theme::SECTION_GAP);

    layout->addWidget(new PageHeader(QStringLiteral("加速球"),
                                     QStringLiteral("普通加速先用；深度加速走工作台服务，失败会自动降级。"),
                                     QString(), content));

    auto* hero = new QFrame(content);
    hero->setObjectName(QStringLiteral("Hero"));
    auto* heroLayout = new QHBoxLayout(hero);
    heroLayout->setContentsMargins(24, 22, 24, 22);
    heroLayout->setSpacing(24);

    auto* preview = new QLabel(hero);
    const QPixmap skinPixmap(naiva::resourceDir() + QStringLiteral("idle_right.png"));
    if (!skinPixmap.isNull()) {
        preview->setPixmap(skinPixmap.scaled(112, 112, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    } else {
        preview->setPixmap(makeBrandPixmap(112));
    }
    preview->setFixedSize(124, 124);
    preview->setAlignment(Qt::AlignCenter);
    heroLayout->addWidget(preview);

    auto* info = new QVBoxLayout;
    info->setSpacing(6);
    m_state = new QLabel(QStringLiteral("悬浮球未开启"), hero);
    m_state->setStyleSheet(QStringLiteral("font-size:22px;font-weight:700;color:%1;").arg(theme::palette().text.name()));
    info->addWidget(m_state);

    auto* desc = new QLabel(QStringLiteral("双击球或点“立即加速”整理工作集；拖动可换位置，右键有菜单。"),
                            hero);
    desc->setObjectName(QStringLiteral("Muted"));
    desc->setWordWrap(true);
    info->addWidget(desc);

    // 备忘：首版只有奶娃皮肤，配置键先留好，后续多皮肤直接在这里加选项。
    m_skin = new QLabel(hero);
    m_skin->setObjectName(QStringLiteral("Tiny"));
    m_skin->setToolTip(QStringLiteral("球体和悬浮球都跟奶娃黄主题走"));
    info->addWidget(m_skin);

    auto* row = new QHBoxLayout;
    m_boost = new QPushButton(QStringLiteral("立即加速"), hero);
    m_boost->setObjectName(QStringLiteral("Primary"));
    connect(m_boost, &QPushButton::clicked, this, [this] {
        Toast::notify(this, QStringLiteral("开始加速内存…"), Toast::Info, 1800);
        emit boostRequested();
    });
    row->addWidget(m_boost);

    m_toggle = new QPushButton(QStringLiteral("开启悬浮球"), hero);
    m_toggle->setObjectName(QStringLiteral("Ghost"));
    connect(m_toggle, &QPushButton::clicked, this, [this] {
        const bool next = !m_config->getBool(QStringLiteral("ball.enabled"));
        m_config->set(QStringLiteral("ball.enabled"), next);
        m_config->save();
        syncFromConfig();
        emit ballToggled(next);
    });
    row->addWidget(m_toggle);

    m_settings = new QPushButton(QStringLiteral("加速球设置…"), hero);
    m_settings->setObjectName(QStringLiteral("Ghost"));
    connect(m_settings, &QPushButton::clicked, this, &BallPage::openSettingsRequested);
    row->addWidget(m_settings);
    row->addStretch();
    info->addLayout(row);
    heroLayout->addLayout(info, 1);
    layout->addWidget(hero);

    auto* memory = new QFrame(content);
    memory->setObjectName(QStringLiteral("Panel"));
    auto* memoryLayout = new QVBoxLayout(memory);
    memoryLayout->setContentsMargins(20, 18, 20, 18);
    memoryLayout->setSpacing(8);
    auto* memoryTitle = new QLabel(QStringLiteral("内存趋势"), memory);
    memoryTitle->setObjectName(QStringLiteral("SectionTitle"));
    memoryLayout->addWidget(memoryTitle);
    m_memoryNow = new QLabel(QStringLiteral("正在采集最近 10 分钟的内存占用…"), memory);
    m_memoryNow->setObjectName(QStringLiteral("Muted"));
    memoryLayout->addWidget(m_memoryNow);
    m_spark = new Sparkline(memory);
    m_spark->setMinimumHeight(56);
    memoryLayout->addWidget(m_spark);
    auto* memoryHint = new QLabel(QStringLiteral("每 5 秒记一个点，最多留 120 个点；只读，不占内存。"), memory);
    memoryHint->setObjectName(QStringLiteral("Tiny"));
    memoryLayout->addWidget(memoryHint);
    layout->addWidget(memory);

    auto* deep = new QFrame(content);
    deep->setObjectName(QStringLiteral("Panel"));
    auto* deepLayout = new QVBoxLayout(deep);
    deepLayout->setContentsMargins(20, 18, 20, 18);
    deepLayout->setSpacing(10);
    auto* deepTitle = new QLabel(QStringLiteral("深度加速"), deep);
    deepTitle->setObjectName(QStringLiteral("SectionTitle"));
    deepLayout->addWidget(deepTitle);

    auto* deepRow = new QHBoxLayout;
    auto* strengthLabel = new QLabel(QStringLiteral("力度"), deep);
    strengthLabel->setObjectName(QStringLiteral("Muted"));
    deepRow->addWidget(strengthLabel);
    m_strength = new QComboBox(deep);
    m_strength->addItem(QStringLiteral("轻度：只清待机列表"), QStringLiteral("gentle"));
    m_strength->addItem(QStringLiteral("标准：待机列表 + 已修改页"), QStringLiteral("standard"));
    m_strength->addItem(QStringLiteral("彻底：再加系统工作集"), QStringLiteral("full"));
    m_strength->setCurrentIndex(1);
    m_strength->setMinimumWidth(240);
    deepRow->addWidget(m_strength);
    deepRow->addStretch();
    m_deepBoost = new QPushButton(QStringLiteral("深度加速"), deep);
    m_deepBoost->setObjectName(QStringLiteral("Primary"));
    connect(m_deepBoost, &QPushButton::clicked, this, [this] {
        Toast::notify(this, QStringLiteral("开始深度加速，可能需要几秒…"), Toast::Info, 2200);
        emit deepBoostRequested(m_strength->currentData().toString());
    });
    deepRow->addWidget(m_deepBoost);
    deepLayout->addLayout(deepRow);

    auto* deepHint = new QLabel(QStringLiteral("深度加速会清系统缓存，通常需要管理员服务；没装服务时会自动退回普通加速。"), deep);
    deepHint->setObjectName(QStringLiteral("Tiny"));
    deepHint->setWordWrap(true);
    deepLayout->addWidget(deepHint);

    m_deepResult = new QLabel(QStringLiteral("还没有深度加速记录"), deep);
    m_deepResult->setObjectName(QStringLiteral("Faint"));
    m_deepResult->setWordWrap(true);
    deepLayout->addWidget(m_deepResult);
    layout->addWidget(deep);

    auto* service = new QFrame(content);
    service->setObjectName(QStringLiteral("Panel"));
    auto* serviceLayout = new QVBoxLayout(service);
    serviceLayout->setContentsMargins(20, 18, 20, 18);
    serviceLayout->setSpacing(10);
    auto* serviceTitle = new QLabel(QStringLiteral("深度加速服务"), service);
    serviceTitle->setObjectName(QStringLiteral("SectionTitle"));
    serviceLayout->addWidget(serviceTitle);

    m_serviceState = new QLabel(QStringLiteral("正在检测服务…"), service);
    m_serviceState->setStyleSheet(QStringLiteral("font-size:17px;font-weight:700;color:%1;").arg(theme::palette().text.name()));
    serviceLayout->addWidget(m_serviceState);
    m_serviceDetail = new QLabel(QStringLiteral("服务只在本机命名管道上响应，不联网。"), service);
    m_serviceDetail->setObjectName(QStringLiteral("Muted"));
    m_serviceDetail->setWordWrap(true);
    serviceLayout->addWidget(m_serviceDetail);

    auto* serviceRow = new QHBoxLayout;
    m_installService = new QPushButton(QStringLiteral("安装服务"), service);
    m_installService->setObjectName(QStringLiteral("Ghost"));
    connect(m_installService, &QPushButton::clicked, this, [this] {
        emit serviceActionRequested(m_serviceAction);
    });
    serviceRow->addWidget(m_installService);

    m_startService = new QPushButton(QStringLiteral("启动服务"), service);
    m_startService->setObjectName(QStringLiteral("Ghost"));
    connect(m_startService, &QPushButton::clicked, this, [this] {
        emit serviceActionRequested(QStringLiteral("start"));
    });
    serviceRow->addWidget(m_startService);

    m_recheckService = new QPushButton(QStringLiteral("重新检测"), service);
    m_recheckService->setObjectName(QStringLiteral("Ghost"));
    connect(m_recheckService, &QPushButton::clicked, this, [this] {
        emit serviceActionRequested(QStringLiteral("diagnose"));
    });
    serviceRow->addWidget(m_recheckService);
    serviceRow->addStretch();
    serviceLayout->addLayout(serviceRow);
    layout->addWidget(service);

    auto* settings = new QFrame(content);
    settings->setObjectName(QStringLiteral("Panel"));
    auto* settingsLayout = new QVBoxLayout(settings);
    settingsLayout->setContentsMargins(20, 18, 20, 18);
    settingsLayout->setSpacing(12);
    auto* settingsTitle = new QLabel(QStringLiteral("启动方式"), settings);
    settingsTitle->setObjectName(QStringLiteral("SectionTitle"));
    settingsLayout->addWidget(settingsTitle);

    auto* modeRow = new QHBoxLayout;
    auto* modeLabel = new QLabel(QStringLiteral("悬浮球"), settings);
    modeLabel->setObjectName(QStringLiteral("Muted"));
    modeRow->addWidget(modeLabel);
    modeRow->addStretch();
    m_startMode = new QComboBox(settings);
    m_startMode->addItem(QStringLiteral("手动打开"), QStringLiteral("manual"));
    m_startMode->addItem(QStringLiteral("跟随工作台"), QStringLiteral("follow"));
    m_startMode->addItem(QStringLiteral("独立开机自启"), QStringLiteral("autostart"));
    modeRow->addWidget(m_startMode);
    settingsLayout->addLayout(modeRow);

    auto* hint = new QLabel(QStringLiteral("默认开；第一次打开工作台时会跟着出现，之后可以在这里关掉。"
                                           "独立开机自启只影响悬浮球，不影响工作台本身。"),
                            settings);
    hint->setObjectName(QStringLiteral("Tiny"));
    hint->setWordWrap(true);
    settingsLayout->addWidget(hint);
    layout->addWidget(settings);

    connect(m_startMode, &QComboBox::currentIndexChanged, this, [this](int) {
        m_config->set(QStringLiteral("ball.start_mode"), m_startMode->currentData().toString());
        m_config->save();
    });

    m_result = new QLabel(QStringLiteral("还没有加速记录"), content);
    m_result->setObjectName(QStringLiteral("Faint"));
    m_result->setWordWrap(true);
    layout->addWidget(m_result);
    layout->addStretch();
    scroll->setWidget(content);

    syncFromConfig();
}

void BallPage::syncFromConfig() {
    const bool enabled = m_config->getBool(QStringLiteral("ball.enabled"));
    m_toggle->setText(enabled ? QStringLiteral("关闭悬浮球") : QStringLiteral("开启悬浮球"));
    m_state->setText(enabled ? QStringLiteral("悬浮球已开启") : QStringLiteral("悬浮球未开启"));

    const QString skin = m_config->getString(QStringLiteral("ball.skin"), QStringLiteral("naiva"));
    m_skin->setText(skin.isEmpty() || skin == QStringLiteral("naiva")
                        ? QStringLiteral("皮肤：奶娃（默认）")
                        : QStringLiteral("皮肤：%1").arg(skin));

    const QString mode = m_config->getString(QStringLiteral("ball.start_mode"), QStringLiteral("follow"));
    const int index = m_startMode->findData(mode);
    if (index >= 0 && index != m_startMode->currentIndex()) {
        const QSignalBlocker blocker(m_startMode);
        m_startMode->setCurrentIndex(index);
    }
}

void BallPage::setMemoryHistory(const QVector<int>& history, int percent, quint64 usedMB,
                                 quint64 totalMB) {
    if (m_spark != nullptr) m_spark->setValues(history);
    if (m_memoryNow != nullptr) {
        m_memoryNow->setText(QStringLiteral("当前 %1% · %2 / %3")
                                 .arg(percent)
                                 .arg(mbText(usedMB), mbText(totalMB)));
    }
}

void BallPage::refresh() {
    m_state->setText(m_ballVisible ? QStringLiteral("悬浮球已开启") : QStringLiteral("悬浮球未开启"));
}

void BallPage::showOutcome(const BoostOutcome& outcome) {
    if (!outcome.ok) {
        QString text = QStringLiteral("加速失败：%1").arg(outcome.note.isEmpty() ? QStringLiteral("未知错误")
                                                                             : outcome.note);
        m_result->setText(text);
        return;
    }

    QString text;
    if (outcome.isDeep()) {
        text = QStringLiteral("深度加速完成：释放 %1；系统缓存 -%2；耗时 %3 ms。")
                   .arg(mbText(outcome.releasedMB))
                   .arg(mbText(static_cast<quint64>(qMax(0, outcome.cacheFreedMB))))
                   .arg(outcome.costMs);
        if (outcome.percentBefore > 0 && outcome.percentAfter > 0) {
            text += QStringLiteral("内存 %1% → %2%。").arg(outcome.percentBefore).arg(outcome.percentAfter);
        }
        m_deepResult->setText(text + (outcome.note.isEmpty() ? QString() : QStringLiteral("\n%1").arg(outcome.note)));
    } else {
        text = QStringLiteral("已整理 %1 个进程，跳过 %2 个；释放 %3，耗时 %4 ms。")
                   .arg(outcome.processes)
                   .arg(outcome.skipped)
                   .arg(mbText(outcome.releasedMB))
                   .arg(outcome.costMs);
        if (!outcome.note.isEmpty()) {
            text += QStringLiteral("\n%1").arg(outcome.note);
        }
    }
    m_result->setText(text);
}

void BallPage::showDeepNote(const QString& note) {
    m_deepResult->setText(note.isEmpty() ? QStringLiteral("这次走了普通加速") : note);
}

void BallPage::setBallVisible(bool visible) {
    m_ballVisible = visible;
    refresh();
}

void BallPage::setServiceState(const deep_client::ServiceDiagnosis& state) {
    m_serviceAction = state.installed ? QStringLiteral("repair") : QStringLiteral("install");
    m_installService->setText(state.installed ? QStringLiteral("修复服务") : QStringLiteral("安装服务"));
    m_startServiceEnabled = state.installed && !state.running;
    m_startService->setEnabled(m_startServiceEnabled);
    m_recheckService->setEnabled(true);

    if (!state.installed) {
        m_serviceState->setText(QStringLiteral("服务未安装"));
        m_serviceDetail->setText(QStringLiteral("不装也能普通加速；装上后深度加速才可用。安装会请求一次管理员权限。"));
    } else if (!state.running) {
        m_serviceState->setText(QStringLiteral("服务已安装，当前未运行"));
        m_serviceDetail->setText(state.reason.isEmpty()
                                     ? QStringLiteral("点“启动服务”或直接深度加速，工作台会尝试拉起。")
                                     : state.reason);
    } else if (!state.healthy || !state.pathOk) {
        m_serviceState->setText(QStringLiteral("服务需要修复"));
        m_serviceDetail->setText(state.reason.isEmpty()
                                     ? QStringLiteral("服务路径和当前程序不一致，点“修复服务”重新注册。")
                                     : state.reason);
    } else {
        m_serviceState->setText(QStringLiteral("服务运行中"));
        m_serviceDetail->setText(QStringLiteral("管道正常，可以深度加速。"));
    }
    m_serviceDetail->setToolTip(QStringLiteral("当前路径：%1\n期望路径：%2")
                                    .arg(state.imagePath.isEmpty() ? QStringLiteral("未知") : state.imagePath,
                                         state.expectedPath.isEmpty() ? QStringLiteral("未知") : state.expectedPath));
}

void BallPage::setBusy(bool busy) {
    m_busy = busy;
    m_boost->setEnabled(!busy);
    m_deepBoost->setEnabled(!busy);
    m_deepBoost->setText(busy ? QStringLiteral("加速中…") : QStringLiteral("深度加速"));
}

void BallPage::setServiceBusy(bool busy) {
    m_serviceBusy = busy;
    m_installService->setEnabled(!busy);
    m_startService->setEnabled(!busy && m_startServiceEnabled);
    m_recheckService->setEnabled(!busy);
    if (busy) {
        m_serviceState->setText(QStringLiteral("正在处理服务操作…"));
        m_serviceDetail->setText(QStringLiteral("如果弹出 UAC，请允许；完成后会自动重新检测。"));
    }
}
