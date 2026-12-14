#include "ui/projector_guide.h"

#include "core/theme.h"
#include "ui/toast.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace {

constexpr int kPageCount = 5;

QString emphasis(const QString& text) {
    return QStringLiteral("<b><span style='color:%1'>%2</span></b>")
        .arg(theme::palette().accent.name(), text);
}

}  // namespace

ProjectorGuide::ProjectorGuide(QWidget* parent)
    : QWidget(parent) {
    setObjectName(QStringLiteral("ProjectorGuide"));
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(QStringLiteral("QWidget#ProjectorGuide { background: rgba(5, 6, 9, 238); }"));
    buildUi();
    setStep(0);
}

void ProjectorGuide::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(32, 28, 32, 28);
    root->addStretch(1);

    auto* panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("Panel"));
    panel->setMaximumWidth(760);
    panel->setMinimumWidth(600);
    auto* panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(30, 26, 30, 26);
    panelLayout->setSpacing(14);

    auto* top = new QHBoxLayout;
    top->setSpacing(10);
    auto* badge = new QLabel(QStringLiteral("手机设置说明"), panel);
    badge->setStyleSheet(QStringLiteral("font-size: 11px; font-weight: 600; color: %1;"
                                        " background: %2; border: 1px solid %3; border-radius: 9px;"
                                        " padding: 3px 10px;")
                             .arg(theme::palette().accent.name(),
                                  theme::palette().accentSoft.name(QColor::HexArgb),
                                  theme::palette().accent.name()));
    top->addWidget(badge);
    m_stepLabel = new QLabel(panel);
    m_stepLabel->setObjectName(QStringLiteral("Tiny"));
    top->addWidget(m_stepLabel);
    top->addStretch(1);
    m_closeButton = new QPushButton(QStringLiteral("关闭"), panel);
    m_closeButton->setObjectName(QStringLiteral("Ghost"));
    m_closeButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_closeButton->setCursor(Qt::PointingHandCursor);
    top->addWidget(m_closeButton);
    panelLayout->addLayout(top);

    m_titleLabel = new QLabel(panel);
    m_titleLabel->setStyleSheet(QStringLiteral("font-size: 24px; font-weight: 700; color: %1;")
                                    .arg(theme::palette().text.name()));
    m_titleLabel->setWordWrap(true);
    panelLayout->addWidget(m_titleLabel);

    m_pageLabel = new QLabel(panel);
    m_pageLabel->setWordWrap(true);
    m_pageLabel->setTextFormat(Qt::RichText);
    m_pageLabel->setStyleSheet(QStringLiteral("font-size: 14px; color: %1; line-height: 1.65;")
                                   .arg(theme::palette().muted.name()));
    m_pageLabel->setMinimumHeight(215);
    m_pageLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    panelLayout->addWidget(m_pageLabel, 1);

    m_hintLabel = new QLabel(panel);
    m_hintLabel->setObjectName(QStringLiteral("Tiny"));
    m_hintLabel->setWordWrap(true);
    panelLayout->addWidget(m_hintLabel);

    auto* footer = new QHBoxLayout;
    footer->setSpacing(8);
    m_backButton = new QPushButton(QStringLiteral("上一步"), panel);
    m_backButton->setObjectName(QStringLiteral("Ghost"));
    m_backButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_backButton->setCursor(Qt::PointingHandCursor);
    footer->addWidget(m_backButton);
    footer->addStretch(1);
    m_nextButton = new QPushButton(QStringLiteral("下一步"), panel);
    m_nextButton->setObjectName(QStringLiteral("Primary"));
    m_nextButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_nextButton->setCursor(Qt::PointingHandCursor);
    footer->addWidget(m_nextButton);
    panelLayout->addLayout(footer);

    root->addWidget(panel, 0, Qt::AlignHCenter);
    root->addStretch(1);

    connect(m_backButton, &QPushButton::clicked, this, [this] {
        if (m_step > 0) setStep(m_step - 1);
    });
    connect(m_nextButton, &QPushButton::clicked, this, [this] {
        if (m_step < kPageCount - 1) {
            setStep(m_step + 1);
            Toast::notify(this, QStringLiteral("进入第 %1 / %2 步。").arg(m_step + 1).arg(kPageCount),
                          Toast::Info, 1600);
            return;
        }
        QWidget* host = parentWidget();
        hide();
        emit accepted();
        if (host != nullptr && host->isVisible()) {
            Toast::notify(host, QStringLiteral("说明看完了，可以开始投屏。"), Toast::Success, 2200);
        }
    });
    connect(m_closeButton, &QPushButton::clicked, this, [this] {
        hide();
        emit closed();
    });
}

void ProjectorGuide::start(bool firstRun) {
    m_firstRun = firstRun;
    m_closeButton->setVisible(!firstRun);
    setStep(0);
    setGeometry(parentWidget() ? parentWidget()->rect() : geometry());
    raise();
    show();
    setFocus();
}

void ProjectorGuide::setStep(int index) {
    m_step = qBound(0, index, kPageCount - 1);
    updateStep();
}

void ProjectorGuide::updateStep() {
    static const char* titles[] = {
        "为什么需要开调试",
        "先打开「开发者选项」",
        "再打开「USB 调试」",
        "无线连接：先授权一次",
        "可以开始投屏了",
    };
    m_stepLabel->setText(QStringLiteral("第 %1 / %2 步").arg(m_step + 1).arg(kPageCount));
    m_titleLabel->setText(QString::fromUtf8(titles[m_step]));
    m_pageLabel->setText(pageHtml(m_step));
    m_backButton->setEnabled(m_step > 0);
    m_nextButton->setText(m_step == kPageCount - 1
                              ? (m_firstRun ? QStringLiteral("我已按说明设置") : QStringLiteral("返回投屏器"))
                              : QStringLiteral("下一步"));
    if (m_step == kPageCount - 1) {
        m_hintLabel->setText(m_firstRun
            ? QStringLiteral("点「我已按说明设置」后，这个说明不会再挡着你；设置页右上角仍可随时重看。")
            : QStringLiteral("设置完成后回到投屏器；设备列表会自动刷新。"));
    } else {
        m_hintLabel->setText(QStringLiteral("按顺序看完即可；中途退出的话，下次会从第 1 步重新开始。"));
    }
}

QString ProjectorGuide::pageHtml(int index) const {
    const QString a = emphasis(QStringLiteral("USB 调试"));
    const QString dev = emphasis(QStringLiteral("开发者选项"));
    const QString auth = emphasis(QStringLiteral("允许 USB 调试"));
    const QString wifi = emphasis(QStringLiteral("同一 WiFi"));
    switch (index) {
    case 0:
        return QStringLiteral(
                   "<p>投屏不是录屏。电脑要实时拿到手机画面，必须通过 Android 官方的 <b>ADB 调试通道</b>；"
                   "奶娃投屏器调用的是随包附带的 scrcpy + adb，全部在本机运行。</p>"
                   "<p>第一次连接需要你在手机上点一次「允许」，之后只要不撤销授权就能直接用。"
                   "整个过程不需要 Root，也不需要安装手机端 App。</p>"
                   "<p>%1 只用于投屏和四个方向键，不会读取你的照片、聊天记录或账号密码。</p>")
            .arg(emphasis(QStringLiteral("调试权限")));
    case 1:
        return QStringLiteral(
                   "<p><b>小米 / Redmi：</b>设置 → 我的设备 → 全部参数与信息 → 连续点「MIUI 版本」7 次。</p>"
                   "<p><b>华为 / 荣耀：</b>设置 → 关于手机 → 连续点「版本号」7 次。</p>"
                   "<p><b>OPPO / vivo / 一加：</b>设置 → 关于手机 → 版本信息 → 连续点「版本号」7 次。</p>"
                   "<p>看到「您已处于开发者模式」后，回到设置，找到 %1。</p>").arg(dev);
    case 2:
        return QStringLiteral(
                   "<p>进入 %1 → 打开 %2。</p>"
                   "<p>用数据线连接电脑，手机弹窗出现「%3」时：</p>"
                   "<p>① 点「允许」；② 建议勾选「始终允许使用这台计算机进行调试」；"
                   "③ 如果没弹窗，拔掉数据线重新插一次，并在通知栏把 USB 用途改成「传输文件」。</p>"
                   "<p>%4 完成后，右侧「设备」列表会刷新出手机。看到「未授权」就解锁手机再看一次弹窗。</p>")
            .arg(dev, a, auth, emphasis(QStringLiteral("这一步")));
    case 3:
        return QStringLiteral(
                   "<p>无线投屏必须先完成上面两步，<b>先用 USB 线连一次</b>，让电脑拿到授权。</p>"
                   "<p>然后在「设备」里选中手机，确认「无线 IP」已经读到，点 %1。"
                   "看到「已切换无线」后拔掉数据线，再点「开始投屏」。</p>"
                   "<p>手机和电脑必须在 %2 或同一个热点下；换网络后 IP 会变，重新读一次即可。</p>"
                   "<p>%3</p>")
            .arg(emphasis(QStringLiteral("无线连接")), wifi,
                 QStringLiteral("Android 11 及以上的「无线调试配对码」第一版暂不支持，请先用 USB 授权再切无线。"));
    default:
        return QStringLiteral(
                   "<p>现在可以回到投屏器：设备列表里选中手机，点 %1。第一次启动会稍慢，等画面出现即可。</p>"
                   "<p><b>看不到设备：</b>检查数据线、USB 调试开关、手机解锁亮屏和授权弹窗。</p>"
                   "<p><b>有设备但连不上：</b>拔插数据线，或换一个 USB 口；无线连接检查 IP 和同一网络。</p>"
                   "<p><b>没有声音：</b>声音默认「仅电脑播放」，需要 Android 12 及以上；旧系统请选「仅手机播放」。</p>"
                   "<p>更详细的错误会显示在投屏页底部，可以一键复制发给开发者。</p>")
            .arg(emphasis(QStringLiteral("开始投屏")));
    }
}
