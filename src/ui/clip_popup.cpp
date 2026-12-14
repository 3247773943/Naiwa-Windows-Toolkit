#include "ui/clip_popup.h"

#include "core/clip_store.h"
#include "core/theme.h"
#include "services/clip_listener.h"
#include "ui/clip_actions.h"
#include "ui/toast.h"

#include "core/log.h"

#include <QCursor>
#include <QDir>
#include <QEvent>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QMenu>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QScreen>
#include <QShortcut>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QVBoxLayout>

#include <windows.h>

ClipPopup::ClipPopup(ClipStore* store, ClipListener* listener, QWidget* parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint
                    | Qt::WindowStaysOnTopHint)
    , m_store(store)
    , m_listener(listener) {
    setObjectName(QStringLiteral("ClipPopup"));
    setAttribute(Qt::WA_TranslucentBackground);
    resize(480, 520);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(1, 1, 1, 1);
    auto* panel = new QFrame(this);
    panel->setObjectName(QStringLiteral("ClipPopupPanel"));
    outer->addWidget(panel);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(16, 14, 16, 12);
    layout->setSpacing(10);

    // 提醒（界面）：标题条当拖动把手，按住空白处就能把小窗挪走，不依赖系统标题栏。
    m_dragHandle = new QWidget(panel);
    m_dragHandle->setObjectName(QStringLiteral("PopupHeader"));
    m_dragHandle->setCursor(Qt::SizeAllCursor);
    m_dragHandle->installEventFilter(this);
    auto* header = new QHBoxLayout(m_dragHandle);
    header->setContentsMargins(0, 0, 0, 0);
    header->setSpacing(8);
    auto* title = new QLabel(QStringLiteral("小剪切板"), m_dragHandle);
    title->setObjectName(QStringLiteral("PopupTitle"));
    title->setAttribute(Qt::WA_TransparentForMouseEvents);
    header->addWidget(title);
    auto* hint = new QLabel(QStringLiteral("最近 20 条 · 双击复制 · 可拖动"), m_dragHandle);
    hint->setObjectName(QStringLiteral("PopupHint"));
    hint->setAttribute(Qt::WA_TransparentForMouseEvents);
    header->addWidget(hint);
    header->addStretch();
    layout->addWidget(m_dragHandle);

    m_table = new QTableWidget(0, 3, panel);
    m_table->setHorizontalHeaderLabels({QStringLiteral("内容摘要"), QStringLiteral("来源"), QStringLiteral("时间")});
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setShowGrid(false);
    m_table->setWordWrap(false);
    m_table->setFocusPolicy(Qt::StrongFocus);
    m_table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_table->verticalHeader()->setDefaultSectionSize(38);
    layout->addWidget(m_table, 1);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    m_copyButton = new QPushButton(QStringLiteral("复制选中"), panel);
    m_copyButton->setObjectName(QStringLiteral("Primary"));
    m_copyButton->setCursor(Qt::PointingHandCursor);
    buttons->addWidget(m_copyButton);
    m_pasteButton = new QPushButton(QStringLiteral("纯文本粘贴"), panel);
    m_pasteButton->setObjectName(QStringLiteral("Ghost"));
    m_pasteButton->setCursor(Qt::PointingHandCursor);
    buttons->addWidget(m_pasteButton);
    auto* openButton = new QPushButton(QStringLiteral("打开完整剪贴板"), panel);
    openButton->setObjectName(QStringLiteral("Ghost"));
    openButton->setCursor(Qt::PointingHandCursor);
    buttons->addWidget(openButton);
    buttons->addStretch();
    auto* closeButton = new QPushButton(QStringLiteral("关闭"), panel);
    closeButton->setObjectName(QStringLiteral("Ghost"));
    closeButton->setCursor(Qt::PointingHandCursor);
    buttons->addWidget(closeButton);
    layout->addLayout(buttons);

    m_status = new QLabel(panel);
    m_status->setObjectName(QStringLiteral("PopupHint"));
    layout->addWidget(m_status);

    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int, int) { copyCurrent(); });
    connect(m_table, &QTableWidget::cellActivated, this, [this](int, int) { copyCurrent(); });
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &ClipPopup::updateButtons);
    connect(m_copyButton, &QPushButton::clicked, this, &ClipPopup::copyCurrent);
    connect(m_pasteButton, &QPushButton::clicked, this, &ClipPopup::pasteCurrent);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_table, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTableWidgetItem* hit = m_table->itemAt(pos);
        if (hit != nullptr) {
            m_table->selectRow(hit->row());
        }
        const int row = m_table->currentRow();
        const bool text = row >= 0 && row < m_items.size() && !m_items.at(row).isImage()
                          && !m_items.at(row).isFiles();
        QMenu menu(this);
        QAction* copy = menu.addAction(QStringLiteral("复制选中"));
        copy->setEnabled(row >= 0 && row < m_items.size());
        QAction* plain = menu.addAction(QStringLiteral("纯文本粘贴"));
        plain->setEnabled(m_plainPasteEnabled && text);
        QAction* chosen = menu.exec(m_table->viewport()->mapToGlobal(pos));
        if (chosen == copy) {
            copyCurrent();
        } else if (chosen == plain) {
            pasteCurrent();
        }
    });
    connect(openButton, &QPushButton::clicked, this, [this] {
        hide();
        emit openFullRequested();
    });
    connect(closeButton, &QPushButton::clicked, this, &QWidget::hide);
    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, this, &QWidget::hide);
}

void ClipPopup::setPositionMode(const QString& mode) {
    m_positionMode = mode == QStringLiteral("bottom-right") ? mode : QStringLiteral("mouse");
}

bool ClipPopup::eventFilter(QObject* watched, QEvent* event) {
    if (watched != m_dragHandle) {
        return QWidget::eventFilter(watched, event);
    }
    if (event->type() == QEvent::MouseButtonPress) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton) {
            m_dragging = true;
            m_dragOffset = mouse->globalPosition().toPoint() - frameGeometry().topLeft();
            return true;
        }
    } else if (event->type() == QEvent::MouseMove) {
        if (m_dragging) {
            auto* mouse = static_cast<QMouseEvent*>(event);
            move(mouse->globalPosition().toPoint() - m_dragOffset);
            return true;
        }
    } else if (event->type() == QEvent::MouseButtonRelease) {
        if (m_dragging) {
            m_dragging = false;
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void ClipPopup::popupNearCursor() {
    reload();
#ifdef Q_OS_WIN
    if (!isVisible()) {
        m_targetWindow = reinterpret_cast<quintptr>(GetForegroundWindow());
    }
#endif
    const QPoint cursor = QCursor::pos();
    QScreen* screen = QGuiApplication::screenAt(cursor);
    if (screen == nullptr) {
        screen = QGuiApplication::primaryScreen();
    }
    if (screen != nullptr) {
        const QRect area = screen->availableGeometry();
        int x = 0;
        int y = 0;
        if (m_positionMode == QStringLiteral("bottom-right")) {
            // 右下角留一点边距，不贴着任务栏。
            x = area.right() - width() - 24;
            y = area.bottom() - height() - 24;
        } else {
            x = cursor.x() + 10;
            y = cursor.y() + 10;
        }
        if (x + width() > area.right()) {
            x = area.right() - width() - 8;
        }
        if (y + height() > area.bottom()) {
            y = area.bottom() - height() - 8;
        }
        x = qMax(area.left() + 8, x);
        y = qMax(area.top() + 8, y);
        move(x, y);
    }
    show();
#ifdef Q_OS_WIN
    // 提醒（Qt）：从托盘/全局快捷键召唤时应用可能不在前台，直接让原生窗口置顶并显示，避免只置 Qt 标志却不映射。
    SetWindowPos(reinterpret_cast<HWND>(winId()), HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW | SWP_NOACTIVATE);
#endif
    raise();
    activateWindow();
    m_table->setFocus();
}

void ClipPopup::reload() {
    m_items = m_store->query(QString(), false, false, QString(), QString(), 0, 20);
    m_table->setRowCount(0);
    m_table->setRowCount(m_items.size());
    for (int row = 0; row < m_items.size(); ++row) {
        const ClipItem& item = m_items.at(row);
        auto* summary = new QTableWidgetItem(item.summary());
        summary->setData(Qt::UserRole, item.id);
        if (!item.sensitive) {
            summary->setToolTip(item.content.left(600));
        }
        auto* source = new QTableWidgetItem(item.sourceApp.isEmpty() ? QStringLiteral("未知") : item.sourceApp);
        auto* time = new QTableWidgetItem(item.timeText());
        m_table->setItem(row, 0, summary);
        m_table->setItem(row, 1, source);
        m_table->setItem(row, 2, time);
    }
    if (!m_items.isEmpty()) {
        m_table->selectRow(0);
    }
    m_status->setText(m_items.isEmpty()
                          ? QStringLiteral("还没有剪贴板记录。复制点什么就会出现在这里。")
                          : QStringLiteral("显示最近 %1 条；内容只在本机。").arg(m_items.size()));
    updateButtons();
}

void ClipPopup::setPlainPasteEnabled(bool enabled) {
    m_plainPasteEnabled = enabled;
    if (m_pasteButton != nullptr) {
        m_pasteButton->setVisible(enabled);
    }
}

void ClipPopup::updateButtons() {
    const bool hasSelection = m_table->currentRow() >= 0 && m_table->currentRow() < m_items.size();
    if (m_copyButton != nullptr) {
        m_copyButton->setEnabled(hasSelection);
    }
    if (m_pasteButton != nullptr) {
        bool text = false;
        if (hasSelection) {
            const ClipItem& item = m_items.at(m_table->currentRow());
            text = !item.isImage() && !item.isFiles();
        }
        m_pasteButton->setVisible(m_plainPasteEnabled);
        m_pasteButton->setEnabled(text);
    }
}

void ClipPopup::copyCurrent() {
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_items.size()) {
        return;
    }
    QString message;
    QWidget* host = parentWidget();
    if (!clip_actions::copyToClipboard(m_items.at(row), m_listener, this, &message)) {
        m_status->setText(message);
        if (host != nullptr && host->isVisible()) {
            Toast::notify(host, message, Toast::Warning, 3000);
        }
        return;
    }
    hide();
    if (host != nullptr && host->isVisible()) {
        Toast::notify(host, message.isEmpty() ? QStringLiteral("已复制到剪贴板。") : message,
                      Toast::Success, 2400);
    }
}

void ClipPopup::pasteCurrent() {
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_items.size()) {
        return;
    }
    bool pasted = false;
    QString message;
    if (!clip_actions::pastePlainText(m_items.at(row), m_listener, this, m_targetWindow, &pasted, &message)) {
        m_status->setText(message);
        return;
    }
    hide();
    QWidget* host = parentWidget();
    if (host != nullptr && host->isVisible()) {
        Toast::notify(host, message, pasted ? Toast::Success : Toast::Warning, 3200);
    } else {
        m_status->setText(message);
    }
}

void ClipPopup::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    m_canAutoHide = false;
    reload();
    QTimer::singleShot(0, this, [this] {
        m_table->setFocus();
        if (m_table->rowCount() > 0) {
            m_table->selectRow(0);
        }
    });
    // 备忘：刚弹出时先别急着按“失活=收起”处理，等窗口真正抢到焦点再开启。
    QTimer::singleShot(220, this, [this] {
        if (!isActiveWindow()) {
            hide();
            return;
        }
        m_canAutoHide = true;
    });
}

void ClipPopup::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::ActivationChange && m_canAutoHide && isVisible() && !isActiveWindow()) {
        hide();
    }
}

void ClipPopup::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        hide();
        return;
    }
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        copyCurrent();
        return;
    }
    QWidget::keyPressEvent(event);
}
