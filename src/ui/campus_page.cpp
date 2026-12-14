// 备忘：页面里不直接发网络请求；所有耗时操作丢 QtConcurrent，回调只改控件。
#include "ui/campus_page.h"

#include "ui/page_header.h"
#include "ui/toast.h"

#include "core/autostart.h"
#include "core/config.h"
#include "core/theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace {

QString badgeStyle() {
    const theme::Palette palette = theme::palette();
    return QStringLiteral("QLabel { background: %1; color: %2; border: 1px solid %3;"
                          " border-radius: 10px; padding: 3px 11px; font-size: 11px; font-weight: 600; }")
        .arg(palette.accentSoft.name(QColor::HexArgb), palette.accent.name(), palette.accent.name());
}

QString logStyle() {
    const theme::Palette palette = theme::palette();
    return QStringLiteral("QPlainTextEdit { background: %1; border: 1px solid %2; border-radius: 8px;"
                          " padding: 6px; color: %3; font-size: 11px; }")
        .arg(palette.surfaceAlt.name(), palette.border.name(), palette.muted.name());
}

}  // namespace

CampusPage::CampusPage(Config* config, QWidget* parent)
    : QWidget(parent)
    , m_config(config) {
    buildUi();

    m_connectWatcher = new QFutureWatcher<campus::LoginResult>(this);
    connect(m_connectWatcher, &QFutureWatcher<campus::LoginResult>::finished, this, [this] {
        const campus::LoginResult result = m_connectWatcher->result();
        setBusy(false);
        m_noteLabel->setText((result.ok ? QStringLiteral("登录成功：") : QStringLiteral("登录失败：")) + result.message);
        m_statusLabel->setText((result.ok ? QStringLiteral("校园网连接成功：") : QStringLiteral("校园网连接失败：")) + result.message);
        m_statusLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;").arg(
            result.ok ? theme::palette().success.name() : theme::palette().danger.name()));
        refreshStatus();
    });
    m_testWatcher = new QFutureWatcher<QJsonObject>(this);
    connect(m_testWatcher, &QFutureWatcher<QJsonObject>::finished, this, [this] {
        setBusy(false);
        const QJsonObject data = m_testWatcher->result();
        const bool online = data.value(QStringLiteral("online")).toBool();
        const QString portalUrl = data.value(QStringLiteral("portal_url")).toString();
        m_wifiLabel->setText(QStringLiteral("当前 WiFi：%1").arg(
            data.value(QStringLiteral("ssid")).toString().isEmpty()
                ? QStringLiteral("未连接")
                : data.value(QStringLiteral("ssid")).toString()));
        m_authLabel->setText(online ? QStringLiteral("认证状态：已认证（外网已通）")
                                    : (portalUrl.isEmpty()
                                           ? QStringLiteral("认证状态：未知（外网探测全部失败）")
                                           : QStringLiteral("认证状态：未认证（被认证门户拦截）")));
        m_noteLabel->setText(online ? QStringLiteral("测试结果：已在线，无需登录。")
                                    : (portalUrl.isEmpty()
                                           ? QStringLiteral("测试结果：暂时无法判断（网络未就绪或不在校园网）。")
                                           : QStringLiteral("测试结果：被门户拦截，需要登录。门户跳转地址：%1").arg(portalUrl)));
    });
    m_refreshWatcher = new QFutureWatcher<QJsonObject>(this);
    connect(m_refreshWatcher, &QFutureWatcher<QJsonObject>::finished, this, [this] {
        const QJsonObject data = m_refreshWatcher->result();
        if (data.contains(QStringLiteral("error"))) {
            m_noteLabel->setText(QStringLiteral("读取状态失败：%1").arg(data.value(QStringLiteral("error")).toString()));
            return;
        }
        const QString ssid = data.value(QStringLiteral("ssid")).toString();
        m_wifiLabel->setText(QStringLiteral("当前 WiFi：%1").arg(ssid.isEmpty() ? QStringLiteral("未连接") : ssid));
        const QJsonObject last = data.value(QStringLiteral("last")).toObject();
        if (!last.isEmpty()) {
            const bool ok = last.value(QStringLiteral("ok")).toBool();
            const bool manual = last.value(QStringLiteral("manual")).toBool();
            const QString mode = manual ? QStringLiteral("手动") : QStringLiteral("开机自动");
            m_authLabel->setText(QStringLiteral("认证状态：%1（上次%2结果）")
                                     .arg(ok ? QStringLiteral("已认证") : QStringLiteral("未认证/失败"), mode));
            m_lastLabel->setText(QStringLiteral("上次尝试：%1 · %2 · %3 · %4")
                                     .arg(last.value(QStringLiteral("time")).toString(QStringLiteral("?")), mode,
                                          ok ? QStringLiteral("成功") : QStringLiteral("失败"),
                                          last.value(QStringLiteral("message")).toString()));
        } else {
            m_authLabel->setText(QStringLiteral("认证状态：未知（点「测试网络」检测）"));
            m_lastLabel->setText(QStringLiteral("上次尝试：无"));
        }
        const QJsonArray lines = data.value(QStringLiteral("log")).toArray();
        QStringList logLines;
        for (const QJsonValue& value : lines) logLines << value.toString();
        m_logView->setPlainText(logLines.isEmpty() ? QStringLiteral("（还没有日志）") : logLines.join(QLatin1Char('\n')));
        m_loading = true;
        m_startupCheck->setChecked(data.value(QStringLiteral("startup")).toBool());
        m_loading = false;
    });

    reload();
}

QFrame* CampusPage::makeCard(const QString& title, QGridLayout** gridOut) {
    auto* card = new QFrame(this);
    card->setObjectName(QStringLiteral("Panel"));
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(20, 18, 20, 18);
    layout->setSpacing(12);
    auto* head = new QLabel(title, card);
    head->setObjectName(QStringLiteral("SectionTitle"));
    layout->addWidget(head);
    auto* grid = new QGridLayout();
    grid->setColumnStretch(1, 1);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(9);
    layout->addLayout(grid);
    if (gridOut != nullptr) *gridOut = grid;
    return card;
}

void CampusPage::addRow(QGridLayout* grid, int row, const QString& label, QWidget* widget,
                        const QString& note) {
    auto* title = new QLabel(label, widget->parentWidget());
    title->setObjectName(QStringLiteral("Muted"));
    grid->addWidget(title, row, 0, Qt::AlignTop);
    grid->addWidget(widget, row, 1);
    if (!note.isEmpty()) widget->setToolTip(note);
}

void CampusPage::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    root->addWidget(scroll);

    auto* content = new QWidget(scroll);
    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(theme::PAGE_MARGIN, theme::PAGE_MARGIN_TOP,
                               theme::PAGE_MARGIN, theme::PAGE_MARGIN_BOTTOM);
    layout->setSpacing(theme::SECTION_GAP);

    auto* header = new PageHeader(
        QStringLiteral("连接校园网"),
        QStringLiteral("账号密码只保存在本机，只会发给你选定的学校认证门户；日志里不记录密码。"
                       "发布包默认不带任何账号密码，需要你自己填写。"),
        QStringLiteral("校园网"), content);
    layout->addWidget(header);

    QGridLayout* statusGrid = nullptr;
    auto* statusCard = makeCard(QStringLiteral("连接状态"), &statusGrid);
    m_wifiLabel = new QLabel(QStringLiteral("当前 WiFi：读取中…"), statusCard);
    m_wifiLabel->setStyleSheet(QStringLiteral("font-size: 18px; font-weight: 600; color: %1;")
                                   .arg(theme::palette().text.name()));
    m_wifiLabel->setWordWrap(true);
    statusGrid->addWidget(m_wifiLabel, 0, 0, 1, 2);
    m_authLabel = new QLabel(QStringLiteral("认证状态：读取中…（可点「测试网络」检测）"), statusCard);
    m_authLabel->setObjectName(QStringLiteral("Muted"));
    m_authLabel->setWordWrap(true);
    statusGrid->addWidget(m_authLabel, 1, 0, 1, 2);
    m_lastLabel = new QLabel(QStringLiteral("上次尝试：读取中…"), statusCard);
    m_lastLabel->setObjectName(QStringLiteral("Tiny"));
    m_lastLabel->setWordWrap(true);
    statusGrid->addWidget(m_lastLabel, 2, 0, 1, 2);

    auto* logLabel = new QLabel(QStringLiteral("最近日志"), statusCard);
    logLabel->setObjectName(QStringLiteral("Tiny"));
    statusGrid->addWidget(logLabel, 3, 0, 1, 2);
    m_logView = new QPlainTextEdit(statusCard);
    m_logView->setReadOnly(true);
    m_logView->setFixedHeight(96);
    m_logView->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_logView->setStyleSheet(logStyle());
    statusGrid->addWidget(m_logView, 4, 0, 1, 2);

    auto* statusButtons = new QHBoxLayout();
    statusButtons->setSpacing(8);
    m_connectButton = new QPushButton(QStringLiteral("一键连接"), statusCard);
    m_connectButton->setObjectName(QStringLiteral("Primary"));
    m_connectButton->setDefault(true);
    m_testButton = new QPushButton(QStringLiteral("测试网络"), statusCard);
    m_testButton->setObjectName(QStringLiteral("Ghost"));
    auto* openLogButton = new QPushButton(QStringLiteral("打开日志"), statusCard);
    openLogButton->setObjectName(QStringLiteral("Ghost"));
    auto* clearLogButton = new QPushButton(QStringLiteral("清空日志"), statusCard);
    clearLogButton->setObjectName(QStringLiteral("Ghost"));
    for (QPushButton* button : {m_connectButton, m_testButton, openLogButton, clearLogButton}) {
        button->setMinimumHeight(theme::BTN_MIN_HEIGHT);
        button->setCursor(Qt::PointingHandCursor);
        statusButtons->addWidget(button);
    }
    statusButtons->addStretch(1);
    statusGrid->addLayout(statusButtons, 5, 0, 1, 2);
    m_noteLabel = new QLabel(QStringLiteral("点「一键连接」会切 WiFi、探测外网并登录；只有这一步会向学校门户提交账号密码。"),
                             statusCard);
    m_noteLabel->setObjectName(QStringLiteral("Tiny"));
    m_noteLabel->setWordWrap(true);
    statusGrid->addWidget(m_noteLabel, 6, 0, 1, 2);
    layout->addWidget(statusCard);

    QGridLayout* configGrid = nullptr;
    auto* configCard = makeCard(QStringLiteral("校园网账号"), &configGrid);
    auto* portalRow = new QHBoxLayout();
    portalRow->setSpacing(8);
    m_portalCombo = new QComboBox(configCard);
    m_portalCombo->setMinimumWidth(240);
    portalRow->addWidget(m_portalCombo, 1);
    auto* addButton = new QPushButton(QStringLiteral("添加"), configCard);
    auto* editButton = new QPushButton(QStringLiteral("编辑"), configCard);
    auto* delButton = new QPushButton(QStringLiteral("删除"), configCard);
    for (QPushButton* button : {addButton, editButton, delButton}) {
        button->setObjectName(QStringLiteral("Ghost"));
        button->setMinimumHeight(theme::BTN_MIN_HEIGHT);
        button->setCursor(Qt::PointingHandCursor);
        portalRow->addWidget(button);
    }
    auto* portalLabel = new QLabel(QStringLiteral("门户"), configCard);
    portalLabel->setObjectName(QStringLiteral("Muted"));
    configGrid->addWidget(portalLabel, 0, 0, Qt::AlignTop);
    auto* portalWrap = new QWidget(configCard);
    portalWrap->setLayout(portalRow);
    configGrid->addWidget(portalWrap, 0, 1);

    m_nameEdit = new QLineEdit(configCard);
    m_baseEdit = new QLineEdit(configCard);
    m_accountEdit = new QLineEdit(configCard);
    m_passwordEdit = new QLineEdit(configCard);
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    m_passwordEdit->setPlaceholderText(QStringLiteral("学校门户密码"));
    m_ssidEdit = new QLineEdit(configCard);
    m_ssidEdit->setPlaceholderText(QStringLiteral("留空 = 用当前 WiFi"));
    addRow(configGrid, 2, QStringLiteral("门户名称"), m_nameEdit);
    addRow(configGrid, 3, QStringLiteral("门户地址"), m_baseEdit,
           QStringLiteral("内置学校已填好；其它学校可自己添加（认证入口固定为 /api/portal/webauth）。"));
    addRow(configGrid, 4, QStringLiteral("账号"), m_accountEdit);
    addRow(configGrid, 5, QStringLiteral("密码"), m_passwordEdit);
    addRow(configGrid, 6, QStringLiteral("WiFi 名称"), m_ssidEdit,
           QStringLiteral("留空 = 不主动切换；填了会切到它（开放网络，没保存过会自动创建系统配置）。"));
    auto* hint = new QLabel(QStringLiteral("提示：内置学校已填好；其它学校可自己添加。WiFi 名称留空 = 用当前已连接的 WiFi。"),
                            configCard);
    hint->setObjectName(QStringLiteral("Tiny"));
    hint->setWordWrap(true);
    configGrid->addWidget(hint, 7, 0, 1, 2);
    auto* saveRow = new QHBoxLayout();
    saveRow->setSpacing(8);
    m_saveButton = new QPushButton(QStringLiteral("保存账号设置"), configCard);
    m_saveButton->setObjectName(QStringLiteral("Ghost"));
    m_saveButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_saveButton->setCursor(Qt::PointingHandCursor);
    m_storageButton = new QPushButton(QStringLiteral("当前：明文存储"), configCard);
    m_storageButton->setObjectName(QStringLiteral("Ghost"));
    m_storageButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_storageButton->setCursor(Qt::PointingHandCursor);
    m_storageButton->setToolTip(QStringLiteral("在「明文」与「DPAPI 加密（仅本机当前 Windows 用户可解）」之间切换"));
    saveRow->addWidget(m_saveButton);
    saveRow->addWidget(m_storageButton);
    saveRow->addStretch(1);
    configGrid->addLayout(saveRow, 8, 0, 1, 2);
    layout->addWidget(configCard);

    QGridLayout* optionGrid = nullptr;
    auto* optionCard = makeCard(QStringLiteral("开机与自启"), &optionGrid);
    m_autoCheck = new QCheckBox(QStringLiteral("每次启动奶娃工作台时自动登录校园网一次（不复查）"), optionCard);
    m_startupCheck = new QCheckBox(QStringLiteral("随 Windows 开机启动奶娃工作台（与「设置 → 启动」同一个开关）"),
                                   optionCard);
    m_reconnectCheck = new QCheckBox(QStringLiteral("掉线后自动重连"), optionCard);
    optionGrid->addWidget(m_autoCheck, 0, 0, 1, 2);
    optionGrid->addWidget(m_startupCheck, 1, 0, 1, 2);
    optionGrid->addWidget(m_reconnectCheck, 2, 0, 1, 2);
    m_autoNote = new QLabel(QString(), optionCard);
    m_autoNote->setObjectName(QStringLiteral("Tiny"));
    m_autoNote->setWordWrap(true);
    optionGrid->addWidget(m_autoNote, 3, 0, 1, 2);
    m_reconnectNote = new QLabel(QStringLiteral("只在奶娃工作台运行时生效；检测到掉线会尝试连回当前门户的 WiFi，不会切到你正在用的其他网络。"), optionCard);
    m_reconnectNote->setObjectName(QStringLiteral("Tiny"));
    m_reconnectNote->setWordWrap(true);
    optionGrid->addWidget(m_reconnectNote, 4, 0, 1, 2);
    m_reconnectLabel = new QLabel(QStringLiteral("最近一次自动重连：还没有"), optionCard);
    m_reconnectLabel->setObjectName(QStringLiteral("Tiny"));
    m_reconnectLabel->setWordWrap(true);
    optionGrid->addWidget(m_reconnectLabel, 5, 0, 1, 2);
    layout->addWidget(optionCard);
    layout->addStretch(1);

    m_statusLabel = new QLabel(QString(), content);
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;").arg(theme::palette().success.name()));
    layout->addWidget(m_statusLabel);
    auto* footer = new QLabel(QStringLiteral("书写晴天 · 奶娃工作台　｜　校园网仅在你点连接时联网"), content);
    footer->setObjectName(QStringLiteral("Tiny"));
    layout->addWidget(footer);

    scroll->setWidget(content);

    connect(m_portalCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &CampusPage::onPortalChanged);
    connect(addButton, &QPushButton::clicked, this, &CampusPage::addPortal);
    connect(editButton, &QPushButton::clicked, this, &CampusPage::editPortal);
    connect(delButton, &QPushButton::clicked, this, &CampusPage::deletePortal);
    connect(m_saveButton, &QPushButton::clicked, this, [this] { save(false); });
    connect(m_storageButton, &QPushButton::clicked, this, &CampusPage::toggleStorage);
    connect(m_connectButton, &QPushButton::clicked, this, &CampusPage::connectNow);
    connect(m_testButton, &QPushButton::clicked, this, &CampusPage::testNetwork);
    connect(openLogButton, &QPushButton::clicked, this, &CampusPage::openLog);
    connect(clearLogButton, &QPushButton::clicked, this, &CampusPage::clearLog);
    connect(m_autoCheck, &QCheckBox::toggled, this, &CampusPage::onAutoToggled);
    connect(m_startupCheck, &QCheckBox::toggled, this, &CampusPage::onStartupToggled);
    connect(m_reconnectCheck, &QCheckBox::toggled, this, &CampusPage::onReconnectToggled);
}

void CampusPage::reload() {
    const QVector<campus::Portal> portals = campus::loadPortals(*m_config);
    m_loading = true;
    m_portalCombo->clear();
    for (const campus::Portal& portal : portals) m_portalCombo->addItem(portal.name, portal.id);
    const campus::Portal current = campus::currentPortal(*m_config);
    const int index = m_portalCombo->findData(current.id);
    m_portalCombo->setCurrentIndex(index >= 0 ? index : 0);
    m_loading = false;
    loadPortal(current);
    refreshStatus();
}

void CampusPage::refreshAll() { reload(); }

void CampusPage::loadPortal(const campus::Portal& portal) {
    m_loading = true;
    m_nameEdit->setText(portal.name);
    m_baseEdit->setText(portal.baseUrl);
    m_accountEdit->setText(portal.account);
    m_passwordEdit->setText(campus::getPassword(portal));
    m_ssidEdit->setText(portal.ssid);
    m_encrypt = portal.encrypted;
    m_storageButton->setText(m_encrypt ? QStringLiteral("当前：加密存储（点击改为明文）")
                                       : QStringLiteral("当前：明文存储（点击改为加密）"));
    m_autoCheck->setChecked(m_config->getBool(QStringLiteral("campus.auto_login")));
    m_reconnectCheck->setChecked(m_config->getBool(QStringLiteral("campus.reconnect_enabled"), true));
    const bool ready = campus::credentialReady(portal);
    m_autoCheck->setEnabled(ready);
    m_autoNote->setText(ready
                            ? QStringLiteral("自动登录只在奶娃工作台启动时尝试一次；需要「随 Windows 开机启动」配合，"
                                             "才能真正做到开机自动连校园网。")
                            : QStringLiteral("填好账号和密码后才能开启「自动登录」（发布包默认不带任何账号密码）。"));
    m_loading = false;
}

bool CampusPage::save(bool silent) {
    const QString id = m_portalCombo->currentData().toString();
    if (id.isEmpty()) return false;
    QVector<campus::Portal> portals = campus::loadPortals(*m_config);
    int index = -1;
    for (int i = 0; i < portals.size(); ++i) {
        if (portals.at(i).id == id) { index = i; break; }
    }
    if (index < 0) return false;
    campus::Portal portal = portals.at(index);
    const QString name = m_nameEdit->text().trimmed();
    QString base = m_baseEdit->text().trimmed();
    if (name.isEmpty()) {
        if (!silent) QMessageBox::warning(this, QStringLiteral("保存失败"), QStringLiteral("门户名称不能为空"));
        return false;
    }
    if (!base.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) &&
        !base.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)) {
        if (!silent) QMessageBox::warning(this, QStringLiteral("保存失败"), QStringLiteral("门户地址要以 http:// 或 https:// 开头"));
        return false;
    }
    while (base.endsWith(QLatin1Char('/'))) base.chop(1);
    portal.name = name;
    portal.baseUrl = base;
    portal.ssid = m_ssidEdit->text().trimmed();
    portal.account = m_accountEdit->text().trimmed();
    const QString password = m_passwordEdit->text();
    const bool wantEncrypt = m_encrypt;
    if (!password.isEmpty()) {
        QString error;
        if (!campus::setPassword(&portal, password, wantEncrypt, &error)) {
            if (!silent) QMessageBox::warning(this, QStringLiteral("保存失败"), QStringLiteral("密码加密失败：%1").arg(error));
            return false;
        }
    } else {
        portal.password.clear();
        portal.encrypted = wantEncrypt;
    }
    portals[index] = portal;
    if (!campus::savePortals(m_config, portals)) {
        if (!silent) QMessageBox::warning(this, QStringLiteral("保存失败"), QStringLiteral("写入门户列表失败，详见日志。"));
        return false;
    }
    campus::selectPortal(m_config, id);
    m_config->save();
    const int comboIndex = m_portalCombo->findData(id);
    if (comboIndex >= 0) m_portalCombo->setItemText(comboIndex, name);
    if (!silent) {
        m_statusLabel->setText(QStringLiteral("校园网设置已保存（%1）").arg(name));
        m_statusLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 12px;").arg(theme::palette().success.name()));
        m_noteLabel->setText(QStringLiteral("已保存。点「一键连接」可立即验证账号密码。"));
        Toast::notify(this, QStringLiteral("校园网设置已保存"));
    }
    loadPortal(campus::currentPortal(*m_config));
    return true;
}

void CampusPage::setBusy(bool busy) {
    m_busy = busy;
    m_connectButton->setEnabled(!busy);
    m_testButton->setEnabled(!busy);
}

void CampusPage::refreshStatus() {
    if (m_refreshWatcher == nullptr || m_refreshWatcher->isRunning()) return;
    const QJsonObject last = campus::lastResult(*m_config);
    m_refreshWatcher->setFuture(QtConcurrent::run([last] {
        QJsonObject data;
        const campus::WifiStatus wifi = campus::wifiStatus();
        data.insert(QStringLiteral("ssid"), wifi.ssid);
        data.insert(QStringLiteral("last"), last);
        QJsonArray logs;
        for (const QString& line : campus::readLog(12)) logs.append(line);
        data.insert(QStringLiteral("log"), logs);
        data.insert(QStringLiteral("startup"), autostart::isEnabled());
        return data;
    }));
}

void CampusPage::setReconnectStatus(const QString& text) {
    if (m_reconnectLabel != nullptr) m_reconnectLabel->setText(text);
}

void CampusPage::onReconnectToggled(bool checked) {
    if (m_loading || m_config == nullptr) return;
    m_config->set(QStringLiteral("campus.reconnect_enabled"), checked);
    m_config->save();
    emit reconnectToggled(checked);
}

void CampusPage::connectNow() {
    emit manualConnectStarted();
    if (m_busy) return;
    if (!save(true)) {
        QMessageBox::warning(this, QStringLiteral("无法连接"), QStringLiteral("请先填写并保存门户地址、账号、密码。"));
        return;
    }
    const campus::Portal portal = campus::currentPortal(*m_config);
    if (!campus::credentialReady(portal)) {
        QMessageBox::information(this, QStringLiteral("无法连接"), QStringLiteral("请先填写账号和密码。"));
        return;
    }
    Toast::notify(this, QStringLiteral("正在连接校园网…"), Toast::Info, 2200);
    setBusy(true);
    m_noteLabel->setText(QStringLiteral("正在连接：连接 WiFi → 检测网络 → 登录…"));
    m_statusLabel->setText(QStringLiteral("正在连接校园网…"));
    Config* config = m_config;
    QPointer<CampusPage> guard(this);
    m_connectWatcher->setFuture(QtConcurrent::run([config, guard] {
        return campus::runOnce(config, true, [guard](const QString& text) {
            if (guard == nullptr) return;
            QMetaObject::invokeMethod(guard, [guard, text] {
                if (guard == nullptr) return;
                guard->m_noteLabel->setText(text);
                guard->m_statusLabel->setText(text);
            }, Qt::QueuedConnection);
        });
    }));
}

void CampusPage::testNetwork() {
    if (m_busy) return;
    setBusy(true);
    m_noteLabel->setText(QStringLiteral("正在检测网络…"));
    m_testWatcher->setFuture(QtConcurrent::run([] {
        QJsonObject data;
        const campus::WifiStatus wifi = campus::wifiStatus();
        const campus::ProbeResult probe = campus::probeOnline();
        data.insert(QStringLiteral("ssid"), wifi.ssid);
        data.insert(QStringLiteral("online"), probe.online);
        data.insert(QStringLiteral("portal_url"), probe.portalUrl);
        return data;
    }));
}

void CampusPage::openLog() {
    QDir().mkpath(QFileInfo(campus::logPath()).absolutePath());
    QFile file(campus::logPath());
    file.open(QIODevice::WriteOnly | QIODevice::Append);
    file.close();
    QDesktopServices::openUrl(QUrl::fromLocalFile(campus::logPath()));
}

void CampusPage::clearLog() {
    if (QMessageBox::question(this, QStringLiteral("清空校园网日志"),
                              QStringLiteral("确定清空校园网日志吗？只删日志文件，不影响账号设置。"),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
    campus::clearLog();
    m_noteLabel->setText(QStringLiteral("日志已清空"));
    Toast::notify(this, QStringLiteral("校园网日志已清空"));
    refreshStatus();
}

void CampusPage::addPortal() {
    bool ok = false;
    const QString name = QInputDialog::getText(this, QStringLiteral("添加门户"),
                                               QStringLiteral("门户名称（例如：XX 大学）："),
                                               QLineEdit::Normal, QString(), &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    const QString base = QInputDialog::getText(this, QStringLiteral("添加门户"),
                                               QStringLiteral("认证门户地址（https://...）："),
                                               QLineEdit::Normal, QString(), &ok).trimmed();
    if (!ok || base.isEmpty()) return;
    if (!base.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) &&
        !base.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)) {
        QMessageBox::warning(this, QStringLiteral("地址不对"), QStringLiteral("门户地址要以 http:// 或 https:// 开头"));
        return;
    }
    QVector<campus::Portal> portals = campus::loadPortals(*m_config);
    campus::Portal portal;
    portal.id = campus::newPortalId();
    portal.name = name;
    portal.baseUrl = base;
    portals.append(portal);
    campus::savePortals(m_config, portals);
    campus::selectPortal(m_config, portal.id);
    m_config->save();
    reload();
    const int index = m_portalCombo->findData(portal.id);
    if (index >= 0) m_portalCombo->setCurrentIndex(index);
    m_statusLabel->setText(QStringLiteral("已添加门户：%1").arg(name));
    Toast::notify(this, QStringLiteral("已添加门户：%1").arg(name));
}

void CampusPage::editPortal() {
    const campus::Portal portal = campus::currentPortal(*m_config);
    bool ok = false;
    const QString name = QInputDialog::getText(this, QStringLiteral("编辑门户"), QStringLiteral("门户名称："),
                                               QLineEdit::Normal, portal.name, &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    QString base = QInputDialog::getText(this, QStringLiteral("编辑门户"),
                                         QStringLiteral("认证门户地址（https://...）："),
                                         QLineEdit::Normal, portal.baseUrl, &ok).trimmed();
    if (!ok) return;
    if (!base.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive) &&
        !base.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)) {
        QMessageBox::warning(this, QStringLiteral("地址不对"), QStringLiteral("门户地址要以 http:// 或 https:// 开头"));
        return;
    }
    while (base.endsWith(QLatin1Char('/'))) base.chop(1);
    QVector<campus::Portal> portals = campus::loadPortals(*m_config);
    for (campus::Portal& item : portals) {
        if (item.id != portal.id) continue;
        item.name = name;
        item.baseUrl = base;
        break;
    }
    campus::savePortals(m_config, portals);
    m_config->save();
    reload();
    m_statusLabel->setText(QStringLiteral("门户已更新"));
    Toast::notify(this, QStringLiteral("门户已更新"));
}

void CampusPage::deletePortal() {
    const campus::Portal portal = campus::currentPortal(*m_config);
    if (portal.builtin) {
        QMessageBox::information(this, QStringLiteral("不能删除"), QStringLiteral("内置门户不能删除（可以编辑名称和地址）。"));
        return;
    }
    if (QMessageBox::question(this, QStringLiteral("删除门户"),
                              QStringLiteral("确定删除门户「%1」吗？该门户的账号密码也会一起删除。").arg(portal.name),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
    QVector<campus::Portal> portals = campus::loadPortals(*m_config);
    for (int i = portals.size() - 1; i >= 0; --i) {
        if (portals.at(i).id == portal.id) portals.removeAt(i);
    }
    campus::savePortals(m_config, portals);
    if (!portals.isEmpty()) campus::selectPortal(m_config, portals.first().id);
    m_config->save();
    reload();
    m_statusLabel->setText(QStringLiteral("门户已删除"));
    Toast::notify(this, QStringLiteral("门户已删除"));
}

void CampusPage::toggleStorage() {
    const campus::Portal portal = campus::currentPortal(*m_config);
    if (m_passwordEdit->text().isEmpty()) {
        QMessageBox::information(this, QStringLiteral("先填密码"), QStringLiteral("请先填写密码，再切换存储方式。"));
        return;
    }
    if (portal.encrypted) {
        if (QMessageBox::question(this, QStringLiteral("改为明文存储"),
                                  QStringLiteral("改为明文后，直接打开配置文件就能看到密码。确定要改吗？"),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
    }
    m_encrypt = !portal.encrypted;
    if (save(true)) {
        m_statusLabel->setText(m_encrypt ? QStringLiteral("已改为加密存储（仅本机当前用户可解）")
                                         : QStringLiteral("已改为明文存储"));
        loadPortal(campus::currentPortal(*m_config));
        Toast::notify(this, m_encrypt ? QStringLiteral("已改为加密存储") : QStringLiteral("已改为明文存储"));
    } else {
        QMessageBox::warning(this, QStringLiteral("切换失败"), QStringLiteral("存储方式没改成，详见日志。"));
    }
}

void CampusPage::onPortalChanged(int index) {
    Q_UNUSED(index);
    if (m_loading) return;
    const QString id = m_portalCombo->currentData().toString();
    if (id.isEmpty()) return;
    save(true);
    campus::selectPortal(m_config, id);
    loadPortal(campus::currentPortal(*m_config));
}

void CampusPage::onAutoToggled(bool checked) {
    if (m_loading) return;
    const campus::Portal portal = campus::currentPortal(*m_config);
    if (checked && !campus::credentialReady(portal)) {
        m_loading = true;
        m_autoCheck->setChecked(false);
        m_loading = false;
        QMessageBox::information(this, QStringLiteral("先填账号"), QStringLiteral("请先填写账号和密码，再开启「自动登录」。"));
        return;
    }
    m_config->set(QStringLiteral("campus.auto_login"), checked);
    m_config->save();
    m_statusLabel->setText(checked ? QStringLiteral("校园网自动登录已开启") : QStringLiteral("校园网自动登录已关闭"));
    Toast::notify(this, checked ? QStringLiteral("自动登录已开启") : QStringLiteral("自动登录已关闭"));
    m_autoNote->setText(checked
                            ? QStringLiteral("开机自动登录已开启：奶娃工作台每次启动时尝试一次（需要同时开启开机自启才能真正随开机运行）。")
                            : QStringLiteral("自动登录已关闭；仍可随时点「一键连接」。"));
}

void CampusPage::onStartupToggled(bool checked) {
    if (m_loading) return;
    QString error;
    if (!autostart::setEnabled(checked, &error)) {
        QMessageBox::warning(this, QStringLiteral("设置失败"),
                             error.isEmpty() ? QStringLiteral("开机自启写入注册表失败，详见日志。") : error);
    }
    m_config->set(QStringLiteral("workbench.autostart"), checked);
    m_config->save();
    m_loading = true;
    m_startupCheck->setChecked(autostart::isEnabled());
    m_loading = false;
    m_statusLabel->setText(autostart::isEnabled() ? QStringLiteral("开机自启已开启") : QStringLiteral("开机自启已关闭"));
    Toast::notify(this, autostart::isEnabled() ? QStringLiteral("开机自启已开启") : QStringLiteral("开机自启已关闭"));
    if (autostart::isEnabled() && !m_config->getBool(QStringLiteral("campus.auto_login")) &&
        campus::credentialReady(campus::currentPortal(*m_config))) {
        if (QMessageBox::question(this, QStringLiteral("是否同时自动登录校园网"),
                                  QStringLiteral("已开启「开机自启奶娃工作台」。要不要同时开启「每次启动奶娃工作台时自动登录校园网一次」？"),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) == QMessageBox::Yes) {
            m_config->set(QStringLiteral("campus.auto_login"), true);
            m_config->save();
            m_loading = true;
            m_autoCheck->setChecked(true);
            m_loading = false;
            m_statusLabel->setText(QStringLiteral("已同时开启：开机时自动登录校园网"));
            Toast::notify(this, QStringLiteral("已同时开启自动登录"));
        }
    }
}
