// 备忘：总览只读状态，不常驻定时器；打开页面、手动加速和回到窗口时才刷新。
#include <QColor>
#include <QHBoxLayout>
#include "ui/overview_page.h"

#include "ui/page_header.h"

#include "core/config.h"
#include "core/meminfo.h"
#include "core/storage_scan.h"
#include "core/theme.h"
#include "core/version.h"
#include "ui/module_card.h"
#include "ui/sparkline.h"
#include "ui/toast.h"

#include <QDate>
#include <QFrame>
#include <QInputDialog>
#include <QGridLayout>
#include <QMouseEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

#include <functional>

namespace {

QLabel* makeLabel(const QString& text, const QString& objectName, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setObjectName(objectName);
    return label;
}

class StatCard : public QFrame {
public:
    explicit StatCard(QWidget* parent = nullptr) : QFrame(parent) {}
    std::function<void()> onClick;

protected:
    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && rect().contains(event->pos()) && onClick) {
            onClick();
        }
        QFrame::mouseReleaseEvent(event);
    }
};

StatCard* makeStatTile(const QString& caption, QLabel** value, QLabel** hintOut,
                       const QString& hintText, const QString& accent,
                       const std::function<void()>& onClick, QWidget* parent) {
    auto* tile = new StatCard(parent);
    tile->onClick = onClick;
    tile->setCursor(Qt::PointingHandCursor);
    tile->setObjectName(QStringLiteral("StatTile"));
    auto* layout = new QVBoxLayout(tile);
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(4);

    auto* captionLabel = makeLabel(caption, QStringLiteral("Faint"), tile);
    layout->addWidget(captionLabel);

    auto* valueLabel = new QLabel(QStringLiteral("—"), tile);
    if (accent.compare(QStringLiteral("#F4F5F7"), Qt::CaseInsensitive) == 0) {
        // 备忘：这里交给主题 QSS 上色，切换日夜时不用重建页面。
        valueLabel->setObjectName(QStringLiteral("StatValue"));
    } else {
        valueLabel->setStyleSheet(QStringLiteral("font-size:21px;font-weight:700;color:%1;").arg(accent));
    }
    layout->addWidget(valueLabel);
    *value = valueLabel;

    auto* hint = makeLabel(hintText, QStringLiteral("Tiny"), tile);
    layout->addWidget(hint);
    if (hintOut != nullptr) {
        *hintOut = hint;
    }
    tile->setStyleSheet(QStringLiteral("QFrame#StatTile:hover{border:1px solid %1;}")
                            .arg(theme::palette().accent.name()));
    return tile;
}

} // namespace

OverviewPage::OverviewPage(Config* config, QWidget* parent)
    : QWidget(parent), m_config(config) {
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

    auto* header = new PageHeader(QStringLiteral("总览"),
                                  QStringLiteral("功能、状态和下一步，都在这里。"), QString(), content);
    auto* refresh = new QPushButton(QStringLiteral("刷新"), content);
    refresh->setObjectName(QStringLiteral("Ghost"));
    connect(refresh, &QPushButton::clicked, this, &OverviewPage::reload);
    header->actions()->addWidget(refresh);
    layout->addWidget(header);

    auto* hero = new QFrame(content);
    hero->setObjectName(QStringLiteral("Hero"));
    auto* heroLayout = new QHBoxLayout(hero);
    heroLayout->setContentsMargins(24, 22, 24, 22);
    heroLayout->setSpacing(20);

    auto* heroText = new QVBoxLayout;
    heroText->setSpacing(6);
    heroText->addWidget(makeLabel(QStringLiteral("奶娃工作台"), QStringLiteral("SectionHint"), hero));
    auto* helloRow = new QHBoxLayout;
    helloRow->setSpacing(2);
    auto* hello = makeLabel(QStringLiteral("下午好，"), QStringLiteral("HeroGreeting"), hero);
    helloRow->addWidget(hello);
    m_userName = new QPushButton(QStringLiteral("书写晴天"), hero);
    m_userName->setObjectName(QStringLiteral("UserName"));
    m_userName->setCursor(Qt::PointingHandCursor);
    m_userName->setToolTip(QStringLiteral("点一下改称呼"));
    connect(m_userName, &QPushButton::clicked, this, &OverviewPage::editUserName);
    helloRow->addWidget(m_userName);
    helloRow->addStretch();
    heroText->addLayout(helloRow);
    heroText->addWidget(makeLabel(QStringLiteral("今天也让电脑轻一点。"), QStringLiteral("PageSub"), hero));
    heroText->addSpacing(6);

    auto* heroButtons = new QHBoxLayout;
    auto* boostButton = new QPushButton(QStringLiteral("立即加速"), hero);
    boostButton->setObjectName(QStringLiteral("Primary"));
    connect(boostButton, &QPushButton::clicked, this, [this] {
        Toast::notify(this, QStringLiteral("开始加速内存…"), Toast::Info, 1800);
        emit boostRequested();
    });
    heroButtons->addWidget(boostButton);

    auto* ballButton = new QPushButton(QStringLiteral("打开悬浮球"), hero);
    ballButton->setObjectName(QStringLiteral("Ghost"));
    connect(ballButton, &QPushButton::clicked, this, &OverviewPage::ballRequested);
    heroButtons->addWidget(ballButton);
    heroButtons->addStretch();
    heroText->addLayout(heroButtons);
    heroLayout->addLayout(heroText, 1);

    auto* heroStatus = new QVBoxLayout;
    heroStatus->setSpacing(2);
    auto* percentCaption = makeLabel(QStringLiteral("内存占用"), QStringLiteral("Faint"), hero);
    percentCaption->setAlignment(Qt::AlignRight);
    heroStatus->addWidget(percentCaption);
    m_heroPercent = new QLabel(QStringLiteral("—"), hero);
    m_heroPercent->setAlignment(Qt::AlignRight);
    m_heroPercent->setStyleSheet(QStringLiteral("font-size:40px;font-weight:700;color:%1;").arg(theme::palette().accent.name()));
    heroStatus->addWidget(m_heroPercent);
    m_heroDetail = makeLabel(QStringLiteral("读取中"), QStringLiteral("Faint"), hero);
    m_heroDetail->setAlignment(Qt::AlignRight);
    heroStatus->addWidget(m_heroDetail);
    m_spark = new Sparkline(hero);
    m_spark->setFixedSize(190, 46);
    heroStatus->addWidget(m_spark, 0, Qt::AlignRight);
    m_heroHint = makeLabel(QStringLiteral("奶娃黄 = 今天的主色"), QStringLiteral("Tiny"), hero);
    m_heroHint->setAlignment(Qt::AlignRight);
    heroStatus->addWidget(m_heroHint);
    heroLayout->addLayout(heroStatus);
    layout->addWidget(hero);

    auto* stats = new QHBoxLayout;
    stats->setSpacing(12);
    stats->addWidget(makeStatTile(QStringLiteral("内存"), &m_memValue, &m_memHint,
                                  QStringLiteral("5 秒刷新 · 点开加速球"), QStringLiteral("#F4F5F7"),
                                  [this] { emit ballRequested(); }, content), 1);
    stats->addWidget(makeStatTile(QStringLiteral("C 盘"), &m_diskValue, &m_diskHint,
                                  QStringLiteral("点开清理"), QStringLiteral("#63C98B"),
                                  [this] { emit diskRequested(); }, content), 1);
    stats->addWidget(makeStatTile(QStringLiteral("剪贴板"), &m_clipValue, &m_clipHint,
                                  QStringLiteral("点开历史"), QStringLiteral("#7FB4E8"),
                                  [this] { emit clipboardRequested(); }, content), 1);
    stats->addWidget(makeStatTile(QStringLiteral("版本"), &m_versionValue, &m_versionHint,
                                  QStringLiteral("检查更新"), theme::palette().accent.name(),
                                  [this] { emit updateRequested(); }, content), 1);
    layout->addLayout(stats);

    m_diskTimer = new QTimer(this);
    m_diskTimer->setInterval(60 * 1000);
    connect(m_diskTimer, &QTimer::timeout, this, &OverviewPage::refreshDisk);
    m_diskTimer->start();

    auto* commonRow = new QHBoxLayout;
    commonRow->addWidget(makeLabel(QStringLiteral("功能"), QStringLiteral("SectionTitle"), content));
    commonRow->addStretch();
    auto* commonHint = makeLabel(QStringLiteral("置顶卡片会出现在最前"), QStringLiteral("Tiny"), content);
    commonRow->addWidget(commonHint);
    layout->addLayout(commonRow);

    auto* cards = new QGridLayout;
    cards->setHorizontalSpacing(12);
    cards->setVerticalSpacing(12);
    const auto wireCard = [this](ModuleCard* card, const QString& id) {
        card->setModuleId(id);
        m_cards.insert(id, card);
        connect(card, &ModuleCard::pinRequested, this, &OverviewPage::togglePin);
        connect(card, &ModuleCard::dragged, this, &OverviewPage::moduleDragged);
    };
    m_ballCard = new ModuleCard(QStringLiteral("加速球"),
                                QStringLiteral("悬浮球可拖到桌面任意位置；右键出菜单，悬停看内存气泡，跳舞、笑一下等动画和声音都能单独开关，深度加速走工作台服务。"),
                                QStringLiteral("性能"), QColor(QStringLiteral("#F5C451")), content);
    m_ballCard->setStatus(QStringLiteral("可用"));
    wireCard(m_ballCard, QStringLiteral("ball"));
    connect(m_ballCard, &ModuleCard::activated, this, [this] { emit moduleRequested(QStringLiteral("ball")); });
    cards->addWidget(m_ballCard, 0, 0);

    auto* cleanCard = new ModuleCard(QStringLiteral("C 盘清理"),
                                     QStringLiteral("占用分析、决策清单和隔离区；扫描只在你打开时进行。"),
                                     QStringLiteral("清理"), QColor(QStringLiteral("#63C98B")), content);
    cleanCard->setStatus(QStringLiteral("可用"));
    wireCard(cleanCard, QStringLiteral("clean"));
    connect(cleanCard, &ModuleCard::activated, this, [this] { emit moduleRequested(QStringLiteral("clean")); });
    cards->addWidget(cleanCard, 0, 1);

    auto* clipCard = new ModuleCard(QStringLiteral("剪贴板"),
                                    QStringLiteral("文本、图片与收藏；默认常驻监听，可切仅工作台。"),
                                    QStringLiteral("内容"), QColor(QStringLiteral("#7FB4E8")), content);
    clipCard->setStatus(QStringLiteral("可用"));
    wireCard(clipCard, QStringLiteral("clipboard"));
    connect(clipCard, &ModuleCard::activated, this, [this] { emit moduleRequested(QStringLiteral("clipboard")); });
    cards->addWidget(clipCard, 0, 2);

    auto* projectorCard = new ModuleCard(QStringLiteral("投屏器"),
                                         QStringLiteral("USB / 无线投屏，声音可选电脑、手机或同时；首次使用有手机设置引导。"),
                                         QStringLiteral("投屏"), QColor(QStringLiteral("#7FB4E8")), content);
    projectorCard->setStatus(QStringLiteral("USB/无线"));
    wireCard(projectorCard, QStringLiteral("projector"));
    connect(projectorCard, &ModuleCard::activated, this, [this] { emit moduleRequested(QStringLiteral("projector")); });
    cards->addWidget(projectorCard, 1, 0);

    auto* cursorCard = new ModuleCard(QStringLiteral("奶娃鼠标"),
                                      QStringLiteral("17 个光标状态，一键安装或还原；只改当前用户，随时能还原。"),
                                      QStringLiteral("个性化"), QColor(QStringLiteral("#C9A7F5")), content);
    cursorCard->setStatus(QStringLiteral("可用"));
    wireCard(cursorCard, QStringLiteral("cursor"));
    connect(cursorCard, &ModuleCard::activated, this, [this] { emit moduleRequested(QStringLiteral("cursor")); });
    cards->addWidget(cursorCard, 1, 1);

    auto* networkCard = new ModuleCard(QStringLiteral("连接校园网"),
                                       QStringLiteral("切校园 WiFi、探测外网并登录；账号只交给学校门户，不记录密码。"),
                                       QStringLiteral("校园网"), theme::palette().accent, content);
    networkCard->setStatus(QStringLiteral("登录"));
    wireCard(networkCard, QStringLiteral("network"));
    connect(networkCard, &ModuleCard::activated, this, [this] { emit moduleRequested(QStringLiteral("network")); });
    // 设置入口常驻侧边栏与托盘，总览不再放设置卡；七张功能卡按三列排，最后一行只放转换。
    cards->addWidget(networkCard, 1, 2);

    auto* converterCard = new ModuleCard(QStringLiteral("文件转换"),
                                         QStringLiteral("拖入图片就能转格式、缩放、去元数据；输出在原文件旁边，重名自动加 (1)，不覆盖原文件。"),
                                         QStringLiteral("文件"), QColor(QStringLiteral("#63C98B")), content);
    converterCard->setStatus(QStringLiteral("图片可用"));
    wireCard(converterCard, QStringLiteral("converter"));
    connect(converterCard, &ModuleCard::activated, this, [this] { emit moduleRequested(QStringLiteral("converter")); });
    cards->addWidget(converterCard, 2, 0);
    layout->addLayout(cards);

    auto* footer = new QHBoxLayout;
    footer->addWidget(makeLabel(QStringLiteral("最近一次加速"), QStringLiteral("Tiny"), content));
    m_lastBoost = makeLabel(QStringLiteral("还没有加速记录"), QStringLiteral("Faint"), content);
    footer->addWidget(m_lastBoost);
    footer->addStretch();
    footer->addWidget(makeLabel(QStringLiteral("作者：书写晴天"), QStringLiteral("Tiny"), content));
    layout->addLayout(footer);
    layout->addStretch();

    scroll->setWidget(content);
    reload();
}

void OverviewPage::reload() {
    refreshPins();
    const QString name = m_config->getString(QStringLiteral("workbench.user_name"), QStringLiteral("书写晴天")).trimmed();
    m_userName->setText(name.isEmpty() ? QStringLiteral("书写晴天") : name);
    refreshDisk();
    m_versionValue->setText(QStringLiteral("v%1").arg(QString::fromLatin1(app::VERSION)));
    const QString latest = m_config->getString(QStringLiteral("update.latest_tag"));
    m_versionHint->setText(latest.isEmpty() ? QStringLiteral("检查更新")
                                            : QStringLiteral("最新 %1").arg(latest));

    const MemInfo info = readMemInfo();
    if (!info.valid) {
        m_heroPercent->setText(QStringLiteral("—"));
        m_heroDetail->setText(QStringLiteral("读取失败"));
        return;
    }

    const quint64 used = info.totalBytes > info.availBytes ? info.totalBytes - info.availBytes : 0;
    m_heroPercent->setText(QStringLiteral("%1%").arg(info.percent));
    m_heroDetail->setText(QStringLiteral("%1 / %2").arg(formatBytes(used), formatBytes(info.totalBytes)));
    m_memValue->setText(formatBytes(info.availBytes));
    m_memHint->setText(QStringLiteral("可用 · 点开加速球"));
}

void OverviewPage::setMemorySample(int percent, quint64 usedMB, quint64 totalMB,
                                   const QVector<int>& history) {
    m_heroPercent->setText(QStringLiteral("%1%").arg(percent));
    m_heroDetail->setText(QStringLiteral("%1 / %2")
                              .arg(formatBytes(usedMB * 1024ULL * 1024ULL),
                                   formatBytes(totalMB * 1024ULL * 1024ULL)));
    const quint64 avail = totalMB > usedMB ? totalMB - usedMB : 0;
    m_memValue->setText(formatBytes(avail * 1024ULL * 1024ULL));
    m_memHint->setText(QStringLiteral("可用 · 点开加速球"));
    if (m_spark != nullptr) m_spark->setValues(history);
}

void OverviewPage::refreshDisk() {
    const storage_scan::VolumeInfo volume = storage_scan::volumeInfo(QStringLiteral("C:/"));
    if (!volume.valid) {
        m_diskValue->setText(QStringLiteral("—"));
        m_diskHint->setText(QStringLiteral("读取失败"));
        return;
    }
    m_diskValue->setText(QStringLiteral("%1%").arg(volume.usedPercent));
    m_diskHint->setText(QStringLiteral("已用 %1 / %2")
                            .arg(storage_scan::humanSize(volume.used), storage_scan::humanSize(volume.total)));
}

void OverviewPage::setClipboardSummary(int today, int total, qint64 bytes) {
    m_clipValue->setText(QStringLiteral("今日 %1 条").arg(today));
    m_clipHint->setText(QStringLiteral("共 %1 条 / %2")
                            .arg(total)
                            .arg(storage_scan::humanSize(bytes)));
}

void OverviewPage::setBoostSummary(const QString& text) {
    m_lastBoost->setText(text);
}

void OverviewPage::refreshPins() {
    const QStringList pinned = m_config->getString(QStringLiteral("workbench.pinned"))
                                   .split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (auto it = m_cards.begin(); it != m_cards.end(); ++it) {
        it.value()->setPinned(pinned.contains(it.key()));
    }
}

void OverviewPage::togglePin(const QString& id, bool pinned) {
    QStringList current = m_config->getString(QStringLiteral("workbench.pinned"))
                              .split(QLatin1Char(','), Qt::SkipEmptyParts);
    current.removeAll(id);
    if (pinned) {
        // 按用户放置顺序追加；不再用预设顺序覆盖。
        current << id;
    }
    m_config->set(QStringLiteral("workbench.pinned"), current.join(QLatin1Char(',')));
    m_config->save();
    refreshPins();
    emit pinsChanged();
}

void OverviewPage::editUserName() {
    bool ok = false;
    const QString current = m_config->getString(QStringLiteral("workbench.user_name"), QStringLiteral("书写晴天"));
    const QString name = QInputDialog::getText(this, QStringLiteral("修改称呼"),
                                               QStringLiteral("工作台里怎么称呼你？"),
                                               QLineEdit::Normal, current, &ok).trimmed();
    if (!ok || name.isEmpty()) {
        return;
    }
    m_config->set(QStringLiteral("workbench.user_name"), name);
    m_config->save();
    reload();
}
