#include "ui/clip_window.h"

#include "core/config.h"
#include "services/clip_listener.h"
#include "core/theme.h"
#include "ui/clip_actions.h"
#include "ui/toast.h"
#include "ui/page_header.h"
#include "ui/empty_state.h"

#include <QApplication>
#include <QCheckBox>
#include <QMimeData>
#include <QPixmap>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace {

QString L(const char* text)
{
    return QString::fromUtf8(text);
}

bool confirmDanger(QWidget* parent, const QString& title, const QString& text, const QString& okText)
{
    QMessageBox box(QMessageBox::Question, title, text, QMessageBox::NoButton, parent);
    QPushButton* ok = box.addButton(okText, QMessageBox::AcceptRole);
    box.addButton(L("取消"), QMessageBox::RejectRole);
    box.exec();
    return box.clickedButton() == ok;
}

QString kindLabel(const QString& kind)
{
    if (kind == QLatin1String("image")) {
        return L("图片");
    }
    if (kind == QLatin1String("files")) {
        return L("文件");
    }
    return L("文字");
}

}  // namespace

ClipWindow::ClipWindow(ClipStore* store, ClipListener* listener, QWidget* parent)
    : QWidget(parent)
    , m_store(store)
    , m_listener(listener)
{
    setWindowTitle(L("剪贴板历史"));
    setObjectName(QStringLiteral("ClipRoot"));
    setStyleSheet(QStringLiteral("QWidget#ClipRoot { background: transparent; }"));
    buildUi();
    refreshSources();
    reload();
}

void ClipWindow::adoptSettingsPanel(QWidget* panel)
{
    if (panel == nullptr) {
        return;
    }
    auto* root = m_contentLayout;
    if (root == nullptr) {
        root = qobject_cast<QVBoxLayout*>(layout());
    }
    if (root == nullptr) {
        panel->setParent(this);
        return;
    }
    panel->setParent(root->parentWidget());
    // 提醒（界面）：设置面板跟着功能页走，插在说明和工具栏之间，标题下方第一眼就能看到。
    root->insertWidget(2, panel);
}

void ClipWindow::buildUi()
{
    // 提醒（界面）：整页放在外层滚动区里，内容摘要表格可以给足高度；表格自己的竖向滚动保留。
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("ClipScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setStyleSheet(theme::style(QStringLiteral(
        "QScrollArea#ClipScroll { background: transparent; border: none; }"
        "QScrollArea#ClipScroll > QWidget { background: transparent; }"
        "QWidget#ClipContent { background: transparent; }"
        "QScrollBar:vertical { width: 14px; margin: 2px; }")));
    scroll->viewport()->setAutoFillBackground(false);

    auto* content = new QWidget(scroll);
    content->setObjectName(QStringLiteral("ClipContent"));
    auto* root = new QVBoxLayout(content);
    root->setContentsMargins(theme::PAGE_MARGIN, theme::PAGE_MARGIN_TOP,
                             theme::PAGE_MARGIN, theme::PAGE_MARGIN_BOTTOM);
    root->setSpacing(theme::SECTION_GAP);
    m_contentLayout = root;
    scroll->setWidget(content);
    outer->addWidget(scroll);

    root->addWidget(new PageHeader(
        L("剪贴板历史"),
        L("只存在本机、绝不联网；敏感内容默认只给遮罩，查看原文或复制要再确认一次。"),
        QString(), this));

    auto* toolbar = new QHBoxLayout();
    toolbar->setSpacing(8);
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(L("搜索内容、来源应用、图片里的文字…"));
    m_search->setClearButtonEnabled(true);
    m_search->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    toolbar->addWidget(m_search, 1);

    m_favOnly = new QCheckBox(L("只看收藏"), this);
    toolbar->addWidget(m_favOnly);

    m_source = new QComboBox(this);
    m_source->setMinimumWidth(140);
    m_source->addItem(L("全部来源"));
    toolbar->addWidget(m_source);

    m_kind = new QComboBox(this);
    m_kind->addItem(L("全部类型"));
    m_kind->addItem(L("文字"), QStringLiteral("text"));
    m_kind->addItem(L("图片"), QStringLiteral("image"));
    m_kind->addItem(L("文件"), QStringLiteral("files"));
    toolbar->addWidget(m_kind);

    m_time = new QComboBox(this);
    m_time->addItem(L("全部时间"), 0);
    m_time->addItem(L("今天"), 1);
    m_time->addItem(L("近 7 天"), 7);
    m_time->addItem(L("近 30 天"), 30);
    toolbar->addWidget(m_time);

    auto* refresh = new QPushButton(L("刷新"), this);
    refresh->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    toolbar->addWidget(refresh);
    root->addLayout(toolbar);

    m_table = new QTableWidget(this);
    m_table->setColumnCount(4);
    m_table->setHorizontalHeaderLabels({L("内容摘要"), L("来源应用"), L("时间"), L("收藏")});
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Fixed);
    m_table->setColumnWidth(1, 120);
    m_table->setColumnWidth(2, 112);
    m_table->setColumnWidth(3, 58);
    m_table->verticalHeader()->setVisible(false);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(true);
    m_table->setShowGrid(false);
    m_table->setWordWrap(false);
    m_table->setContextMenuPolicy(Qt::CustomContextMenu);
    m_table->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    m_table->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_table->horizontalHeader()->setMinimumHeight(38);
    m_table->verticalHeader()->setDefaultSectionSize(44);
    m_table->setMinimumHeight(560);
    m_table->setStyleSheet(theme::style(QStringLiteral(
        "QTableWidget::item { padding: 6px 8px; }"
        "QScrollBar:vertical { width: 14px; margin: 2px; }")));
    root->addWidget(m_table, 1);

    m_empty = new EmptyState(QStringLiteral("empty-search"),
                             L("还没有剪贴板记录"),
                             L("复制一段文字、一张图片或一批文件，这里会自动出现。"),
                             QString(), m_table->viewport());
    m_empty->setVisible(false);
    m_table->viewport()->installEventFilter(this);

    m_ocrPanel = new QFrame(this);
    m_ocrPanel->setObjectName(QStringLiteral("ClipOcrPanel"));
    m_ocrPanel->setStyleSheet(theme::style(QStringLiteral("QFrame#ClipOcrPanel { background: {surface}; border: 1px solid {border}; border-radius: 10px; }")));
    auto* ocrLayout = new QVBoxLayout(m_ocrPanel);
    ocrLayout->setContentsMargins(14, 10, 14, 10);
    ocrLayout->setSpacing(6);
    auto* ocrHead = new QHBoxLayout();
    auto* ocrTitle = new QLabel(L("图片文字"), m_ocrPanel);
    ocrTitle->setStyleSheet(theme::style(QStringLiteral("color: {text}; font-weight: 600;")));
    ocrHead->addWidget(ocrTitle);
    ocrHead->addStretch(1);
    m_ocrCopy = new QPushButton(L("复制文字"), m_ocrPanel);
    m_ocrCopy->setMinimumHeight(theme::BTN_HEIGHT_SM);
    m_ocrCopy->setCursor(Qt::PointingHandCursor);
    connect(m_ocrCopy, &QPushButton::clicked, this, &ClipWindow::copyOcrText);
    ocrHead->addWidget(m_ocrCopy);
    ocrLayout->addLayout(ocrHead);
    m_ocrView = new QPlainTextEdit(m_ocrPanel);
    m_ocrView->setReadOnly(true);
    m_ocrView->setMaximumHeight(84);
    m_ocrView->setFrameShape(QFrame::NoFrame);
    ocrLayout->addWidget(m_ocrView);
    m_ocrPanel->setVisible(false);
    root->addWidget(m_ocrPanel);

    auto* actions = new QHBoxLayout();
    actions->setSpacing(8);
    for (const QString& text : {L("复制"), L("打开所在文件夹"), L("查看原文")}) {
        auto* button = new QPushButton(text, this);
        button->setMinimumHeight(theme::BTN_MIN_HEIGHT);
        actions->addWidget(button);
        if (text == L("复制")) {
            connect(button, &QPushButton::clicked, this, &ClipWindow::copySelected);
        } else if (text == L("打开所在文件夹")) {
            connect(button, &QPushButton::clicked, this, &ClipWindow::openLocation);
        } else {
            m_btnView = button;
            connect(button, &QPushButton::clicked, this, &ClipWindow::viewOriginal);
        }
    }
    m_btnFav = new QPushButton(L("收藏 / 取消收藏"), this);
    m_btnPin = new QPushButton(L("置顶 / 取消置顶"), this);
    m_btnDelete = new QPushButton(L("删除选中"), this);
    for (QPushButton* button : {m_btnFav, m_btnPin, m_btnDelete}) {
        button->setMinimumHeight(theme::BTN_MIN_HEIGHT);
        actions->addWidget(button);
    }
    connect(m_btnFav, &QPushButton::clicked, this, &ClipWindow::toggleFavorite);
    connect(m_btnPin, &QPushButton::clicked, this, &ClipWindow::togglePin);
    connect(m_btnDelete, &QPushButton::clicked, this, &ClipWindow::deleteSelected);
    actions->addStretch(1);

    auto* clear = new QPushButton(L("清空历史…"), this);
    clear->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    actions->addWidget(clear);
    connect(clear, &QPushButton::clicked, this, &ClipWindow::clearHistory);

    auto* openDb = new QPushButton(L("打开数据库目录"), this);
    openDb->setMinimumHeight(theme::BTN_MIN_HEIGHT);
    actions->addWidget(openDb);
    connect(openDb, &QPushButton::clicked, this, [this] {
        if (m_store != nullptr) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(m_store->dbPath()).absolutePath()));
        }
    });
    root->addLayout(actions);

    auto* bottom = new QHBoxLayout();
    bottom->setSpacing(16);
    m_status = new QLabel(this);
    m_status->setStyleSheet(theme::style(QStringLiteral("color: {muted};")));
    bottom->addWidget(m_status, 1);
    m_stats = new QLabel(this);
    m_stats->setStyleSheet(theme::style(QStringLiteral("color: {muted}; background: {surfaceAlt}; padding: 4px 8px; border-radius: 6px;")));
    bottom->addWidget(m_stats, 0, Qt::AlignRight);
    root->addLayout(bottom);

    auto* footer = new QLabel(L("书写晴天制作 · Copyright © 2026 书写晴天 ｜ 敏感内容只做标记，不会上传。"), this);
    footer->setStyleSheet(theme::footerStyle());
    root->addWidget(footer);

    m_debounce = new QTimer(this);
    m_debounce->setSingleShot(true);
    m_debounce->setInterval(220);
    connect(m_debounce, &QTimer::timeout, this, &ClipWindow::reload);

    connect(m_search, &QLineEdit::textChanged, this, [this] { m_debounce->start(); });
    connect(m_favOnly, &QCheckBox::toggled, this, [this] { reload(); });
    connect(m_source, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] { reload(); });
    connect(m_kind, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] { reload(); });
    connect(m_time, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] { reload(); });
    connect(refresh, &QPushButton::clicked, this, [this] {
        refreshSources();
        reload();
    });
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &ClipWindow::updateButtons);
    connect(m_table, &QTableWidget::itemDoubleClicked, this, [this](QTableWidgetItem*) { copySelected(); });
    connect(m_table, &QTableWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTableWidgetItem* hit = m_table->itemAt(pos);
        if (hit != nullptr && !m_table->selectionModel()->isRowSelected(hit->row(), QModelIndex())) {
            m_table->selectRow(hit->row());
        }
        QMenu menu(this);
        menu.addAction(L("复制"), this, &ClipWindow::copySelected);
        const ClipItem contextItem = selectedItem();
        QAction* plain = menu.addAction(L("复制纯文本"));
        plain->setEnabled(contextItem.id > 0 && !contextItem.isImage() && !contextItem.isFiles());
        connect(plain, &QAction::triggered, this, &ClipWindow::copyPlainSelected);
        menu.addAction(L("收藏 / 取消收藏"), this, &ClipWindow::toggleFavorite);
        menu.addAction(L("置顶 / 取消置顶"), this, &ClipWindow::togglePin);
        menu.addAction(L("查看原文"), this, &ClipWindow::viewOriginal);
        menu.addAction(L("打开所在文件夹"), this, &ClipWindow::openLocation);
        menu.addSeparator();
        menu.addAction(L("删除选中"), this, &ClipWindow::deleteSelected);
        menu.exec(m_table->viewport()->mapToGlobal(pos));
    });
}

void ClipWindow::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    refreshSources();
    reload();
}

bool ClipWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (m_table != nullptr && m_empty != nullptr && watched == m_table->viewport()
        && event->type() == QEvent::Resize) {
        m_empty->setGeometry(m_table->viewport()->rect());
    }
    return QWidget::eventFilter(watched, event);
}

void ClipWindow::refreshSources()
{
    if (m_store == nullptr || !m_store->ok()) {
        return;
    }
    const QString current = m_source->currentData().toString();
    m_filling = true;
    m_source->clear();
    m_source->addItem(L("全部来源"));
    QVector<QPair<QString, int>> options = m_store->sourceOptions();
    std::sort(options.begin(), options.end(), [](const auto& a, const auto& b) {
        if (a.second != b.second) {
            return a.second > b.second;
        }
        return a.first < b.first;
    });
    for (const auto& pair : options) {
        const QString display = pair.first.isEmpty() ? L("未知") : pair.first;
        m_source->addItem(QStringLiteral("%1（%2）").arg(display).arg(pair.second), pair.first);
    }
    const int index = m_source->findData(current);
    m_source->setCurrentIndex(index > 0 ? index : 0);
    m_filling = false;
}

void ClipWindow::reload()
{
    if (m_filling || m_table == nullptr) {
        return;
    }
    m_table->setRowCount(0);
    if (m_store == nullptr || !m_store->ok()) {
        m_status->setText(L("剪贴板库不可用，历史无法读取。"));
        m_stats->setText(QString());
        updateButtons();
        return;
    }
    const QString keyword = m_search->text();
    const bool favOnly = m_favOnly->isChecked();
    const QString source = m_source->currentData().toString();
    const QString kind = m_kind->currentData().toString();
    const int sinceDays = m_time->currentData().toInt();

    const QVector<ClipItem> items = m_store->query(keyword, favOnly, false, source, kind, sinceDays, m_store->maxItems());
    m_table->setRowCount(items.size());
    for (int row = 0; row < items.size(); ++row) {
        const ClipItem& item = items.at(row);
        auto* summary = new QTableWidgetItem(item.summary());
        summary->setData(Qt::UserRole, QVariant::fromValue(item.id));
        summary->setToolTip(item.sensitive ? L("敏感内容，双击/复制前会再确认一次")
                                           : item.content.left(500));
        if (item.pinned) {
            summary->setText(QStringLiteral("📌 ") + summary->text());
        }
        m_table->setItem(row, 0, summary);

        auto* sourceItem = new QTableWidgetItem(item.sourceApp.isEmpty() ? L("未知") : item.sourceApp);
        sourceItem->setToolTip(QStringLiteral("%1 · %2").arg(kindLabel(item.kind), item.timeText()));
        m_table->setItem(row, 1, sourceItem);
        m_table->setItem(row, 2, new QTableWidgetItem(item.timeText()));
        auto* fav = new QTableWidgetItem(item.favorite ? QStringLiteral("★") : QString());
        fav->setTextAlignment(Qt::AlignCenter);
        if (item.favorite) {
            fav->setForeground(QColor(QStringLiteral("#E8A33A")));
        }
        m_table->setItem(row, 3, fav);
    }
    if (items.isEmpty()) {
        m_status->setText(m_store->stats().value(QStringLiteral("total")) == 0
                              ? L("还没有记录。复制一段文字、一张图片或一批文件后，这里会自动出现。")
                              : L("没有匹配的记录，换个关键词或筛选条件试试。"));
    } else {
        m_status->setText(QStringLiteral("显示 %1 条").arg(items.size()));
    }
    updateButtons();
    updateStats();
    updateEmptyState(items.isEmpty());
}

void ClipWindow::updateEmptyState(bool empty)
{
    if (m_empty == nullptr || m_table == nullptr) {
        return;
    }
    const bool noRecords = m_store == nullptr || !m_store->ok()
                          || m_store->stats().value(QStringLiteral("total")) == 0;
    m_empty->setMessage(noRecords ? L("还没有剪贴板记录") : L("没找到匹配的记录"),
                        noRecords ? L("复制一段文字、一张图片或一批文件，这里会自动出现。")
                                  : L("换个关键词或筛选条件试试。"));
    m_empty->setGeometry(m_table->viewport()->rect());
    m_empty->setVisible(empty);
}

void ClipWindow::updateStats()
{
    if (m_stats == nullptr || m_store == nullptr || !m_store->ok()) {
        return;
    }
    const QHash<QString, qint64> stats = m_store->stats();
    const double mb = stats.value(QStringLiteral("db_bytes")) / 1024.0 / 1024.0;
    m_stats->setText(QStringLiteral("共 %1 / 上限 %2 条 · 收藏 %3 · 敏感 %4 · 库 %5 MB")
                         .arg(stats.value(QStringLiteral("total")))
                         .arg(stats.value(QStringLiteral("max_items")))
                         .arg(stats.value(QStringLiteral("favorites")))
                         .arg(stats.value(QStringLiteral("sensitive")))
                         .arg(mb, 0, 'f', 1));
}

QVector<qint64> ClipWindow::selectedIds() const
{
    QVector<qint64> ids;
    if (m_table == nullptr) {
        return ids;
    }
    for (const QModelIndex& index : m_table->selectionModel()->selectedRows()) {
        const QTableWidgetItem* item = m_table->item(index.row(), 0);
        if (item != nullptr) {
            const qint64 id = item->data(Qt::UserRole).toLongLong();
            if (id > 0) {
                ids << id;
            }
        }
    }
    return ids;
}

ClipItem ClipWindow::selectedItem() const
{
    const QVector<qint64> ids = selectedIds();
    if (ids.isEmpty() || m_store == nullptr) {
        return ClipItem();
    }
    return m_store->item(ids.first());
}

void ClipWindow::updateButtons()
{
    const int count = selectedIds().size();
    const bool one = count == 1;
    if (m_btnView != nullptr) {
        m_btnView->setEnabled(one);
    }
    if (m_btnFav != nullptr) {
        m_btnFav->setEnabled(count > 0);
    }
    if (m_btnPin != nullptr) {
        m_btnPin->setEnabled(one);
    }
    if (m_btnDelete != nullptr) {
        m_btnDelete->setEnabled(count > 0);
    }
    if (count > 0 && m_status != nullptr) {
        m_status->setText(QStringLiteral("已选 %1 项").arg(count));
    }
    updateOcrPanel();
}

void ClipWindow::updateOcrPanel()
{
    if (m_ocrPanel == nullptr || m_ocrView == nullptr || m_store == nullptr) {
        return;
    }
    const QVector<qint64> ids = selectedIds();
    const ClipItem item = ids.size() == 1 ? m_store->item(ids.first()) : ClipItem();
    const bool image = item.id > 0 && item.isImage();
    m_ocrPanel->setVisible(image);
    if (!image) {
        return;
    }
    if (item.ocrText.isEmpty()) {
        m_ocrView->setPlainText(L("这张图里没识别到文字"));
    } else {
        m_ocrView->setPlainText(item.ocrText);
    }
    m_ocrCopy->setEnabled(!item.ocrText.isEmpty());
}

void ClipWindow::copyOcrText()
{
    const QVector<qint64> ids = selectedIds();
    if (ids.size() != 1 || m_store == nullptr) {
        return;
    }
    const ClipItem item = m_store->item(ids.first());
    if (item.ocrText.isEmpty()) {
        return;
    }
    if (m_listener != nullptr) {
        m_listener->markSelfWrite(item.ocrText);
    }
    QApplication::clipboard()->setText(item.ocrText);
    m_status->setText(L("图片里的文字已复制。"));
}

void ClipWindow::copySelected()
{
    const ClipItem item = selectedItem();
    if (item.id == 0) {
        return;
    }
    QString message;
    if (!clip_actions::copyToClipboard(item, m_listener, this, &message)) {
        if (!message.isEmpty()) {
            m_status->setText(message);
        }
        return;
    }
    m_status->setText(message.isEmpty() ? L("已复制到剪贴板。") : message);
}

void ClipWindow::copyPlainSelected()
{
    const ClipItem item = selectedItem();
    if (item.id == 0) {
        return;
    }
    QString message;
    if (!clip_actions::copyPlainText(item, m_listener, this, &message)) {
        if (!message.isEmpty()) {
            m_status->setText(message);
        }
        return;
    }
    m_status->setText(message);
    Toast::notify(this, message, Toast::Success, 2200);
}

void ClipWindow::toggleFavorite()
{
    bool last = false;
    for (qint64 id : selectedIds()) {
        m_store->toggleFavorite(id, &last);
    }
    reload();
}

void ClipWindow::togglePin()
{
    const QVector<qint64> ids = selectedIds();
    if (ids.isEmpty()) {
        return;
    }
    bool last = false;
    m_store->togglePin(ids.first(), &last);
    reload();
}

void ClipWindow::deleteSelected()
{
    const QVector<qint64> ids = selectedIds();
    if (ids.isEmpty()) {
        return;
    }
    if (!confirmDanger(this, L("删除剪贴板记录"),
                       QStringLiteral("删除选中的 %1 条记录？图片文件也会一起删掉，删了就找不回来。").arg(ids.size()),
                       L("删除"))) {
        return;
    }
    const int removed = m_store->deleteMany(ids);
    m_status->setText(QStringLiteral("已删除 %1 条。").arg(removed));
    reload();
}

void ClipWindow::viewOriginal()
{
    const ClipItem item = selectedItem();
    if (item.id == 0) {
        return;
    }
    if (item.isImage()) {
        previewImage(item);
        return;
    }
    if (item.sensitive
        && !confirmDanger(this, L("查看敏感原文"),
                          L("这条内容被标记为敏感，确认在窗口里查看完整原文吗？"), L("查看"))) {
        return;
    }
    showText(item);
}

void ClipWindow::previewImage(const ClipItem& item)
{
    QImage image(item.imagePath);
    if (image.isNull()) {
        m_status->setText(L("图片文件已经找不到了。"));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(L("图片预览"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* label = new QLabel(&dialog);
    label->setPixmap(QPixmap::fromImage(image).scaled(820, 620, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    layout->addWidget(label);
    auto* info = new QLabel(QStringLiteral("%1×%2 · %3").arg(image.width()).arg(image.height()).arg(item.sourceApp), &dialog);
    info->setStyleSheet(theme::style(QStringLiteral("color: {muted};")));
    layout->addWidget(info);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.exec();
}

void ClipWindow::showText(const ClipItem& item)
{
    QDialog dialog(this);
    dialog.setWindowTitle(item.isFiles() ? L("文件列表") : L("原文"));
    dialog.resize(720, 520);
    auto* layout = new QVBoxLayout(&dialog);
    auto* editor = new QPlainTextEdit(&dialog);
    editor->setReadOnly(true);
    if (item.isFiles()) {
        editor->setPlainText(item.files().join(QLatin1Char('\n')));
    } else {
        editor->setPlainText(item.content);
    }
    layout->addWidget(editor, 1);
    auto* info = new QLabel(QStringLiteral("%1 · %2 · %3 字%4")
                                .arg(item.sourceApp, item.timeText())
                                .arg(item.charLen)
                                .arg(item.sensitive ? L(" · 敏感内容") : QString()),
                            &dialog);
    info->setStyleSheet(theme::style(QStringLiteral("color: {muted};")));
    layout->addWidget(info);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.exec();
}

void ClipWindow::openLocation()
{
    const ClipItem item = selectedItem();
    if (item.id == 0) {
        return;
    }
    if (item.isImage()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(item.imagePath).absolutePath()));
        return;
    }
    if (item.isFiles() && !item.files().isEmpty()) {
        const QString first = item.files().first();
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(first).absolutePath()));
        return;
    }
    if (m_store != nullptr) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(m_store->dbPath()).absolutePath()));
    }
}

void ClipWindow::clearHistory()
{
    if (m_store == nullptr) {
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(L("清空剪贴板历史"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* text = new QLabel(L("会删除全部记录并把图片文件一起清掉，删了就找不回来。"), &dialog);
    text->setWordWrap(true);
    layout->addWidget(text);
    auto* keepFav = new QCheckBox(L("保留收藏项"), &dialog);
    keepFav->setChecked(true);
    auto* keepPin = new QCheckBox(L("保留置顶项"), &dialog);
    keepPin->setChecked(true);
    layout->addWidget(keepFav);
    layout->addWidget(keepPin);
    auto* buttons = new QHBoxLayout();
    buttons->addStretch(1);
    auto* cancel = new QPushButton(L("取消"), &dialog);
    auto* ok = new QPushButton(L("清空"), &dialog);
    buttons->addWidget(cancel);
    buttons->addWidget(ok);
    layout->addLayout(buttons);
    connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    connect(ok, &QPushButton::clicked, &dialog, &QDialog::accept);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const int removed = m_store->clearAll(!keepFav->isChecked(), !keepPin->isChecked());
    m_status->setText(QStringLiteral("已清空 %1 条记录。").arg(removed));
    reload();
}
