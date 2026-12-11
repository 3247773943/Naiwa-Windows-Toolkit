// 备忘：窗口里不直接发网络请求；所有耗时操作丢 QtConcurrent，回调只改控件。
#include "ui/campus_window.h"

#include "core/autostart.h"
#include "core/config.h"
#include "ui/theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QFile>
#include <QFrame>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QGuiApplication>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScreen>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent>

CampusWindow::CampusWindow(Config* config, QWidget* parent) : QWidget(parent), m_config(config) {
    setWindowTitle(QStringLiteral("书写晴天 · 连接校园网"));
    QRect available = QGuiApplication::primaryScreen()->availableGeometry();
    resize(qMin(980, qMax(640, available.width() - 60)),
           qMin(780, qMax(520, available.height() - 80)));
    setStyleSheet(theme::style("background: {bg};"));
    buildUi();

    m_connectWatcher = new QFutureWatcher<campus::LoginResult>(this);
    connect(m_connectWatcher, &QFutureWatcher<campus::LoginResult>::finished, this, [this] {
        const campus::LoginResult result = m_connectWatcher->result();
        setBusy(false);
        m_noteLabel->setText((result.ok ? QStringLiteral("登录成功：") : QStringLiteral("登录失败：")) + result.message);
        m_statusLabel->setText((result.ok ? QStringLiteral("校园网连接成功：") : QStringLiteral("校园网连接失败：")) + result.message);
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

QFrame* CampusWindow::makeCard(const QString& title, QGridLayout** gridOut) {
    auto* card = new QFrame(this);
    card->setObjectName(QStringLiteral("Card"));
    card->setStyleSheet(theme::cardStyle());
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(8);
    auto* head = new QLabel(title, card);
    head->setStyleSheet(theme::sectionStyle());
    layout->addWidget(head);
    auto* grid = new QGridLayout();
    grid->setColumnStretch(1, 1);
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(6);
    layout->addLayout(grid);
    if (gridOut != nullptr) *gridOut = grid;
    return card;
}

void CampusWindow::addRow(QGridLayout* grid, int row, const QString& label, QWidget* widget,
                          const QString& note) {
    auto* title = new QLabel(label, widget->parentWidget());
    grid->addWidget(title, row, 0);
    grid->addWidget(widget, row, 1);
    if (!note.isEmpty()) widget->setToolTip(note);
}

void CampusWindow::buildUi() {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(20, 16, 20, 14);
    outer->setSpacing(12);

    auto* title = new QLabel(QStringLiteral("书写晴天 · 连接校园网"), this);
    title->setStyleSheet(theme::titleStyle());
    outer->addWidget(title);
    auto* subtitle = new QLabel(
        QStringLiteral("账号密码只保存在本机，只会发给你选定的学校认证门户；日志里不记录密码。"
                       "发布包默认不带任何账号密码，需要你自己填写。"), this);
    subtitle->setWordWrap(true);
    subtitle->setStyleSheet(theme::subtitleStyle());
    outer->addWidget(subtitle);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; border: none; }"));
    auto* page = new QWidget(scroll);
    auto* pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(0, 0, 0, 0);
    pageLayout->setSpacing(12);

    QGridLayout* statusGrid = nullptr;
    auto* statusCard = makeCard(QStringLiteral("状态"), &statusGrid);
    m_wifiLabel = new QLabel(QStringLiteral("当前 WiFi：读取中…"), statusCard);
    m_authLabel = new QLabel(QStringLiteral("认证状态：读取中…（可点「测试网络」检测）"), statusCard);
    m_lastLabel = new QLabel(QStringLiteral("上次尝试：读取中…"), statusCard);
    for (QLabel* label : {m_wifiLabel, m_authLabel, m_lastLabel}) label->setWordWrap(true);
    statusGrid->addWidget(m_wifiLabel, 0, 0, 1, 2);
    statusGrid->addWidget(m_authLabel, 1, 0, 1, 2);
    statusGrid->addWidget(m_lastLabel, 2, 0, 1, 2);
    m_logView = new QPlainTextEdit(statusCard);
    m_logView->setReadOnly(true);
    m_logView->setFixedHeight(76);
    m_logView->setStyleSheet(theme::style("background: {alt}; border: 1px solid {border}; font-size: 11px;"));
    statusGrid->addWidget(m_logView, 3, 0, 1, 2);
    auto* statusButtons = new QHBoxLayout();
    m_connectButton = new QPushButton(QStringLiteral("一键连接"), statusCard);
    m_connectButton->setDefault(true);
    m_testButton = new QPushButton(QStringLiteral("测试网络"), statusCard);
    auto* openLogButton = new QPushButton(QStringLiteral("打开日志"), statusCard);
    auto* clearLogButton = new QPushButton(QStringLiteral("清空日志"), statusCard);
    for (QPushButton* button : {m_connectButton, m_testButton, openLogButton, clearLogButton}) {
        button->setMinimumHeight(theme::BTN_MIN_HEIGHT);
        statusButtons->addWidget(button);
    }
    statusButtons->addStretch(1);
    statusGrid->addLayout(statusButtons, 4, 0, 1, 2);
    m_noteLabel = new QLabel(QString(), statusCard);
    m_noteLabel->setWordWrap(true);
    m_noteLabel->setStyleSheet(theme::style("color: {muted}; font-size: 11px;"));
    statusGrid->addWidget(m_noteLabel, 5, 0, 1, 2);
    pageLayout->addWidget(statusCard);

    QGridLayout* configGrid = nullptr;
    auto* configCard = makeCard(QStringLiteral("校园网账号"), &configGrid);
    auto* portalRow = new QHBoxLayout();
    m_portalCombo = new QComboBox(configCard);
    m_portalCombo->setMinimumWidth(240);
    portalRow->addWidget(m_portalCombo, 1);
    auto* addButton = new QPushButton(QStringLiteral("添加门户"), configCard);
    auto* editButton = new QPushButton(QStringLiteral("编辑"), configCard);
    auto* delButton = new QPushButton(QStringLiteral("删除"), configCard);
    for (QPushButton* button : {addButton, editButton, delButton}) {
        button->setMinimumHeight(theme::BTN_MIN_HEIGHT);
        portalRow->addWidget(button);
    }
    configGrid->addWidget(new QLabel(QStringLiteral("门户"), configCard), 0, 0);
    auto* portalWrap = new QWidget(configCard);
    portalWrap->setLayout(portalRow);
    configGrid->addWidget(portalWrap, 0, 1);

    m_nameEdit = new QLineEdit(configCard);
    m_baseEdit = new QLineEdit(configCard);
    m_accountEdit = new QLineEdit(configCard);
    m_passwordEdit = new QLineEdit(configCard);
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    m_ssidEdit = new QLineEdit(configCard);
    addRow(configGrid, 2, QStringLiteral("门户名称"), m_nameEdit);
    addRow(configGrid, 3, QStringLiteral("门户地址"), m_baseEdit,
           QStringLiteral("内置学校已填好；其它学校可自己添加（认证入口固定为 /api/portal/webauth）。"));
    addRow(configGrid, 4, QStringLiteral("账号"), m_accountEdit);
    addRow(configGrid, 5, QStringLiteral("密码"), m_passwordEdit);
    addRow(configGrid, 6, QStringLiteral("WiFi 名称"), m_ssidEdit,
           QStringLiteral("留空 = 不主动切换；填了会切到它（开放网络，没保存过会自动创建系统配置）。"));
    auto* hint = new QLabel(QStringLiteral("提示：内置学校已填好；其它学校可自己添加。WiFi 名称留空 = 用当前已连接的 WiFi。"), configCard);
    hint->setWordWrap(true);
    hint->setStyleSheet(theme::style("color: {faint}; font-size: 11px;"));
    configGrid->addWidget(hint, 7, 0, 1, 2);
    auto* saveRow = new QHBoxLayout();
    m_saveButton = new QPushButton(QStringLiteral("保存账号设置"), configCard);
    m_saveButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_storageButton = new QPushButton(QStringLiteral("当前：明文存储"), configCard);
    m_storageButton->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    m_storageButton->setToolTip(QStringLiteral("在「明文」与「DPAPI 加密（仅本机当前 Windows 用户可解）」之间切换"));
    saveRow->addWidget(m_saveButton);
    saveRow->addWidget(m_storageButton);
    saveRow->addStretch(1);
    configGrid->addLayout(saveRow, 8, 0, 1, 2);
    pageLayout->addWidget(configCard);

    QGridLayout* optionGrid = nullptr;
    auto* optionCard = makeCard(QStringLiteral("开机与自启"), &optionGrid);
    m_autoCheck = new QCheckBox(QStringLiteral("每次启动加速球时自动登录校园网一次（不复查）"), optionCard);
    m_startupCheck = new QCheckBox(QStringLiteral("随 Windows 开机启动加速球（与「设置 → 启动」同一个开关）"), optionCard);
    optionGrid->addWidget(m_autoCheck, 0, 0, 1, 2);
    optionGrid->addWidget(m_startupCheck, 1, 0, 1, 2);
    m_autoNote = new QLabel(QString(), optionCard);
    m_autoNote->setWordWrap(true);
    m_autoNote->setStyleSheet(theme::style("color: {faint}; font-size: 11px;"));
    optionGrid->addWidget(m_autoNote, 2, 0, 1, 2);
    pageLayout->addWidget(optionCard);
    pageLayout->addStretch(1);

    scroll->setWidget(page);
    outer->addWidget(scroll, 1);
    m_statusLabel = new QLabel(QString(), this);
    m_statusLabel->setWordWrap(true);
    m_statusLabel->setStyleSheet(theme::style("color: {success}; font-size: 12px;"));
    outer->addWidget(m_statusLabel);
    auto* footer = new QLabel(QStringLiteral("书写晴天制作 · Copyright © 2026 书写晴天　｜　加速球 v1.1.0.0"), this);
    footer->setStyleSheet(theme::footerStyle());
    outer->addWidget(footer);

    connect(m_portalCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &CampusWindow::onPortalChanged);
    connect(addButton, &QPushButton::clicked, this, &CampusWindow::addPortal);
    connect(editButton, &QPushButton::clicked, this, &CampusWindow::editPortal);
    connect(delButton, &QPushButton::clicked, this, &CampusWindow::deletePortal);
    connect(m_saveButton, &QPushButton::clicked, this, [this] { save(false); });
    connect(m_storageButton, &QPushButton::clicked, this, &CampusWindow::toggleStorage);
    connect(m_connectButton, &QPushButton::clicked, this, &CampusWindow::connectNow);
    connect(m_testButton, &QPushButton::clicked, this, &CampusWindow::testNetwork);
    connect(openLogButton, &QPushButton::clicked, this, &CampusWindow::openLog);
    connect(clearLogButton, &QPushButton::clicked, this, &CampusWindow::clearLog);
    connect(m_autoCheck, &QCheckBox::toggled, this, &CampusWindow::onAutoToggled);
    connect(m_startupCheck, &QCheckBox::toggled, this, &CampusWindow::onStartupToggled);
}

void CampusWindow::reload() {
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

void CampusWindow::loadPortal(const campus::Portal& portal) {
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
    const bool ready = campus::credentialReady(portal);
    m_autoCheck->setEnabled(ready);
    m_autoNote->setText(ready
                            ? QStringLiteral("自动登录只在加速球启动时尝试一次；需要「随 Windows 开机启动」配合，才能真正做到开机自动连校园网。")
                            : QStringLiteral("填好账号和密码后才能开启「自动登录」（发布包默认不带任何账号密码）。"));
    m_loading = false;
}

bool CampusWindow::save(bool silent) {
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
    const int comboIndex = m_portalCombo->findData(id);
    if (comboIndex >= 0) m_portalCombo->setItemText(comboIndex, name);
    if (!silent) {
        m_statusLabel->setText(QStringLiteral("校园网设置已保存（%1）").arg(name));
        m_noteLabel->setText(QStringLiteral("已保存。点「一键连接」可立即验证账号密码。"));
    }
    loadPortal(campus::currentPortal(*m_config));
    return true;
}

void CampusWindow::setBusy(bool busy) {
    m_busy = busy;
    m_connectButton->setEnabled(!busy);
    m_testButton->setEnabled(!busy);
}

void CampusWindow::refreshStatus() {
    if (m_refreshWatcher->isRunning()) return;
    m_refreshWatcher->setFuture(QtConcurrent::run([this] {
        QJsonObject data;
        const campus::WifiStatus wifi = campus::wifiStatus();
        data.insert(QStringLiteral("ssid"), wifi.ssid);
        data.insert(QStringLiteral("last"), campus::lastResult(*m_config));
        QJsonArray logs;
        for (const QString& line : campus::readLog(12)) logs.append(line);
        data.insert(QStringLiteral("log"), logs);
        data.insert(QStringLiteral("startup"), autostart::isEnabled());
        return data;
    }));
}

void CampusWindow::connectNow() {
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
    setBusy(true);
    m_noteLabel->setText(QStringLiteral("正在连接：连接 WiFi → 检测网络 → 登录…"));
    m_connectWatcher->setFuture(QtConcurrent::run([this] {
        return campus::runOnce(m_config, true, [this](const QString& text) {
            QMetaObject::invokeMethod(this, [this, text] {
                m_noteLabel->setText(text);
                m_statusLabel->setText(text);
            }, Qt::QueuedConnection);
        });
    }));
}

void CampusWindow::testNetwork() {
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

void CampusWindow::openLog() {
    QDir().mkpath(QFileInfo(campus::logPath()).absolutePath());
    QFile file(campus::logPath());
    file.open(QIODevice::WriteOnly | QIODevice::Append);
    file.close();
    QDesktopServices::openUrl(QUrl::fromLocalFile(campus::logPath()));
}

void CampusWindow::clearLog() {
    if (QMessageBox::question(this, QStringLiteral("清空校园网日志"),
                              QStringLiteral("确定清空校园网日志吗？只删日志文件，不影响账号设置。"),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) return;
    campus::clearLog();
    m_noteLabel->setText(QStringLiteral("日志已清空"));
    refreshStatus();
}

void CampusWindow::addPortal() {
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
    reload();
    const int index = m_portalCombo->findData(portal.id);
    if (index >= 0) m_portalCombo->setCurrentIndex(index);
    m_statusLabel->setText(QStringLiteral("已添加门户：%1").arg(name));
}

void CampusWindow::editPortal() {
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
    reload();
    m_statusLabel->setText(QStringLiteral("门户已更新"));
}

void CampusWindow::deletePortal() {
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
    reload();
    m_statusLabel->setText(QStringLiteral("门户已删除"));
}

void CampusWindow::toggleStorage() {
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
    } else {
        QMessageBox::warning(this, QStringLiteral("切换失败"), QStringLiteral("存储方式没改成，详见日志。"));
    }
}

void CampusWindow::onPortalChanged(int index) {
    Q_UNUSED(index);
    if (m_loading) return;
    const QString id = m_portalCombo->currentData().toString();
    if (id.isEmpty()) return;
    save(true);
    campus::selectPortal(m_config, id);
    loadPortal(campus::currentPortal(*m_config));
}

void CampusWindow::onAutoToggled(bool checked) {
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
    m_statusLabel->setText(checked ? QStringLiteral("校园网自动登录已开启") : QStringLiteral("校园网自动登录已关闭"));
    m_autoNote->setText(checked
                            ? QStringLiteral("开机自动登录已开启：加速球每次启动时尝试一次（需要同时开启开机自启才能真正随开机运行）。")
                            : QStringLiteral("自动登录已关闭；仍可随时点「一键连接」。"));
}

void CampusWindow::onStartupToggled(bool checked) {
    if (m_loading) return;
    if (!autostart::setEnabled(checked)) {
        QMessageBox::warning(this, QStringLiteral("设置失败"), QStringLiteral("开机自启写入注册表失败，详见日志。"));
    }
    m_loading = true;
    m_startupCheck->setChecked(autostart::isEnabled());
    m_loading = false;
    m_statusLabel->setText(autostart::isEnabled() ? QStringLiteral("开机自启已开启") : QStringLiteral("开机自启已关闭"));
    if (autostart::isEnabled() && !m_config->getBool(QStringLiteral("campus.auto_login")) &&
        campus::credentialReady(campus::currentPortal(*m_config))) {
        if (QMessageBox::question(this, QStringLiteral("是否同时自动登录校园网"),
                                  QStringLiteral("已开启「开机自启加速球」。要不要同时开启「每次启动加速球时自动登录校园网一次」？"),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) == QMessageBox::Yes) {
            m_config->set(QStringLiteral("campus.auto_login"), true);
            m_loading = true;
            m_autoCheck->setChecked(true);
            m_loading = false;
            m_statusLabel->setText(QStringLiteral("已同时开启：开机时自动登录校园网"));
        }
    }
}
