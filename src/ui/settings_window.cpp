// 备忘：设置窗口按页分，每页几张卡片；控件建好就登记进 m_widgets，reload 时统一回填。
// 提醒（Qt）：改控件值会触发信号，回填时必须 QSignalBlocker，不然一打开窗口就把配置全写一遍。
#include "ui/settings_window.h"

#include "core/autostart.h"
#include "core/config.h"
#include "core/paths.h"
#include "core/version.h"
#include "services/deep_client.h"
#include "ui/brand.h"
#include "ui/theme.h"
#include "services/updater.h"
#include "ui/update_dialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFrame>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent>

#include <QJsonObject>

namespace {

QString L(const char* s) { return QString::fromUtf8(s); }

const char* const kRepoUrl = "https://gitee.com/sxqtsxqt/accelerating-ball";
const char* const kReleasesUrl = "https://gitee.com/sxqtsxqt/accelerating-ball/releases";

}  // namespace

SettingsWindow::SettingsWindow(Config* config, QWidget* parent) : QWidget(parent), m_config(config) {
    setObjectName(QStringLiteral("SettingsRoot"));
    setStyleSheet(theme::style(QStringLiteral("QWidget#SettingsRoot { background: {bg}; }")));
    setWindowTitle(L("设置"));
    setWindowIcon(brand::ballIcon());
    resize(880, 640);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    // ---- 顶部标题
    auto* head = new QWidget(this);
    auto* headLay = new QVBoxLayout(head);
    headLay->setContentsMargins(theme::PAGE_MARGIN, theme::PAGE_MARGIN_TOP, theme::PAGE_MARGIN, 8);
    headLay->setSpacing(2);
    auto* title = new QLabel(app::BRAND_NAME + L(" · 设置"), head);
    title->setStyleSheet(theme::titleStyle());
    headLay->addWidget(title);
    auto* sub = new QLabel(L("改完立即生效，不需要点保存。所有设置只存在本机。"), head);
    sub->setStyleSheet(theme::subtitleStyle());
    headLay->addWidget(sub);
    outer->addWidget(head);

    // ---- 左侧分类 + 右侧页面
    auto* body = new QHBoxLayout();
    body->setContentsMargins(theme::PAGE_MARGIN, 4, theme::PAGE_MARGIN, 8);
    body->setSpacing(12);
    outer->addLayout(body, 1);

    auto* left = new QVBoxLayout();
    left->setSpacing(6);

    m_nav = new QListWidget(this);
    m_nav->setFixedWidth(168);
    m_nav->setStyleSheet(theme::navStyle());
    m_nav->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    left->addWidget(m_nav);
    left->addStretch(1);

    m_btnAdvanced = new QPushButton(L("显示高级设置"), this);
    m_btnAdvanced->setCheckable(true);
    m_btnAdvanced->setFlat(true);
    m_btnAdvanced->setStyleSheet(theme::style(
        QStringLiteral("color: {faint}; font-size: 11px; text-align: left; border: none;")));
    left->addWidget(m_btnAdvanced);

    auto* leftWrap = new QWidget(this);
    leftWrap->setLayout(left);
    body->addWidget(leftWrap);

    m_stack = new QStackedWidget(this);
    body->addWidget(m_stack, 1);

    // ---- 建页（顺序与 Python 版一致）
    m_snapBox = groupSnap();
    addPage(L("球体与贴边"), {groupBall(), m_snapBox});
    addPage(L("加速"), {groupBoost()});
    addPage(L("剪贴板"), {groupClip()});
    addPage(L("存储与清理"), {groupClean()});
    addPage(L("数据位置"), {groupData()});
    addPage(L("启动"), {groupStartup()});
    addPage(L("关于作者"), {groupAuthor(), groupUpdate()});

    // 高级页：先建好，默认不进导航
    m_advancedPage = makePage({groupAdvanced()});

    connect(m_nav, &QListWidget::currentRowChanged, this, &SettingsWindow::onPageChanged);
    connect(m_btnAdvanced, &QPushButton::toggled, this, &SettingsWindow::toggleAdvanced);
    m_nav->setCurrentRow(0);

    // ---- 底部：状态 + 按钮
    auto* sep = new QFrame(this);
    sep->setFixedHeight(1);
    sep->setStyleSheet(theme::separatorStyle());
    outer->addWidget(sep);

    auto* bottom = new QHBoxLayout();
    bottom->setContentsMargins(theme::PAGE_MARGIN, 6, theme::PAGE_MARGIN, 8);
    m_status = new QLabel(QString(), this);
    m_status->setStyleSheet(theme::style(QStringLiteral("color: {success}; font-size: 12px;")));
    bottom->addWidget(m_status, 1);

    auto* btnReset = new QPushButton(L("恢复默认设置"), this);
    btnReset->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    connect(btnReset, &QPushButton::clicked, this, [this] {
        m_config->set(QStringLiteral("ball.size"), 88);
        m_config->set(QStringLiteral("ball.show_percent"), true);
        m_config->set(QStringLiteral("ball.skin"), QStringLiteral("default"));
        m_config->set(QStringLiteral("skin.bubble"), true);
        m_config->set(QStringLiteral("skin.sound"), true);
        m_config->set(QStringLiteral("skin.volume"), 70);
        m_config->set(QStringLiteral("ui.reduce_motion"), false);
        m_config->set(QStringLiteral("snap.enabled"), true);
        m_config->set(QStringLiteral("snap.threshold"), 20);
        m_config->set(QStringLiteral("snap.collapse_delay_ms"), 1000);
        m_config->set(QStringLiteral("boost.min_interval_ms"), 800);
        m_config->set(QStringLiteral("boost.deep_strength"), QStringLiteral("standard"));
        m_config->set(QStringLiteral("mem.alert_enabled"), true);
        m_config->set(QStringLiteral("mem.alert_percent"), 85);
        m_config->set(QStringLiteral("disk.warn_percent"), 10);
        m_config->set(QStringLiteral("disk.notify"), true);
        m_config->set(QStringLiteral("clip.enabled"), true);
        m_config->set(QStringLiteral("clip.max_items"), 500);
        m_config->set(QStringLiteral("clip.mark_sensitive"), true);
        m_config->set(QStringLiteral("clip.capture_images"), true);
        m_config->set(QStringLiteral("clip.capture_files"), true);
        m_config->set(QStringLiteral("notice.auto_show"), true);
        m_config->set(QStringLiteral("update.auto_check"), true);
        m_config->set(QStringLiteral("ui.reduce_motion"), false);
        m_config->set(QStringLiteral("quiet.fullscreen"), true);
        m_config->set(QStringLiteral("log.level"), QStringLiteral("INFO"));
        reloadFromConfig();
        flashStatus(L("已恢复默认设置"));
    });
    bottom->addWidget(btnReset);

    auto* btnClose = new QPushButton(L("关闭"), this);
    btnClose->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    btnClose->setStyleSheet(QStringLiteral("font-weight: 600;"));
    connect(btnClose, &QPushButton::clicked, this, [this] { hide(); });
    bottom->addWidget(btnClose);
    outer->addLayout(bottom);

    auto* foot = new QLabel(app::APP_NAME + L(" v") + QString::fromLatin1(app::VERSION) + L(" ｜ ")
                                + app::COPYRIGHT,
                            this);
    foot->setStyleSheet(theme::footerStyle());
    foot->setContentsMargins(theme::PAGE_MARGIN, 0, theme::PAGE_MARGIN, 8);
    outer->addWidget(foot);

    m_statusTimer = new QTimer(this);
    m_statusTimer->setSingleShot(true);
    m_statusTimer->setInterval(1600);
    connect(m_statusTimer, &QTimer::timeout, this, [this] {
        if (m_status != nullptr) {
            m_status->clear();
        }
    });

    m_loading = false;
    reloadFromConfig();
    applySkinVisibility();
    refreshStartupState();
    refreshServiceState();
}

// ---------------------------------------------------------------- 页面骨架
QWidget* SettingsWindow::makePage(const QList<QWidget*>& groups) {
    auto* page = new QWidget();
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(0, 0, 0, 16);
    lay->setSpacing(theme::SECTION_GAP);
    for (QWidget* g : groups) {
        lay->addWidget(g);
    }
    lay->addStretch(1);
    lay->setSizeConstraint(QLayout::SetMinimumSize);

    auto* scroll = new QScrollArea();
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(page);
    return scroll;
}

void SettingsWindow::addPage(const QString& name, const QList<QWidget*>& groups) {
    m_stack->addWidget(makePage(groups));
    m_nav->addItem(name);
    fitNavHeight();
}

void SettingsWindow::fitNavHeight() {
    const int rows = qMax(1, m_nav->count());
    int rowH = m_nav->sizeHintForRow(0);
    if (rowH <= 0) {
        rowH = 40;
    }
    m_nav->setFixedHeight(rows * (rowH + 2) + 16);
}

void SettingsWindow::onPageChanged(int row) {
    if (row >= 0 && row < m_stack->count()) {
        m_stack->setCurrentIndex(row);
    }
}

void SettingsWindow::toggleAdvanced(bool shown) {
    if (shown) {
        m_stack->addWidget(m_advancedPage);
        m_nav->addItem(L("高级"));
        fitNavHeight();
        m_btnAdvanced->setText(L("隐藏高级设置"));
        m_nav->setCurrentRow(m_nav->count() - 1);
    } else {
        m_nav->setCurrentRow(0);
        for (int row = 0; row < m_nav->count(); ++row) {
            if (m_nav->item(row)->text() == L("高级")) {
                delete m_nav->takeItem(row);
                break;
            }
        }
        m_stack->removeWidget(m_advancedPage);
        fitNavHeight();
        m_btnAdvanced->setText(L("显示高级设置"));
    }
}

void SettingsWindow::showAdvancedPage() {
    if (!m_btnAdvanced->isChecked()) {
        m_btnAdvanced->setChecked(true);
    }
    showPage(L("高级"));
}

void SettingsWindow::showPage(const QString& name) {
    for (int row = 0; row < m_nav->count(); ++row) {
        if (m_nav->item(row)->text() == name) {
            m_nav->setCurrentRow(row);
            return;
        }
    }
}

// ---------------------------------------------------------------- 控件构造
QFrame* SettingsWindow::makeGroup(const QString& title, QGridLayout** grid) {
    auto* card = new QFrame(this);
    card->setObjectName(QStringLiteral("Card"));
    card->setStyleSheet(theme::cardStyle());
    auto* lay = new QVBoxLayout(card);
    lay->setContentsMargins(14, 10, 14, 10);
    lay->setSpacing(theme::CARD_SPACING);

    auto* head = new QLabel(title, card);
    head->setStyleSheet(theme::sectionStyle());
    lay->addWidget(head);

    auto* g = new QGridLayout();
    g->setColumnStretch(1, 1);
    g->setHorizontalSpacing(10);
    g->setVerticalSpacing(4);
    lay->addLayout(g);
    *grid = g;
    return card;
}

QLabel* SettingsWindow::makeTip(const QString& text, QGridLayout* grid, int row) {
    auto* tip = new QLabel(text);
    tip->setWordWrap(true);
    tip->setStyleSheet(theme::tipStyle());
    grid->addWidget(tip, row, 0, 1, 2);
    return tip;
}

QSpinBox* SettingsWindow::addInt(QGridLayout* grid, int row, const QString& label, const QString& key,
                                 const QString& suffix) {
    int lo = 0;
    int hi = 100;
    m_config->intRange(key, &lo, &hi);

    auto* line = new QHBoxLayout();
    auto* slider = new QSlider(Qt::Horizontal);
    slider->setRange(lo, hi);
    auto* spin = new QSpinBox();
    spin->setRange(lo, hi);
    QObject::connect(slider, &QSlider::valueChanged, spin, &QSpinBox::setValue);
    QObject::connect(spin, &QSpinBox::valueChanged, slider, &QSlider::setValue);
    QObject::connect(spin, &QSpinBox::valueChanged, this,
                     [this, key](int value) { setValue(key, value); });
    line->addWidget(slider, 1);
    line->addWidget(spin);
    if (!suffix.isEmpty()) {
        line->addWidget(new QLabel(suffix));
    }

    auto* wrap = new QWidget();
    wrap->setLayout(line);
    auto* labelWidget = new QLabel(label);
    grid->addWidget(labelWidget, row, 0);
    grid->addWidget(wrap, row, 1);

    m_widgets.insert(key, spin);
    m_sliders.insert(key, slider);
    m_rows[key].append(labelWidget);
    m_rows[key].append(wrap);
    return spin;
}

QCheckBox* SettingsWindow::addBool(QGridLayout* grid, int row, const QString& label, const QString& key,
                                   bool readonly, const QString& note) {
    auto* box = new QCheckBox(label);
    box->setStyleSheet(theme::readonlyCheckStyle());
    if (readonly) {
        box->setEnabled(false);
        box->setChecked(true);
        box->setToolTip(note.isEmpty() ? L("安全底线，不可关闭") : note);
        box->setStyleSheet(theme::readonlyCheckStyle());
    } else {
        QObject::connect(box, &QCheckBox::toggled, this,
                         [this, key](bool checked) { setValue(key, checked); });
    }
    grid->addWidget(box, row, 0, 1, 2);
    m_widgets.insert(key, box);
    m_rows[key].append(box);
    if (!note.isEmpty()) {
        m_rows[key].append(makeTip(note, grid, row + 1));
    }
    return box;
}

QComboBox* SettingsWindow::addChoice(QGridLayout* grid, int row, const QString& label, const QString& key,
                                     const QList<QPair<QString, QString>>& choices) {
    auto* combo = new QComboBox();
    for (const auto& pair : choices) {
        combo->addItem(pair.first, pair.second);
    }
    QObject::connect(combo, &QComboBox::currentIndexChanged, this,
                     [this, key, combo](int) { setValue(key, combo->currentData()); });
    auto* labelWidget = new QLabel(label);
    grid->addWidget(labelWidget, row, 0);
    grid->addWidget(combo, row, 1);
    m_widgets.insert(key, combo);
    m_rows[key].append(labelWidget);
    m_rows[key].append(combo);
    return combo;
}

QLineEdit* SettingsWindow::addPathRow(QGridLayout* grid, int row, const QString& label, const QString& key) {
    auto* line = new QHBoxLayout();
    auto* edit = new QLineEdit();
    auto* btn = new QPushButton(L("选择…"));
    btn->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    line->addWidget(edit, 1);
    line->addWidget(btn);
    auto* wrap = new QWidget();
    wrap->setLayout(line);

    QObject::connect(btn, &QPushButton::clicked, this, [this, key, edit] {
        const QString picked = QFileDialog::getExistingDirectory(this, L("选择目录"), edit->text());
        if (!picked.isEmpty()) {
            edit->setText(picked);
            setValue(key, picked);
        }
    });
    QObject::connect(edit, &QLineEdit::editingFinished, this,
                     [this, key, edit] { setValue(key, edit->text().trimmed()); });

    auto* labelWidget = new QLabel(label);
    grid->addWidget(labelWidget, row, 0);
    grid->addWidget(wrap, row, 1);
    m_widgets.insert(key, edit);
    m_rows[key].append(labelWidget);
    m_rows[key].append(wrap);
    return edit;
}

// ---------------------------------------------------------------- 各页
QFrame* SettingsWindow::groupBall() {
    QGridLayout* grid = nullptr;
    auto* box = makeGroup(L("球体"), &grid);

    auto* line = new QHBoxLayout();
    auto* slider = new QSlider(Qt::Horizontal);
    auto* spin = new QSpinBox();
    int lo = 64;
    int hi = 160;
    m_config->intRange(QStringLiteral("ball.size"), &lo, &hi);
    slider->setRange(lo, hi);
    spin->setRange(lo, hi);
    QObject::connect(slider, &QSlider::valueChanged, spin, &QSpinBox::setValue);
    QObject::connect(spin, &QSpinBox::valueChanged, slider, &QSlider::setValue);
    QObject::connect(spin, &QSpinBox::valueChanged, this,
                     [this](int value) { setValue(QStringLiteral("ball.size"), value); });
    line->addWidget(slider, 1);
    line->addWidget(spin);
    line->addWidget(new QLabel(L("px")));
    auto* wrap = new QWidget();
    wrap->setLayout(line);
    m_sizeLabel = new QLabel(L("球体直径"));
    grid->addWidget(m_sizeLabel, 0, 0);
    grid->addWidget(wrap, 0, 1);
    m_widgets.insert(QStringLiteral("ball.size"), spin);
    m_sliders.insert(QStringLiteral("ball.size"), slider);
    m_rows[QStringLiteral("ball.size")].append(m_sizeLabel);
    m_rows[QStringLiteral("ball.size")].append(wrap);

    addBool(grid, 1, L("球心显示内存占用百分比"), QStringLiteral("ball.show_percent"), false,
            L("奶娃皮肤不显示球心文字，这一项只对原版球生效。"));
    addBool(grid, 3, L("全屏时自动隐藏球并保持安静"), QStringLiteral("quiet.fullscreen"), false,
            L("看电影、全屏游戏或演示时，浮球会自己藏起来，也不弹「释放了多少」的气泡；退出全屏后自动回来。"));
    addBool(grid, 5, L("球与条形切换时播放形变动画"), QStringLiteral("ball.morph"), false,
            L("拖到屏幕边缘收成条形、鼠标移上去展开成球时会有约 0.16 秒的形变动画；远程桌面或老机器可以关掉。"));

    auto* skin = addChoice(grid, 8, L("皮肤"), QStringLiteral("ball.skin"),
                           {{L("原版"), QStringLiteral("default")}, {L("奶娃"), QStringLiteral("naiva")}});
    QObject::connect(skin, &QComboBox::currentIndexChanged, this, [this](int) {
        updateSizeLabel();
        applySkinVisibility();
    });

    addBool(grid, 9, L("奶娃皮肤：悬浮时显示内存气泡"), QStringLiteral("skin.bubble"), false,
            L("奶娃皮肤专用。也可以在桌面上右键奶娃 → 动画 → 设置 里改。"));
    addBool(grid, 11, L("奶娃皮肤：动画带声音"), QStringLiteral("skin.sound"), false,
            L("动画原声开关；关掉后动画照放，只是没声音。"));
    addInt(grid, 13, L("奶娃皮肤：音量"), QStringLiteral("skin.volume"), L("%"));
    addBool(grid, 15, L("减少界面动效"), QStringLiteral("ui.reduce_motion"), false,
            L("关掉后气泡不做淡入、加速完成也不放扩散圈；想更安静、更省电时可以勾上。"));

    auto* chartRow = new QHBoxLayout();
    auto* btnChart = new QPushButton(L("查看内存占用曲线"));
    btnChart->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    btnChart->setEnabled(false);
    btnChart->setToolTip(L("提醒：Qt 版还没接采样历史（阶段 J 之后补）"));
    chartRow->addWidget(btnChart);
    chartRow->addStretch(1);
    auto* chartWrap = new QWidget();
    chartWrap->setLayout(chartRow);
    grid->addWidget(chartWrap, 7, 0, 1, 2);
    return box;
}

QFrame* SettingsWindow::groupSnap() {
    QGridLayout* grid = nullptr;
    auto* box = makeGroup(L("贴边"), &grid);
    addBool(grid, 0, L("启用贴边变条（拖到屏幕边缘自动收成短条）"), QStringLiteral("snap.enabled"));
    addInt(grid, 1, L("吸附判定距离"), QStringLiteral("snap.threshold"), L("px"));
    addInt(grid, 2, L("鼠标移开后收回延迟"), QStringLiteral("snap.collapse_delay_ms"), L("ms"));
    return box;
}

QFrame* SettingsWindow::groupBoost() {
    QGridLayout* grid = nullptr;
    auto* box = makeGroup(L("加速"), &grid);
    addInt(grid, 0, L("两次加速的最小间隔"), QStringLiteral("boost.min_interval_ms"), L("ms"));
    addChoice(grid, 1, L("深度加速力度"), QStringLiteral("boost.deep_strength"),
              {{L("温和（不碰工作集，最稳）"), QStringLiteral("gentle")},
               {L("标准（清工作集，推荐）"), QStringLiteral("standard")},
               {L("彻底（再清待机缓存，后台应用会卡一会儿）"), QStringLiteral("full")}});

    makeTip(L("启用后，双击加速球由系统服务清理内存：力度「标准」清各进程工作集 + 刷已修改页；"
              "「温和」只清已修改页和低优先级缓存；「彻底」再清待机缓存，所有文件缓存都会丢、后台应用会卡一会儿。"
              "服务随开机自启、不需要每次提权；不可用时自动降级为普通加速（只修剪没有窗口的后台进程）。"),
            grid, 2);

    m_serviceStatus = new QLabel(L("深度加速服务：正在检查…"));
    m_serviceStatus->setWordWrap(true);
    m_serviceStatus->setStyleSheet(theme::style(QStringLiteral("font-size: 12px; color: {muted};")));
    grid->addWidget(m_serviceStatus, 3, 0, 1, 2);

    auto* btnRow = new QHBoxLayout();
    m_btnServiceInstall = new QPushButton(L("启用深度加速（管理员一次）"));
    m_btnServiceInstall->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_btnServiceInstall->setEnabled(false);
    m_btnServiceInstall->setToolTip(L("会弹一次 UAC；服务装好后随开机自启，以后不用再提权"));
    m_btnServiceRemove = new QPushButton(L("移除深度加速服务"));
    m_btnServiceRemove->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_btnServiceRemove->setEnabled(false);
    connect(m_btnServiceInstall, &QPushButton::clicked, this, [this] { runServiceAction(QStringLiteral("install")); });
    connect(m_btnServiceRemove, &QPushButton::clicked, this, [this] { runServiceAction(QStringLiteral("uninstall")); });
    btnRow->addWidget(m_btnServiceInstall);
    btnRow->addWidget(m_btnServiceRemove);
    btnRow->addStretch(1);
    grid->addLayout(btnRow, 4, 0, 1, 2);

    addBool(grid, 5, L("内存占用偏高时提醒我"), QStringLiteral("mem.alert_enabled"), false,
            L("占用连续 3 次采样都高于阈值才提醒一次；提醒后 30 分钟内不重复，绝不自作主张帮你加速。"));
    addInt(grid, 7, L("提醒阈值（占用高于此值）"), QStringLiteral("mem.alert_percent"), L("%"));
    return box;
}

QFrame* SettingsWindow::groupClip() {
    QGridLayout* grid = nullptr;
    auto* box = makeGroup(L("剪贴板历史"), &grid);
    addBool(grid, 0, L("启用剪贴板监听"), QStringLiteral("clip.enabled"));
    addInt(grid, 1, L("历史条数上限"), QStringLiteral("clip.max_items"), L("条"));
    addBool(grid, 2, L("对敏感内容做标记与遮罩"), QStringLiteral("clip.mark_sensitive"), false,
            L("身份证、手机号、16～19 位卡号、密码密钥会被遮罩；关闭后列表将直接显示明文，请谨慎。"));
    addBool(grid, 4, L("也记录复制的图片"), QStringLiteral("clip.capture_images"), false,
            L("图片存在本地剪贴板目录里（含缩略图），会占用一点磁盘；不联网、不上传。"));
    addBool(grid, 6, L("也记录复制的文件 / 文件夹"), QStringLiteral("clip.capture_files"), false,
            L("只记路径，不复制文件本体；收藏项不会被自动淘汰。"));
    makeTip(L("数据库位置：") + paths::clipboardDir() + L("/剪贴板.db（本地明文，可随时清空）"), grid, 8);
    makeTip(L("提醒：Qt 版的剪贴板监听还没接（阶段 G2），现在这里的开关只是先记住设置。"), grid, 9);
    return box;
}

QFrame* SettingsWindow::groupClean() {
    QGridLayout* grid = nullptr;
    auto* box = makeGroup(L("存储与清理"), &grid);
    addPathRow(grid, 0, L("隔离区位置（留空用默认）"), QStringLiteral("clean.quarantine_dir"));
    addBool(grid, 1, L("删除前二次确认（固定开启，不可关闭）"),
            QStringLiteral("clean.confirm_before_delete"), true,
            L("安全底线：本程序不允许关掉删除确认，设置里也只能看不能改"));
    makeTip(L("清理默认移入回收站（可还原）；程序目录里的内容只进隔离区；"
              "只有 %TEMP% 白名单内的临时文件才会被永久删除。"),
            grid, 5);
    makeTip(L("提醒：Qt 版的清理窗口还没接（阶段 G1），这里的隔离区设置先记着。"), grid, 6);
    return box;
}

QFrame* SettingsWindow::groupData() {
    QGridLayout* grid = nullptr;
    auto* box = makeGroup(L("数据位置（都在本机，不联网）"), &grid);

    auto* mode = new QLabel(L("来源：程序目录（Qt 版当前只支持这一种）"));
    mode->setStyleSheet(theme::style(QStringLiteral("font-size: 12px;")));
    grid->addWidget(mode, 0, 0, 1, 2);

    auto* active = new QLabel(L("本次运行正在用：") + paths::dataRoot());
    active->setWordWrap(true);
    active->setTextInteractionFlags(Qt::TextSelectableByMouse);
    active->setStyleSheet(theme::style(QStringLiteral("font-size: 12px;")));
    grid->addWidget(active, 1, 0, 1, 2);

    auto* row = new QHBoxLayout();
    m_dataNext = new QLineEdit();
    m_dataNext->setReadOnly(true);
    m_dataNext->setToolTip(L("改数据位置要重启程序才生效；Qt 版暂不支持搬目录"));
    row->addWidget(m_dataNext, 1);
    auto* btnChange = new QPushButton(L("更改位置…"));
    btnChange->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    btnChange->setEnabled(false);
    auto* btnResetPos = new QPushButton(L("恢复默认位置"));
    btnResetPos->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    btnResetPos->setEnabled(false);
    row->addWidget(btnChange);
    row->addWidget(btnResetPos);
    auto* wrap = new QWidget();
    wrap->setLayout(row);
    grid->addWidget(new QLabel(L("下次启动将使用")), 2, 0);
    grid->addWidget(wrap, 2, 1);

    auto* btns = new QHBoxLayout();
    auto* btnOpen = new QPushButton(L("打开数据目录"));
    btnOpen->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    QObject::connect(btnOpen, &QPushButton::clicked, this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(paths::dataRoot()));
        flashStatus(L("已在资源管理器中打开数据目录"));
    });
    btns->addWidget(btnOpen);
    auto* btnDiag = new QPushButton(L("导出诊断包…"));
    btnDiag->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    btnDiag->setEnabled(false);
    btnDiag->setToolTip(L("提醒：诊断导出还没搬过来（阶段 J 之后补）"));
    btns->addWidget(btnDiag);
    btns->addStretch(1);
    grid->addLayout(btns, 3, 0, 1, 2);

    makeTip(L("本版数据默认放在软件自己的目录里（userdata\\ 下的 config / logs / clipboard / quarantine / cache），"
              "装到哪个盘就留在哪个盘，不会把 C 盘撑爆。"),
            grid, 4);

    int rowIndex = 5;
    const QList<QPair<QString, QString>> items = {
        {L("配置"), paths::configDir()},
        {L("日志"), paths::logsDir()},
        {L("剪贴板"), paths::clipboardDir()},
        {L("隔离区"), paths::quarantineDir()},
        {L("缓存"), paths::cacheDir()},
    };
    for (const auto& item : items) {
        auto* lbl = new QLabel(item.first + L("：") + item.second);
        lbl->setWordWrap(true);
        lbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        lbl->setStyleSheet(theme::style(QStringLiteral("font-size: 12px;")));
        grid->addWidget(lbl, rowIndex++, 0, 1, 2);
    }
    return box;
}

QFrame* SettingsWindow::groupStartup() {
    QGridLayout* grid = nullptr;
    auto* box = makeGroup(L("启动"), &grid);

    m_chkStartup = new QCheckBox(L("随 Windows 开机启动（默认关闭）"));
    grid->addWidget(m_chkStartup, 0, 0, 1, 2);
    m_widgets.insert(QStringLiteral("startup.auto_launch"), m_chkStartup);
    m_rows[QStringLiteral("startup.auto_launch")].append(m_chkStartup);
    QObject::connect(m_chkStartup, &QCheckBox::toggled, this, [this](bool checked) {
        const bool ok = autostart::setEnabled(checked);
        if (!ok) {
            const QSignalBlocker blocker(m_chkStartup);
            m_chkStartup->setChecked(autostart::isEnabled());
            flashStatus(L("写注册表失败，开机自启没改成"));
        } else {
            setValue(QStringLiteral("startup.auto_launch"), checked);
            flashStatus(checked ? L("已加入开机自启") : L("已取消开机自启"));
        }
        refreshStartupState();
    });

    m_startupNote = new QLabel(QString());
    m_startupNote->setWordWrap(true);
    m_startupNote->setStyleSheet(theme::tipStyle());
    grid->addWidget(m_startupNote, 1, 0, 1, 2);

    addBool(grid, 2, L("启动时显示使用公告"), QStringLiteral("notice.auto_show"));
    makeTip(L("公告讲的是怎么用和这一版有什么变化；勾掉就不自动弹了，"
              "以后可从「设置 → 关于作者」里手动打开。"),
            grid, 3);
    makeTip(L("开机自启是可选功能，默认关闭；关掉它不影响手动打开程序。"), grid, 4);
    addBool(grid, 5, L("启动时自动登录校园网"), QStringLiteral("campus.auto_login"), false,
            L("账号密码在「右键菜单 → 连接校园网」窗口里填写；没填账号密码时本项不会执行。"));
    addBool(grid, 7, L("每次开机后第一次打开时显示开机报告"), QStringLiteral("startup.report"), false,
            L("报告里有：本机已运行时长（近似值）、内存与 C 盘情况、启动项清单（只读）。默认关闭，不打扰。"));

    auto* row = new QHBoxLayout();
    auto* btn = new QPushButton(L("查看启动项与开机报告"));
    btn->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    btn->setEnabled(false);
    btn->setToolTip(L("提醒：开机报告还没搬过来"));
    row->addWidget(btn);
    row->addStretch(1);
    grid->addLayout(row, 9, 0, 1, 2);
    return box;
}

QFrame* SettingsWindow::groupAuthor() {
    QGridLayout* grid = nullptr;
    auto* box = makeGroup(L("关于作者"), &grid);

    auto* card = new QFrame();
    card->setObjectName(QStringLiteral("BrandCard"));
    card->setStyleSheet(theme::style(
        QStringLiteral("QFrame#BrandCard { background: {panel}; border: 1px solid {border}; border-radius: 12px; }")));
    auto* cardLay = new QHBoxLayout(card);
    cardLay->setContentsMargins(14, 12, 14, 12);
    cardLay->setSpacing(14);

    auto* icon = new QLabel();
    icon->setFixedSize(56, 56);
    icon->setPixmap(brand::ballPixmap(112).scaled(56, 56, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    cardLay->addWidget(icon, 0, Qt::AlignTop);

    auto* col = new QVBoxLayout();
    col->setSpacing(3);
    auto* name = new QLabel(app::APP_NAME);
    name->setStyleSheet(QStringLiteral("font-size: 17px; font-weight: 600;"));
    col->addWidget(name);
    auto* sub = new QLabel(L("v") + QString::fromLatin1(app::VERSION)
                           + L(" · 只在本机跑，不联网、不上传任何数据"));
    sub->setStyleSheet(theme::style(QStringLiteral("color: {muted}; font-size: 12px;")));
    col->addWidget(sub);

    auto* links = new QHBoxLayout();
    links->setSpacing(8);
    auto* btnRepo = new QPushButton(L("开源仓库"));
    btnRepo->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    QObject::connect(btnRepo, &QPushButton::clicked, this,
                     [] { QDesktopServices::openUrl(QUrl(QString::fromLatin1(kRepoUrl))); });
    auto* btnReleases = new QPushButton(L("发行版与更新日志"));
    btnReleases->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    QObject::connect(btnReleases, &QPushButton::clicked, this,
                     [] { QDesktopServices::openUrl(QUrl(QString::fromLatin1(kReleasesUrl))); });
    links->addWidget(btnRepo);
    links->addWidget(btnReleases);
    links->addStretch(1);
    col->addLayout(links);
    cardLay->addLayout(col, 1);
    grid->addWidget(card, 0, 0, 1, 2);

    const QList<QPair<QString, QString>> rows = {
        {L("作者 / 出品"), app::PUBLISHER},
        {L("版权"), app::COPYRIGHT},
        {L("软件"), app::APP_NAME + L(" v") + QString::fromLatin1(app::VERSION)},
        {L("问题反馈"), L("QQ 32477739433（有问题可以加我）")},
    };
    int rowIndex = 1;
    for (const auto& item : rows) {
        auto* key = new QLabel(item.first + L("："));
        key->setStyleSheet(theme::style(QStringLiteral("color: {muted}; font-size: 12px;")));
        auto* val = new QLabel(item.second);
        val->setWordWrap(true);
        val->setTextInteractionFlags(Qt::TextSelectableByMouse);
        val->setStyleSheet(QStringLiteral("font-size: 12px;"));
        grid->addWidget(key, rowIndex, 0);
        grid->addWidget(val, rowIndex, 1);
        ++rowIndex;
    }

    makeTip(L("你的数据只存在本机，位置见「数据位置」页；详细隐私说明见启动公告。"), grid, rowIndex++);

    auto* btns = new QHBoxLayout();
    auto* btnNotice = new QPushButton(L("查看使用公告"));
    btnNotice->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    btnNotice->setEnabled(false);
    btnNotice->setToolTip(L("提醒：公告窗口还没搬过来"));
    auto* btnManual = new QPushButton(L("查看说明书"));
    btnManual->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    btnManual->setEnabled(false);
    btnManual->setToolTip(L("提醒：说明书窗口还没搬过来"));
    auto* btnData = new QPushButton(L("打开数据目录"));
    btnData->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    QObject::connect(btnData, &QPushButton::clicked, this,
                     [] { QDesktopServices::openUrl(QUrl::fromLocalFile(paths::dataRoot())); });
    btns->addWidget(btnNotice);
    btns->addWidget(btnManual);
    btns->addWidget(btnData);
    btns->addStretch(1);
    grid->addLayout(btns, rowIndex, 0, 1, 2);
    return box;
}

QFrame* SettingsWindow::groupUpdate() {
    QGridLayout* grid = nullptr;
    auto* box = makeGroup(L("检测版本和更新"), &grid);

    auto* cur = new QLabel(L("当前版本：") + app::APP_NAME + L(" v") + QString::fromLatin1(app::VERSION));
    cur->setStyleSheet(QStringLiteral("font-size: 12px;"));
    grid->addWidget(cur, 0, 0, 1, 2);

    addBool(grid, 1, L("每次打开软件时自动检查更新"), QStringLiteral("update.auto_check"));
    makeTip(L("每次启动 20~30 秒后在后台安静检查一次（不打断你使用）；检查失败不会弹提示，只写日志。"
              "只读取 Gitee 上的版本号，「不上传任何本机数据」；关掉之后程序不发起任何网络请求。"),
            grid, 2);

    auto* row = new QHBoxLayout();
    m_btnCheckUpdate = new QPushButton(L("立即检查更新"));
    m_btnCheckUpdate->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_btnCheckUpdate->setToolTip(L("只读 Gitee 上的发行版信息，不上传任何本机数据。"));
    m_updateStatus = new QLabel(L("还没检查。"));
    m_updateStatus->setWordWrap(true);
    m_updateStatus->setStyleSheet(theme::style(QStringLiteral("color: {muted}; font-size: 12px;")));
    row->addWidget(m_btnCheckUpdate);
    row->addWidget(m_updateStatus, 1);
    grid->addLayout(row, 3, 0, 1, 2);
    connect(m_btnCheckUpdate, &QPushButton::clicked, this, &SettingsWindow::checkUpdatesNow);

    auto* row2 = new QHBoxLayout();
    m_btnSkipReset = new QPushButton(L("恢复被忽略的版本提醒"));
    m_btnSkipReset->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_skipStatus = new QLabel(L("还没有被忽略的版本"));
    m_skipStatus->setWordWrap(true);
    m_skipStatus->setStyleSheet(theme::style(QStringLiteral("color: {muted}; font-size: 12px;")));
    row2->addWidget(m_btnSkipReset);
    row2->addWidget(m_skipStatus, 1);
    grid->addLayout(row2, 4, 0, 1, 2);
    connect(m_btnSkipReset, &QPushButton::clicked, this, &SettingsWindow::resetSkippedVersion);
    refreshSkippedState();
    return box;
}

QFrame* SettingsWindow::groupAdvanced() {
    QGridLayout* grid = nullptr;
    auto* box = makeGroup(L("高级"), &grid);
    addChoice(grid, 0, L("日志级别"), QStringLiteral("log.level"),
              {{QStringLiteral("DEBUG"), QStringLiteral("DEBUG")},
               {QStringLiteral("INFO"), QStringLiteral("INFO")},
               {QStringLiteral("WARNING"), QStringLiteral("WARNING")},
               {QStringLiteral("ERROR"), QStringLiteral("ERROR")}});
    makeTip(L("日志级别改动在下次启动生效。DEBUG 会写很多内容，只在排查问题时用；平时保持 INFO 就好。"),
            grid, 1);
    addInt(grid, 3, L("磁盘预警阈值"), QStringLiteral("disk.warn_percent"), L("%"));
    makeTip(L("系统盘可用空间低于这个百分比时，球体外圈会变成橙色警示环（悬停看详情）。"), grid, 4);
    addBool(grid, 5, L("C 盘快满时每天提醒一次"), QStringLiteral("disk.notify"));
    return box;
}

// ---------------------------------------------------------------- 数据回填
void SettingsWindow::setValue(const QString& key, const QVariant& value) {
    if (m_loading) {
        return;
    }
    if (!m_config->set(key, value)) {
        return;
    }
    if (key == QLatin1String("ball.skin")) {
        updateSizeLabel();
        applySkinVisibility();
    }
    flashStatus(L("已保存（立即生效）"));
}

void SettingsWindow::reloadFromConfig() {
    m_loading = true;
    for (auto it = m_widgets.constBegin(); it != m_widgets.constEnd(); ++it) {
        const QString& key = it.key();
        QWidget* w = it.value();
        if (auto* spin = qobject_cast<QSpinBox*>(w)) {
            const QSignalBlocker blocker(spin);
            spin->setValue(m_config->getInt(key));
            if (QSlider* slider = m_sliders.value(key, nullptr)) {
                const QSignalBlocker sliderBlocker(slider);
                slider->setValue(spin->value());
            }
        } else if (auto* box = qobject_cast<QCheckBox*>(w)) {
            if (box->isEnabled()) {
                const QSignalBlocker blocker(box);
                box->setChecked(m_config->getBool(key));
            }
        } else if (auto* combo = qobject_cast<QComboBox*>(w)) {
            const QSignalBlocker blocker(combo);
            const QVariant value = m_config->get(key);
            const int index = combo->findData(value);
            if (index >= 0) {
                combo->setCurrentIndex(index);
            } else {
                const int textIndex = combo->findText(value.toString());
                if (textIndex >= 0) {
                    combo->setCurrentIndex(textIndex);
                }
            }
        } else if (auto* edit = qobject_cast<QLineEdit*>(w)) {
            const QSignalBlocker blocker(edit);
            edit->setText(m_config->getString(key));
        }
    }
    m_loading = false;

    if (m_dataNext != nullptr) {
        const QString dir = m_config->getString(QStringLiteral("data.dir"));
        m_dataNext->setText(dir.isEmpty() ? L("（默认：程序目录下的 userdata）") : dir);
    }
    updateSizeLabel();
    applySkinVisibility();
}

void SettingsWindow::updateSizeLabel() {
    if (m_sizeLabel == nullptr) {
        return;
    }
    const bool naiva = m_config->getString(QStringLiteral("ball.skin")) == QLatin1String("naiva");
    m_sizeLabel->setText(naiva ? L("奶娃大小") : L("球体直径"));
}

void SettingsWindow::applySkinVisibility() {
    const bool naiva = m_config->getString(QStringLiteral("ball.skin")) == QLatin1String("naiva");
    setRowVisible(QStringLiteral("skin.bubble"), naiva);
    setRowVisible(QStringLiteral("skin.sound"), naiva);
    setRowVisible(QStringLiteral("skin.volume"), naiva);
    setRowVisible(QStringLiteral("ball.show_percent"), !naiva);
    setRowVisible(QStringLiteral("ball.morph"), !naiva);
    if (m_snapBox != nullptr) {
        m_snapBox->setVisible(!naiva);
    }
}

void SettingsWindow::setRowVisible(const QString& key, bool visible) {
    for (QWidget* widget : m_rows.value(key)) {
        if (widget != nullptr) {
            widget->setVisible(visible);
        }
    }
}

void SettingsWindow::refreshStartupState() {
    if (m_startupNote == nullptr) {
        return;
    }
    const bool enabled = autostart::isEnabled();
    if (m_chkStartup != nullptr) {
        const QSignalBlocker blocker(m_chkStartup);
        m_chkStartup->setChecked(enabled);
    }
    m_startupNote->setText(enabled ? L("当前状态：已随系统启动（读的是注册表真值）")
                                   : L("当前状态：未开启（读的是注册表真值）"));
}

void SettingsWindow::flashStatus(const QString& text) {
    if (m_status == nullptr) {
        return;
    }
    m_status->setText(text);
    if (m_statusTimer != nullptr) {
        m_statusTimer->start();
    }
}

void SettingsWindow::refreshServiceState() {
    if (m_serviceStatus == nullptr) {
        return;
    }
    if (m_serviceWatcher != nullptr && m_serviceWatcher->isRunning()) {
        return;
    }
    if (m_serviceWatcher == nullptr) {
        m_serviceWatcher = new QFutureWatcher<QJsonObject>(this);
        connect(m_serviceWatcher, &QFutureWatcher<QJsonObject>::finished,
                this, &SettingsWindow::onServiceActionFinished);
    }
    m_serviceAction = QStringLiteral("refresh");
    m_serviceStatus->setText(L("深度加速服务：检查中…"));
    m_serviceStatus->setStyleSheet(theme::style(QStringLiteral("font-size: 12px; color: {muted};")));
    if (m_btnServiceInstall != nullptr) {
        m_btnServiceInstall->setEnabled(false);
    }
    if (m_btnServiceRemove != nullptr) {
        m_btnServiceRemove->setEnabled(false);
    }

    m_serviceWatcher->setFuture(QtConcurrent::run([] {
        const deep_client::ServiceDiagnosis diagnosis = deep_client::diagnose();
        QJsonObject result;
        result.insert(QStringLiteral("action"), QStringLiteral("refresh"));
        result.insert(QStringLiteral("installed"), diagnosis.installed);
        result.insert(QStringLiteral("running"), diagnosis.running);
        result.insert(QStringLiteral("healthy"), diagnosis.healthy);
        result.insert(QStringLiteral("needs_repair"), diagnosis.needsRepair);
        result.insert(QStringLiteral("path_ok"), diagnosis.pathOk);
        result.insert(QStringLiteral("state"), diagnosis.state);
        result.insert(QStringLiteral("state_text"), diagnosis.stateText);
        result.insert(QStringLiteral("image_path"), diagnosis.imagePath);
        result.insert(QStringLiteral("reason"), diagnosis.reason);
        return result;
    }));
}

void SettingsWindow::runServiceAction(const QString& action) {
    if (m_serviceStatus == nullptr) {
        return;
    }
    if (m_serviceWatcher == nullptr) {
        refreshServiceState();
        return;
    }
    if (m_serviceWatcher->isRunning()) {
        return;
    }
    m_serviceAction = action;
    m_serviceStatus->setText(action == QLatin1String("install")
                                 ? L("深度加速服务：正在请求管理员权限（最多等 1 分钟）…")
                                 : L("深度加速服务：正在移除（需要管理员权限）…"));
    m_serviceStatus->setStyleSheet(theme::style(QStringLiteral("font-size: 12px; color: {muted};")));
    if (m_btnServiceInstall != nullptr) {
        m_btnServiceInstall->setEnabled(false);
    }
    if (m_btnServiceRemove != nullptr) {
        m_btnServiceRemove->setEnabled(false);
    }

    m_serviceWatcher->setFuture(QtConcurrent::run([action] {
        QString message;
        const bool ok = action == QLatin1String("install") ? deep_client::installWithUac(&message)
                                                           : deep_client::uninstallWithUac(&message);
        QJsonObject result;
        result.insert(QStringLiteral("action"), action);
        result.insert(QStringLiteral("ok"), ok);
        result.insert(QStringLiteral("message"), message);
        return result;
    }));
}

void SettingsWindow::onServiceActionFinished() {
    if (m_serviceWatcher == nullptr) {
        return;
    }
    const QJsonObject result = m_serviceWatcher->result();
    if (result.value(QStringLiteral("action")).toString() != QLatin1String("refresh")) {
        const bool ok = result.value(QStringLiteral("ok")).toBool();
        const QString message = result.value(QStringLiteral("message")).toString();
        flashStatus(ok ? message : L("操作没有完成：") + message);
        QTimer::singleShot(200, this, [this] { refreshServiceState(); });
        return;
    }

    const bool installed = result.value(QStringLiteral("installed")).toBool();
    const bool running = result.value(QStringLiteral("running")).toBool();
    const bool healthy = result.value(QStringLiteral("healthy")).toBool();
    const bool pathOk = result.value(QStringLiteral("path_ok")).toBool();
    const QString stateText = result.value(QStringLiteral("state_text")).toString();
    const QString reason = result.value(QStringLiteral("reason")).toString();

    QString text;
    QString color = QStringLiteral("muted");
    if (!installed) {
        text = L("未安装。点「启用深度加速」会弹一次管理员授权，装好后随开机自启，以后不用再提权。");
    } else if (!pathOk) {
        text = L("已安装，但服务还指向旧位置（换过安装目录或旧版本残留）。点「启用深度加速」会重装。");
        color = QStringLiteral("warnText");
    } else if (!running) {
        text = L("已安装，但当前状态是「") + stateText + L("」。点「启用深度加速」会尝试启动/修复。");
        color = QStringLiteral("warnText");
    } else if (!healthy) {
        text = L("服务在运行，但管道没有响应（可能卡住了）。") + reason + L(" 建议移除后重新启用。");
        color = QStringLiteral("danger");
    } else {
        text = L("运行正常，管道可用。双击加速球就是深度加速（力度在下面选）。");
        color = QStringLiteral("success");
    }
    m_serviceStatus->setText(L("深度加速服务：") + text);
    m_serviceStatus->setStyleSheet(theme::style(QStringLiteral("font-size: 12px; color: {%1};").arg(color)));
    if (m_btnServiceInstall != nullptr) {
        m_btnServiceInstall->setEnabled(!healthy);
        m_btnServiceInstall->setText(healthy ? L("深度加速已启用") : L("启用深度加速（管理员一次）"));
    }
    if (m_btnServiceRemove != nullptr) {
        m_btnServiceRemove->setEnabled(installed);
    }
}

void SettingsWindow::refreshSkippedState() {
    if (m_skipStatus == nullptr || m_btnSkipReset == nullptr) {
        return;
    }
    const QString skipped = updater::skippedVersion(*m_config);
    if (skipped.isEmpty()) {
        m_skipStatus->setText(L("还没有被忽略的版本。点了更新弹窗里的「下次不再提示」后会记在这里。"));
        m_btnSkipReset->setEnabled(false);
        return;
    }
    m_skipStatus->setText(L("已忽略 v") + skipped + L(" 的提醒，新版本仍会照常提示。"));
    m_btnSkipReset->setEnabled(true);
}

void SettingsWindow::resetSkippedVersion() {
    const QString skipped = updater::skippedVersion(*m_config);
    if (skipped.isEmpty()) {
        refreshSkippedState();
        return;
    }
    updater::clearSkipped(m_config);
    refreshSkippedState();
    flashStatus(L("已恢复 v") + skipped + L(" 的更新提醒"));
}

void SettingsWindow::checkUpdatesNow() {
    if (m_btnCheckUpdate == nullptr || m_updateStatus == nullptr) {
        return;
    }
    if (m_updateWatcher != nullptr && m_updateWatcher->isRunning()) {
        return;
    }
    if (m_updateWatcher == nullptr) {
        m_updateWatcher = new QFutureWatcher<updater::UpdateInfo>(this);
        connect(m_updateWatcher, &QFutureWatcher<updater::UpdateInfo>::finished, this, [this] {
            if (m_updateWatcher == nullptr) {
                return;
            }
            const updater::UpdateInfo info = m_updateWatcher->result();
            m_btnCheckUpdate->setEnabled(true);
            if (info.hasNewer()) {
                m_updateStatus->setText(L("发现新版本 v") + info.latest + L("（当前 v") + app::VERSION + L("）。"));
                auto* dialog = new UpdateDialog(m_config, info, this);
                dialog->setAttribute(Qt::WA_DeleteOnClose, true);
                dialog->show();
            } else if (info.status == QLatin1String("latest")) {
                m_updateStatus->setText(L("已是最新版本（v") + app::VERSION + L("）。"));
            } else if (info.status == QLatin1String("no_release")) {
                m_updateStatus->setText(L("Gitee 上还没有发布任何版本。"));
            } else {
                m_updateStatus->setText(L("检查失败：") + info.message);
            }
        });
    }
    m_btnCheckUpdate->setEnabled(false);
    m_updateStatus->setText(L("正在检查 Gitee 上的最新发行版…"));
    m_updateWatcher->setFuture(QtConcurrent::run([] { return updater::fetchLatest(); }));
}
