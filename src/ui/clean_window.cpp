// 备忘：窗口里所有「删除」都只是把选中项交给 clean_exec，安全判断一律不在这里重新实现。
// 提醒（Qt）：QFutureWatcher 的回调已经在主线程，可以直接碰控件；工作线程里只许算，不碰界面。
#include "ui/clean_window.h"

#include "core/clean_rules.h"
#include "core/config.h"
#include "core/ignore_list.h"
#include "core/log.h"
#include "core/paths.h"
#include "core/version.h"
#include "ui/brand.h"
#include "ui/page_header.h"
#include "ui/empty_state.h"
#include "ui/nav_icon.h"
#include "ui/toast.h"
#include "core/theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QAction>
#include <QMenu>
#include <QFontMetrics>
#include <QMessageBox>
#include <QMutexLocker>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QStorageInfo>
#include <QTableWidget>
#include <QTextEdit>
#include <QTimer>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent>

namespace {

QString L(const char* s) { return QString::fromUtf8(s); }

constexpr int ROW_HEIGHT = 24;

void revealPath(const QString& target) {
    const QFileInfo info(target);
    if (info.isFile()) {
        QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,") + QDir::toNativeSeparators(target)});
    } else if (info.isDir()) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(target));
    }
}

class QuarantineDialog : public QDialog {
public:
    QuarantineDialog(const QString& qdir, QWidget* parent)
        : QDialog(parent), m_dir(qdir) {
        setWindowTitle(L("隔离区"));
        setWindowIcon(brand::ballIcon());
        resize(760, 440);
        auto* root = new QVBoxLayout(this);
        auto* tip = new QLabel(L("隔离区位置：") + qdir
                                   + L("\n被移进这里的文件「没有被删除」，可以一键还原回原位置。"),
                               this);
        tip->setWordWrap(true);
        root->addWidget(tip);

        m_table = new QTableWidget(0, 4, this);
        m_table->setHorizontalHeaderLabels({L("原位置"), L("大小"), L("移入时间"), L("状态")});
        m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
        m_table->verticalHeader()->setVisible(false);
        m_table->setShowGrid(false);
        root->addWidget(m_table, 1);

        auto* bottom = new QHBoxLayout();
        m_summary = new QLabel(this);
        bottom->addWidget(m_summary);
        bottom->addStretch(1);
        auto* btnRestore = new QPushButton(L("还原选中"), this);
        auto* btnPurge = new QPushButton(L("清空隔离区"), this);
        auto* btnClose = new QPushButton(L("关闭"), this);
        bottom->addWidget(btnRestore);
        bottom->addWidget(btnPurge);
        bottom->addWidget(btnClose);
        root->addLayout(bottom);

        connect(btnRestore, &QPushButton::clicked, this, [this]() { restoreSelected(); });
        connect(btnPurge, &QPushButton::clicked, this, [this]() { purgeAll(); });
        connect(btnClose, &QPushButton::clicked, this, [this]() { accept(); });

        reload();
    }

private:
    void reload() {
        m_entries = clean_exec::quarantineEntries(m_dir);
        m_table->setRowCount(m_entries.size());
        for (int row = 0; row < m_entries.size(); ++row) {
            const clean_exec::QuarantineEntry& entry = m_entries.at(row);
            m_table->setItem(row, 0, new QTableWidgetItem(entry.original));
            m_table->setItem(row, 1, new QTableWidgetItem(storage_scan::humanSize(entry.size)));
            m_table->setItem(row, 2, new QTableWidgetItem(entry.movedAt));
            m_table->setItem(row, 3, new QTableWidgetItem(QFileInfo::exists(entry.stored) ? L("在隔离区")
                                                                                          : L("文件已丢失")));
        }
        int count = 0;
        const qint64 bytes = clean_exec::quarantineSize(m_dir, &count);
        m_summary->setText(QString(L("共 %1 项，合计 %2")).arg(count).arg(storage_scan::humanSize(bytes)));
    }

    void restoreSelected() {
        const int row = m_table->currentRow();
        if (row < 0 || row >= m_entries.size()) {
            QMessageBox::information(this, L("提示"), L("先选一条记录"));
            return;
        }
        const clean_exec::QuarantineEntry entry = m_entries.at(row);
        QString error;
        if (clean_exec::restoreEntry(m_dir, entry, &error)) {
            QMessageBox::information(this, L("已还原"), L("已还原到：\n") + entry.original);
        } else {
            QMessageBox::warning(this, L("还原失败"), error);
        }
        reload();
    }

    void purgeAll() {
        int count = 0;
        const qint64 bytes = clean_exec::quarantineSize(m_dir, &count);
        if (count == 0) {
            return;
        }
        QMessageBox box(QMessageBox::Warning, L("清空隔离区"),
                        QString(L("将从隔离区永久删除 %1 项，合计 %2。\n\n这一步「不可撤销」，删完就找不回来了。确定继续吗？"))
                            .arg(count)
                            .arg(storage_scan::humanSize(bytes)),
                        QMessageBox::Yes | QMessageBox::No, this);
        box.setDefaultButton(QMessageBox::No);
        if (box.exec() == QMessageBox::Yes) {
            qint64 freed = 0;
            const int removed = clean_exec::purgeQuarantine(m_dir, &freed);
            QMessageBox::information(this, L("已清空"),
                                     QString(L("已删除 %1 项，释放 %2")).arg(removed).arg(storage_scan::humanSize(freed)));
        }
        reload();
    }

    QString m_dir;
    QTableWidget* m_table = nullptr;
    QLabel* m_summary = nullptr;
    QVector<clean_exec::QuarantineEntry> m_entries;
};

}  // namespace

// ---------------------------------------------------------------- 容量条

SegmentedBar::SegmentedBar(QWidget* parent) : QWidget(parent) {
    setFixedHeight(46);
    setMinimumWidth(200);
}

void SegmentedBar::setData(qint64 total, qint64 freeBytes, qint64 green, qint64 yellow, qint64 red) {
    m_total = total;
    m_free = freeBytes;
    m_green = green;
    m_yellow = yellow;
    m_red = red;
    update();
}

void SegmentedBar::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event)
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -1.5, -1.5);
    QPainterPath path;
    path.addRoundedRect(r, 8, 8);
    p.fillPath(path, theme::palette().surfaceAlt);
    if (m_total <= 0) {
        return;
    }
    p.setClipPath(path);
    qint64 system = m_total - m_free - m_green - m_yellow - m_red;
    if (system < 0) {
        system = 0;
    }
    struct Seg {
        qint64 value;
        QColor color;
    };
    const Seg segs[] = {
        {m_green, theme::low()},
        {m_yellow, theme::mid()},
        {m_red, theme::high()},
        {system, theme::palette().muted},
        {m_free, theme::palette().border.lighter(108)},
    };
    qreal x = r.left();
    for (const Seg& seg : segs) {
        if (seg.value <= 0) {
            continue;
        }
        const qreal w = r.width() * static_cast<qreal>(seg.value) / static_cast<qreal>(m_total);
        p.fillRect(QRectF(x, r.top(), w, r.height()), seg.color);
        x += w;
    }
    p.setClipping(false);
    p.setPen(QPen(theme::palette().border, 1));
    p.drawPath(path);

    const qint64 used = m_total - m_free;
    const int percent = static_cast<int>(used * 100 / m_total);
    p.setPen(theme::isDark() ? theme::palette().bg : QColor(Qt::white));
    QFont f = font();
    f.setBold(true);
    f.setPixelSize(13);
    p.setFont(f);
    p.drawText(QRectF(r.left() + 12, r.top(), r.width() - 24, r.height()), Qt::AlignVCenter | Qt::AlignLeft,
               QStringLiteral("C 盘已用 %1%").arg(percent));
}

// ---------------------------------------------------------------- 占用条形图

UsageBars::UsageBars(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(108);
    setMaximumHeight(132);
}

void UsageBars::setItems(const QVector<storage_scan::DirUsage>& items) {
    m_items = items;
    update();
}

void UsageBars::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event)
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (m_items.isEmpty()) {
        p.setPen(theme::palette().faint);
        p.drawText(rect(), Qt::AlignCenter, L("还没分析。选一个盘，点「开始分析」。"));
        return;
    }
    QVector<storage_scan::DirUsage> items = m_items;
    std::sort(items.begin(), items.end(), [](const auto& a, const auto& b) { return a.size > b.size; });
    if (items.size() > 8) items.resize(8);
    const qint64 maxSize = items.isEmpty() ? 0 : items.first().size;
    const int labelW = qMin(230, width() * 2 / 5);
    const int sizeW = 76;
    const int rowH = qMax(16, (height() - 8) / qMax(1, static_cast<int>(items.size())));
    int y = 4;
    for (const auto& item : items) {
        const int barX = labelW + 8;
        const int barW = qMax(20, width() - barX - sizeW - 8);
        QFont f = font();
        f.setPixelSize(12);
        p.setFont(f);
        p.setPen(theme::palette().text);
        const QString name = QFontMetrics(f).elidedText(QDir::toNativeSeparators(item.path), Qt::ElideMiddle, labelW);
        p.drawText(QRect(0, y, labelW, rowH), Qt::AlignVCenter | Qt::AlignLeft, name);
        p.setPen(Qt::NoPen);
        p.setBrush(theme::palette().surfaceAlt);
        p.drawRoundedRect(QRectF(barX, y + rowH / 2.0 - 4, barW, 8), 4, 4);
        const double ratio = maxSize > 0 ? static_cast<double>(item.size) / maxSize : 0.0;
        p.setBrush(theme::palette().accent);
        p.drawRoundedRect(QRectF(barX, y + rowH / 2.0 - 4, qMax(3.0, barW * ratio), 8), 4, 4);
        p.setPen(theme::palette().muted);
        p.drawText(QRect(width() - sizeW - 4, y, sizeW, rowH), Qt::AlignVCenter | Qt::AlignRight,
                   storage_scan::humanSize(item.size));
        y += rowH;
    }
}

// ---------------------------------------------------------------- 主窗口

CleanWindow::CleanWindow(Config* config, QWidget* parent) : QWidget(parent), m_config(config) {
    setWindowTitle(L("C 盘清理与存储分析"));
    setWindowIcon(brand::ballIcon());
    resize(980, 900);

    m_loadWatcher = new QFutureWatcher<CleanLoadResult>(this);
    m_analysisWatcher = new QFutureWatcher<StorageAnalysisResult>(this);
    m_cleanWatcher = new QFutureWatcher<clean_exec::CleanReport>(this);

    buildUi();

    m_scanTimer = new QTimer(this);
    m_scanTimer->setInterval(150);
    connect(m_scanTimer, &QTimer::timeout, this, &CleanWindow::updateScanProgress);

    connect(m_loadWatcher, &QFutureWatcher<CleanLoadResult>::finished, this, [this]() {
        m_scanTimer->stop();
        const CleanLoadResult result = m_loadWatcher->result();
        if (result.storage.scanned) {
            applyStorage(result.storage);
        }
        m_hasReport = true;
        applyJunk(result.junk);
        setBusy(false, QString());
    });

    connect(m_analysisWatcher, &QFutureWatcher<StorageAnalysisResult>::finished, this, [this]() {
        const StorageAnalysisResult result = m_analysisWatcher->result();
        if (m_analysisBar != nullptr) {
            m_analysisBar->setRange(0, 100);
            m_analysisBar->setValue(100);
            m_analysisBar->hide();
        }
        if (m_btnAnalyze != nullptr) m_btnAnalyze->setEnabled(true);
        if (m_btnAnalyzeCancel != nullptr) m_btnAnalyzeCancel->hide();
        applyAnalysis(result);
    });

    connect(m_cleanWatcher, &QFutureWatcher<clean_exec::CleanReport>::finished, this, [this]() {
        const clean_exec::CleanReport report = m_cleanWatcher->result();
        setBusy(false, QString());
        QStringList text;
        text << QString(L("成功 %1 项，失败 %2 项。")).arg(report.ok).arg(report.failed);
        text << QString(L("释放（含可还原部分）：%1")).arg(storage_scan::humanSize(report.freed()));
        text << QString(L("其中永久删除：%1；回收站/隔离区：%2"))
                    .arg(storage_scan::humanSize(report.bytesDeleted), storage_scan::humanSize(report.bytesMoved));
        if (!report.errors.isEmpty()) {
            text << QString();
            text << L("以下项目没能处理（前 8 条）：");
            for (int i = 0; i < report.errors.size() && i < 8; ++i) {
                text << QStringLiteral("· ") + report.errors.at(i);
            }
        }
        m_status->setText(QString(L("清理完成：成功 %1 项，释放 %2"))
                              .arg(report.ok)
                              .arg(storage_scan::humanSize(report.freed())));
        QMessageBox::information(this, L("清理完成"), text.join(QStringLiteral("\n")));
        logger::info("clean_ui", QStringLiteral("界面清理完成：成功 %1 失败 %2").arg(report.ok).arg(report.failed));
        refreshAll();
    });

    // 备忘：扫描只在用户点「开始扫描 C 盘」后开始，建窗口和切到本页都不会自动扫。
}

void CleanWindow::buildUi() {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* inner = new QWidget(scroll);
    auto* root = new QVBoxLayout(inner);
    root->setContentsMargins(theme::PAGE_MARGIN, theme::PAGE_MARGIN_TOP, theme::PAGE_MARGIN, 6);
    root->setSpacing(6);

    root->addWidget(new PageHeader(
        L("C 盘清理与存储分析"),
        L("看 C 盘哪里最占地方，按绿/黄/红给出清理建议；删除都走安全通道，不会自动删你的东西。"),
        QString(), inner));

    const auto makeCard = [this]() {
        auto* card = new QFrame(this);
        card->setObjectName(QStringLiteral("Card"));
        card->setStyleSheet(theme::cardStyle());
        return card;
    };

    auto* sumCard = makeCard();
    auto* sumLay = new QVBoxLayout(sumCard);
    sumLay->setContentsMargins(14, 12, 14, 10);
    sumLay->setSpacing(6);
    m_bar = new SegmentedBar(sumCard);
    sumLay->addWidget(m_bar);

    m_insight = new QTextEdit(sumCard);
    m_insight->setReadOnly(true);
    m_insight->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_insight->setFixedHeight(74);
    m_insight->setStyleSheet(theme::style(QStringLiteral(
        "background: {alt}; border: 1px solid {border}; border-radius: 6px; font-size: 12px; padding: 4px 8px;")));
    sumLay->addWidget(m_insight);
    sumLay->addStretch(1);

    auto* advCard = makeCard();
    auto* advLay = new QVBoxLayout(advCard);
    advLay->setContentsMargins(14, 12, 14, 12);
    advLay->setSpacing(6);
    auto* advTitle = new QLabel(L("系统占用与长期建议（不上灯，别手删）"), advCard);
    advTitle->setStyleSheet(theme::sectionStyle());
    advLay->addWidget(advTitle);
    m_advice = new QTextEdit(advCard);
    m_advice->setReadOnly(true);
    m_advice->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_advice->setMinimumHeight(64);
    m_advice->setStyleSheet(theme::style(QStringLiteral(
        "background: {alt}; border: 1px solid {border}; border-radius: 6px; font-size: 12px; padding: 4px 8px;")));
    advLay->addWidget(m_advice, 1);

    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(8);
    topRow->addWidget(sumCard, 3);
    topRow->addWidget(advCard, 2);
    root->addLayout(topRow);

    m_legend = new QLabel(inner);
    m_legend->setTextFormat(Qt::RichText);
    m_legend->setStyleSheet(theme::style(QStringLiteral("font-size: 11px;")));
    m_legend->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_legend->setFixedHeight(18);
    root->addWidget(m_legend);

    auto* barRow = new QHBoxLayout();
    barRow->setSpacing(8);
    const QColor ctaAccent = theme::palette().accent;
    const QColor ctaFg = theme::isDark() ? theme::palette().bg : QColor(QStringLiteral("#FFFCF5"));
    const QString ctaDisabledBg = theme::isDark() ? QStringLiteral("#5C5231") : QStringLiteral("#E7D9B7");
    const QString ctaDisabledFg = theme::isDark() ? QStringLiteral("#A9A18A") : QStringLiteral("#7A6B52");
    m_btnRefresh = new QPushButton(L("开始扫描 C 盘"), inner);
    m_btnRefresh->setObjectName(QStringLiteral("ScanCta"));
    m_btnRefresh->setCursor(Qt::PointingHandCursor);
    m_btnRefresh->setMinimumSize(210, 48);
    m_btnRefresh->setIcon(makeNavIcon(QStringLiteral("scan"), ctaFg, ctaFg));
    m_btnRefresh->setIconSize(QSize(22, 22));
    m_btnRefresh->setToolTip(L("扫描只读，不会删除任何文件。\n点一下才会开始，工作台不会在打开页面时偷偷扫盘。"));
    m_btnRefresh->setStyleSheet(QStringLiteral(
        "QPushButton#ScanCta {"
        " background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 %1, stop:1 %2);"
        " color: %3; border: 1px solid %4; border-radius: 14px;"
        " padding: 11px 24px; font-size: 16px; font-weight: 700;"
        "}"
        "QPushButton#ScanCta:hover { background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 %5, stop:1 %6); }"
        "QPushButton#ScanCta:pressed { background: %7; }"
        "QPushButton#ScanCta:disabled { background: %8; color: %9; border-color: %8; }")
        .arg(ctaAccent.lighter(112).name(), ctaAccent.darker(112).name(), ctaFg.name(),
             ctaAccent.lighter(132).name(), ctaAccent.lighter(118).name(),
             ctaAccent.lighter(104).name(), ctaAccent.darker(110).name(),
             ctaDisabledBg, ctaDisabledFg));
    m_btnDeep = new QPushButton(L("深度追查大目录"), inner);
    m_btnDeep->setToolTip(L("快扫只查已知的垃圾位置；点这个会把用户目录下认不出的大目录逐个量一遍。\n"
                            "这一步最慢（可能几十秒到几分钟），所以不在打开时自动跑。"));
    barRow->addWidget(m_btnRefresh);
    barRow->addWidget(m_btnDeep);
    barRow->addStretch(1);
    m_btnOpenDir = new QPushButton(L("打开选中项目录"), inner);
    m_btnCopyPath = new QPushButton(L("复制选中项路径"), inner);
    m_btnQuarantine = new QPushButton(L("查看隔离区"), inner);
    barRow->addWidget(m_btnOpenDir);
    barRow->addWidget(m_btnCopyPath);
    barRow->addWidget(m_btnQuarantine);
    root->addLayout(barRow);

    auto* statusRow = new QHBoxLayout();
    statusRow->setSpacing(8);
    m_status = new QLabel(L("准备就绪"), inner);
    m_status->setStyleSheet(theme::style(QStringLiteral("color: {muted};")));
    m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_status->setMinimumWidth(60);
    statusRow->addWidget(m_status, 1);
    m_scanBar = new QProgressBar(inner);
    m_scanBar->setFixedWidth(190);
    m_scanBar->setRange(0, 100);
    m_scanBar->setValue(0);
    m_scanBar->setTextVisible(true);
    m_scanBar->setFormat(L("扫描中 %p%"));
    m_scanBar->setVisible(false);
    statusRow->addWidget(m_scanBar);
    root->addLayout(statusRow);

    auto* dirCard = makeCard();
    auto* dirLay = new QVBoxLayout(dirCard);
    dirLay->setContentsMargins(14, 12, 14, 12);
    dirLay->setSpacing(6);
    auto* dirTitle = new QLabel(L("占用最大的目录"), dirCard);
    dirTitle->setStyleSheet(theme::sectionStyle());
    dirLay->addWidget(dirTitle);
    m_table = new QTableWidget(0, 3, dirCard);
    m_table->setHorizontalHeaderLabels({L("目录"), L("大小"), L("这目录是谁的")});
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_table->setFixedHeight(150);
    m_table->setShowGrid(false);
    dirLay->addWidget(m_table);
    root->addWidget(dirCard);

    auto* analysisCard = makeCard();
    auto* analysisLay = new QVBoxLayout(analysisCard);
    analysisLay->setContentsMargins(14, 12, 14, 12);
    analysisLay->setSpacing(8);
    auto* analysisTitleRow = new QHBoxLayout();
    analysisTitleRow->setSpacing(8);
    auto* analysisTitle = new QLabel(L("占用分析（只读）"), analysisCard);
    analysisTitle->setStyleSheet(theme::sectionStyle());
    analysisTitleRow->addWidget(analysisTitle);
    auto* analysisHint = new QLabel(L("只读分析，不会删除任何文件；大文件按 100 MB 起步。"), analysisCard);
    analysisHint->setStyleSheet(theme::style(QStringLiteral("color: {faint}; font-size: 12px;")));
    analysisTitleRow->addWidget(analysisHint);
    analysisTitleRow->addStretch(1);
    m_analysisDrive = new QComboBox(analysisCard);
    for (const QStorageInfo& storage : QStorageInfo::mountedVolumes()) {
        if (!storage.isValid() || !storage.isReady() || storage.bytesTotal() <= 0) continue;
        const QString root = storage.rootPath();
        if (root.size() != 3 || root.at(1) != QLatin1Char(':')) continue;
        m_analysisDrive->addItem(QStringLiteral("%1  %2").arg(root, storage.displayName()), root);
    }
    if (m_analysisDrive->count() == 0) m_analysisDrive->addItem(QStringLiteral("C:/"), QStringLiteral("C:/"));
    const int cIndex = m_analysisDrive->findData(QStringLiteral("C:/"));
    if (cIndex >= 0) m_analysisDrive->setCurrentIndex(cIndex);
    analysisTitleRow->addWidget(m_analysisDrive);
    m_btnAnalyze = new QPushButton(L("开始分析"), analysisCard);
    m_btnAnalyze->setObjectName(QStringLiteral("Primary"));
    m_btnAnalyze->setCursor(Qt::PointingHandCursor);
    analysisTitleRow->addWidget(m_btnAnalyze);
    m_btnAnalyzeCancel = new QPushButton(L("取消"), analysisCard);
    m_btnAnalyzeCancel->hide();
    analysisTitleRow->addWidget(m_btnAnalyzeCancel);
    analysisLay->addLayout(analysisTitleRow);
    auto* analysisStatusRow = new QHBoxLayout();
    m_analysisBar = new QProgressBar(analysisCard);
    m_analysisBar->setRange(0, 0);
    m_analysisBar->setFixedWidth(160);
    m_analysisBar->setTextVisible(false);
    m_analysisBar->hide();
    analysisStatusRow->addWidget(m_analysisBar);
    m_analysisStatus = new QLabel(L("还没分析。选一个盘，点「开始分析」。"), analysisCard);
    m_analysisStatus->setObjectName(QStringLiteral("Muted"));
    m_analysisStatus->setWordWrap(true);
    analysisStatusRow->addWidget(m_analysisStatus, 1);
    analysisLay->addLayout(analysisStatusRow);
    m_usageBars = new UsageBars(analysisCard);
    analysisLay->addWidget(m_usageBars);
    auto* largeTitle = new QLabel(L("100 MB 以上的大文件（点两下打开所在位置）"), analysisCard);
    largeTitle->setStyleSheet(theme::style(QStringLiteral("color: {muted}; font-size: 12px; font-weight: 600;")));
    analysisLay->addWidget(largeTitle);
    m_largeTable = new QTableWidget(0, 3, analysisCard);
    m_largeTable->setHorizontalHeaderLabels({L("文件"), L("大小"), L("修改时间")});
    m_largeTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_largeTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_largeTable->verticalHeader()->setVisible(false);
    m_largeTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_largeTable->setColumnWidth(1, 90);
    m_largeTable->setColumnWidth(2, 150);
    m_largeTable->setFixedHeight(180);
    m_largeTable->setShowGrid(false);
    analysisLay->addWidget(m_largeTable);
    root->addWidget(analysisCard);

    auto* listCard = makeCard();
    auto* listLay = new QVBoxLayout(listCard);
    listLay->setContentsMargins(14, 12, 14, 12);
    listLay->setSpacing(6);
    auto* titleRow = new QHBoxLayout();
    titleRow->setSpacing(8);
    auto* listTitle = new QLabel(L("清理决策清单"), listCard);
    listTitle->setStyleSheet(theme::sectionStyle());
    titleRow->addWidget(listTitle);
    auto* listLegend = new QLabel(L("● 绿：默认勾选　● 黄：需你判断　● 红：默认不勾"), listCard);
    listLegend->setStyleSheet(theme::style(QStringLiteral("color: {faint}; font-size: 12px;")));
    titleRow->addWidget(listLegend);
    titleRow->addStretch(1);
    m_groupCombo = new QComboBox(listCard);
    m_groupCombo->addItem(L("按软件分组"), QStringLiteral("app"));
    m_groupCombo->addItem(L("按风险分组"), QStringLiteral("tier"));
    m_groupCombo->setToolTip(L("按软件分组：同一个软件的垃圾收在一行，展开能看每条路径与大小；\n"
                               "按风险分组：绿色可自动清、黄色需你判断、红色只提示不建议动。"));
    titleRow->addWidget(m_groupCombo);
    m_chkIgnored = new QCheckBox(L("显示已忽略"), listCard);
    m_chkIgnored->setToolTip(L("被忽略的项默认不显示、也不参与默认勾选。\n"
                               "勾上这里可以看到它们并「取消忽略」；忽略只影响显示，不影响删除安全规则。"));
    titleRow->addWidget(m_chkIgnored);
    listLay->addLayout(titleRow);

    m_emptyHint = new QLabel(QString(), listCard);
    m_emptyHint->setWordWrap(true);
    m_emptyHint->setAlignment(Qt::AlignCenter);
    m_emptyHint->setStyleSheet(theme::style(QStringLiteral("color: {faint}; font-size: 12px; padding: 16px;")));
    listLay->addWidget(m_emptyHint);

    m_tree = new QTreeWidget(listCard);
    m_tree->setHeaderLabels({L("项目"), L("大小"), L("路径"), L("内容画像与依据"), L("处理方式")});
    m_tree->setColumnWidth(0, 300);
    m_tree->setColumnWidth(1, 84);
    m_tree->setColumnWidth(2, 240);
    m_tree->setColumnWidth(3, 210);
    m_tree->header()->setStretchLastSection(true);
    m_tree->setAlternatingRowColors(true);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->setUniformRowHeights(true);
    m_tree->setMinimumHeight(180);
    listLay->addWidget(m_tree, 1);

    m_emptyState = new EmptyState(QStringLiteral("empty-clean"),
                                  L("这次没扫到什么可以清的东西"),
                                  L("C 盘看起来挺干净。可以点「深度追查大目录」看看别的软件占了多少。"),
                                  QString(), listCard);
    m_emptyState->setCompact(true);
    m_emptyState->hide();
    listLay->addWidget(m_emptyState);

    auto* ops = new QHBoxLayout();
    ops->setSpacing(8);
    auto* btnGreen = new QPushButton(L("只勾绿色"), listCard);
    auto* btnAll = new QPushButton(L("绿色+黄色全勾"), listCard);
    auto* btnNone = new QPushButton(L("全不选"), listCard);
    ops->addWidget(btnGreen);
    ops->addWidget(btnAll);
    ops->addWidget(btnNone);
    ops->addStretch(1);
    m_selectedLabel = new QLabel(L("已选 0 项"), listCard);
    m_selectedLabel->setStyleSheet(theme::style(QStringLiteral("color: {muted};")));
    ops->addWidget(m_selectedLabel);
    m_btnClean = new QPushButton(L("清理选中项"), listCard);
    m_btnClean->setEnabled(false);
    ops->addWidget(m_btnClean);
    listLay->addLayout(ops);
    listCard->setMinimumHeight(272);
    root->addWidget(listCard, 1);

    scroll->setWidget(inner);
    outer->addWidget(scroll, 1);

    auto* sep = new QFrame(this);
    sep->setFrameShape(QFrame::HLine);
    sep->setStyleSheet(theme::separatorStyle());
    outer->addWidget(sep);
    auto* footRow = new QHBoxLayout();
    footRow->setContentsMargins(theme::PAGE_MARGIN, 4, theme::PAGE_MARGIN, 10);
    auto* foot = new QLabel(QString(L("%1制作 · Copyright © 2026 %1　｜　%2 v%3"))
                                .arg(L("书写晴天"), L("奶娃工作台"), QString::fromLatin1(app::VERSION)),
                            this);
    foot->setStyleSheet(theme::footerStyle());
    footRow->addWidget(foot);
    footRow->addStretch(1);
    outer->addLayout(footRow);

    connect(m_btnRefresh, &QPushButton::clicked, this, [this]() {
        if (m_busy) {
            if (m_cancel) m_cancel->store(true);
            m_btnRefresh->setEnabled(false);
            m_btnRefresh->setText(L("正在暂停…"));
            m_status->setText(L("正在暂停扫描，结果可能不完整…"));
            Toast::notify(this, QStringLiteral("正在暂停扫描，已经扫到的部分会保留。"), Toast::Info, 2200);
            return;
        }
        Toast::notify(this, QStringLiteral("开始扫描 C 盘，扫描期间可以随时暂停。"), Toast::Info, 2200);
        refreshAll();
    });
    connect(m_btnAnalyze, &QPushButton::clicked, this, &CleanWindow::startAnalysis);
    connect(m_btnAnalyzeCancel, &QPushButton::clicked, this, [this]() {
        if (m_analysisCancel) m_analysisCancel->store(true);
        m_analysisStatus->setText(L("正在取消分析…"));
    });
    connect(m_largeTable, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        const QTableWidgetItem* item = m_largeTable->item(row, 0);
        if (item == nullptr) return;
        revealPath(item->data(Qt::UserRole).toString());
    });
    connect(m_btnDeep, &QPushButton::clicked, this, [this]() { startLoad(true); });
    connect(m_btnQuarantine, &QPushButton::clicked, this, [this]() { openQuarantine(); });
    connect(m_btnOpenDir, &QPushButton::clicked, this, [this]() { openSelectedDir(); });
    connect(m_btnCopyPath, &QPushButton::clicked, this, [this]() { copySelectedPath(); });
    connect(m_btnClean, &QPushButton::clicked, this, [this]() { executeClean(); });
    connect(btnGreen, &QPushButton::clicked, this, [this]() { selectGreen(); });
    connect(btnAll, &QPushButton::clicked, this, [this]() { setAllChecked(true); });
    connect(btnNone, &QPushButton::clicked, this, [this]() { setAllChecked(false); });
    connect(m_groupCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        m_groupMode = m_groupCombo->currentData().toString();
        rebuildTree();
    });
    connect(m_chkIgnored, &QCheckBox::toggled, this, [this](bool checked) {
        m_showIgnored = checked;
        rebuildTree();
    });
    connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem*, int) { updateSelection(); });
    connect(m_tree, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QTreeWidgetItem* child = m_tree->itemAt(pos);
        if (child == nullptr || child->data(0, Qt::UserRole).toInt() <= 0) {
            return;
        }
        m_tree->setCurrentItem(child);
        const int index = child->data(0, Qt::UserRole).toInt() - 1;
        QMenu menu(this);
        auto* actOpen = menu.addAction(L("打开所在目录"));
        menu.addSeparator();
        auto* actCopy = menu.addAction(L("复制路径"));
        menu.addSeparator();
        const bool ignored = m_hasReport && index >= 0 && index < m_report.items.size()
                             && ignore_list::isIgnored(m_report.items.at(index).key, m_report.items.at(index).path);
        auto* actIgnore = menu.addAction(ignored ? L("取消忽略这一项") : L("忽略这一项（以后不再提醒）"));
        QAction* chosen = menu.exec(m_tree->viewport()->mapToGlobal(pos));
        if (chosen == actOpen) {
            openSelectedDir();
        } else if (chosen == actCopy) {
            copySelectedPath();
        } else if (chosen == actIgnore) {
            toggleIgnoreCurrent();
        }
    });
    connect(m_tree->header(), &QHeaderView::sectionClicked, this, [this](int column) {
        for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
            m_tree->topLevelItem(i)->sortChildren(column, Qt::AscendingOrder);
        }
        m_status->setText(QString(L("已按第 %1 列排序（只组内排序）")).arg(column + 1));
    });

    m_insight->setPlainText(QStringLiteral("还没扫描。点上面的「开始扫描 C 盘」，这里会显示容量分布和清理建议。"));
    m_advice->setPlainText(QStringLiteral(
        "【想进一步释放，用系统自带工具】\n"
        "· 磁盘清理：cleanmgr /d C:\n"
        "· 存储感知：设置 → 系统 → 存储 → 打开存储感知\n"
        "· 休眠文件：powercfg /h off（确认不需要休眠再关）"));
    m_legend->setText(QStringLiteral("还没扫描 · 点上面的「开始扫描 C 盘」才会开始"));
    m_emptyHint->setTextFormat(Qt::RichText);
    m_emptyHint->setText(QStringLiteral(
        "<div style=\"text-align:center; line-height:150%;\">"
        "<div style=\"font-size:18px; font-weight:600; color:%1;\">还没扫描</div>"
        "<div style=\"margin-top:4px; font-size:12px; color:%2;\">C 盘不会自己开始扫。点上面的「开始扫描 C 盘」按钮，奶娃才开始看占用、列可清理项。</div>"
        "<div style=\"font-size:12px; color:%2;\">扫描只读，不会删除任何文件。</div>"
        "</div>").arg(theme::palette().text.name(), theme::palette().muted.name()));
}

QColor CleanWindow::tierColor(const QString& tier) {
    if (tier == clean_rules::RISK_GREEN) {
        return theme::low();
    }
    if (tier == clean_rules::RISK_YELLOW) {
        return theme::mid();
    }
    return theme::high();
}

QString CleanWindow::itemTitle(const QString& tier) {
    if (tier == clean_rules::RISK_GREEN) {
        return L("● 绿色 —— 可自动清理（默认已勾选，放心删）");
    }
    if (tier == clean_rules::RISK_YELLOW) {
        return L("● 黄色 —— 需你人工判断（默认不勾，看完说明再决定）");
    }
    return L("● 红色 —— 谨慎清理（默认不勾；有把握再手动勾）");
}

QString CleanWindow::quarantinePath() const {
    const QString configured = m_config != nullptr ? m_config->getString(QStringLiteral("clean.quarantine_dir")) : QString();
    return configured.isEmpty() ? paths::quarantineDir() : configured;
}

void CleanWindow::refreshAll() {
    startLoad(false);
}

void CleanWindow::startAnalysis() {
    if (m_analysisWatcher == nullptr || m_analysisWatcher->isRunning()) return;
    const QString root = m_analysisDrive != nullptr ? m_analysisDrive->currentData().toString()
                                                    : QStringLiteral("C:/");
    if (root.isEmpty()) return;
    Toast::notify(this, QStringLiteral("开始分析 %1：只读，不会删除任何文件。").arg(root), Toast::Info, 2600);
    m_analysisCancel = std::make_shared<std::atomic_bool>(false);
    const std::shared_ptr<std::atomic_bool> cancel = m_analysisCancel;
    m_btnAnalyze->setEnabled(false);
    m_btnAnalyzeCancel->show();
    m_analysisBar->setRange(0, 0);
    m_analysisBar->show();
    m_usageBars->setItems({});
    m_largeTable->setRowCount(0);
    m_analysisStatus->setText(QString(L("正在分析 %1…只读，不会删除任何文件。")).arg(root));

    m_analysisWatcher->setFuture(QtConcurrent::run([root, cancel]() {
        StorageAnalysisResult result;
        result.dirs = storage_scan::analyze(root, 60000, [cancel]() { return cancel->load(); });
        if (!cancel->load()) {
            result.large = storage_scan::scanLargeFiles(
                root, 100LL * 1024 * 1024, 50, 60000, [cancel]() { return cancel->load(); });
        }
        return result;
    }));
}

void CleanWindow::applyAnalysis(const StorageAnalysisResult& result) {
    m_usageBars->setItems(result.dirs.topDirs);
    m_largeTable->setRowCount(result.large.files.size());
    for (int row = 0; row < result.large.files.size(); ++row) {
        const storage_scan::LargeFile& file = result.large.files.at(row);
        auto* pathItem = new QTableWidgetItem(QDir::toNativeSeparators(file.path));
        pathItem->setData(Qt::UserRole, file.path);
        pathItem->setToolTip(QDir::toNativeSeparators(file.path));
        m_largeTable->setItem(row, 0, pathItem);
        auto* sizeItem = new QTableWidgetItem(storage_scan::humanSize(file.size));
        sizeItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_largeTable->setItem(row, 1, sizeItem);
        m_largeTable->setItem(row, 2, new QTableWidgetItem(file.modified.toString(QStringLiteral("yyyy-MM-dd HH:mm"))));
    }
    QString state = L("分析完成");
    if (result.dirs.cancelled || result.large.cancelled) {
        state = L("分析已取消（结果可能不完整）");
    } else if (result.dirs.truncated || result.large.truncated) {
        state = L("分析到时（结果只覆盖一部分）");
    }
    m_analysisStatus->setText(QString(L("%1：扫描 %2，找到 %3 个大文件，用时 %4 ms。"))
                                  .arg(state, storage_scan::humanSize(result.dirs.scannedBytes))
                                  .arg(result.large.files.size())
                                  .arg(result.large.elapsedMs));
}


void CleanWindow::startLoad(bool deep) {
    if (m_busy) {
        return;
    }
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_progress = std::make_shared<ScanProgress>();
    m_deepScan = deep;
    m_scanClock.start();
    m_scanTimer->start(150);
    setBusy(true, deep ? L("深度追查中…") : L("正在分析 C 盘…"), true);
    m_status->setToolTip(QString());

    const std::shared_ptr<std::atomic_bool> cancel = m_cancel;
    const std::shared_ptr<ScanProgress> progress = m_progress;
    const auto mark = [progress](int done, int total, const QString& path, bool junkPhase) {
        QMutexLocker lock(&progress->mutex);
        progress->done = done;
        progress->total = total;
        progress->path = path;
        progress->junkPhase = junkPhase;
    };
    if (deep) {
        m_loadWatcher->setFuture(QtConcurrent::run([cancel, mark]() {
            CleanLoadResult result;
            result.junk = junkscan::scan(true, [mark](int done, int total, const QString& path) { mark(done, total, path, true); },
                                         [cancel]() { return cancel->load(); });
            return result;
        }));
        return;
    }
    const QString root = QDir::rootPath();
    const storage_scan::VolumeInfo volume = storage_scan::volumeInfo(root);
    m_progress->bytesUsed = volume.valid ? volume.used : 0;
    m_loadWatcher->setFuture(QtConcurrent::run([root, cancel, mark, progress]() {
        CleanLoadResult result;
        result.storage = storage_scan::analyze(
            root, 240000, [cancel]() { return cancel->load(); },
            [mark](int done, int total, const QString& path) { mark(done, total, path, false); },
            &progress->bytesScanned);
        mark(0, 0, QString(), true);   // 切到垃圾清单扫描：进度条从 70% 接着走
        result.junk = junkscan::scan(false, [mark](int done, int total, const QString& path) { mark(done, total, path, true); },
                                     [cancel]() { return cancel->load(); });
        return result;
    }));
}

// 提醒（Qt）：工作线程只写共享结构，这个函数在主线程按 150ms 读一次并刷新控件，别在 worker 里碰控件。
void CleanWindow::updateScanProgress() {
    if (!m_busy || m_progress == nullptr) {
        return;
    }
    int done = 0;
    int total = 0;
    QString path;
    bool junk = false;
    {
        QMutexLocker lock(&m_progress->mutex);
        done = m_progress->done;
        total = m_progress->total;
        path = m_progress->path;
        junk = m_progress->junkPhase;
    }
    const QString label = junk ? L("扫描中") : L("分析中");
    const qint64 used = m_progress->bytesUsed;
    const qint64 bytes = m_progress->bytesScanned.load();
    int percent = 0;
    if (junk) {
        percent = total > 0 ? (m_deepScan ? (done * 100 / total) : (70 + done * 30 / total)) : 70;
    } else {
        // 按「已量到的字节 / 已用字节」算，不再用目录数——目录大小差太多，按数量算会早早跳到 60% 然后卡住
        if (used > 0) {
            percent = static_cast<int>(qMin<qint64>(bytes, used) * 70 / used);
        } else if (total > 0) {
            percent = done * 70 / total;
        }
    }
    percent = qBound(0, percent, 100);
    m_scanBar->setRange(0, 100);
    m_scanBar->setValue(percent);
    if (junk) {
        m_scanBar->setFormat(QStringLiteral("%1 %p%（%2/%3）").arg(label).arg(done).arg(total));
    } else {
        m_scanBar->setFormat(QStringLiteral("%1 %p%").arg(label));
    }
    QString status = QStringLiteral("%1 · 已用 %2 秒").arg(label).arg(m_scanClock.elapsed() / 1000);
    if (!junk && used > 0) {
        status += QStringLiteral(" · 已分析 %1 / %2").arg(storage_scan::humanSize(bytes), storage_scan::humanSize(used));
    }
    if (!path.isEmpty()) {
        status += QStringLiteral(" · ") + QFontMetrics(font()).elidedText(path, Qt::ElideMiddle, 420);
    }
    m_status->setText(status);
    m_status->setToolTip(path);
}

void CleanWindow::setBusy(bool busy, const QString& label, bool scanning) {
    m_busy = busy;
    const bool canPause = busy && scanning;
    m_btnRefresh->setEnabled(!busy || canPause);
    m_btnRefresh->setText(canPause ? L("暂停扫描")
                                  : (m_hasReport ? L("重新扫描 C 盘") : L("开始扫描 C 盘")));
    m_btnRefresh->setToolTip(canPause
        ? L("正在扫描，点一下暂停。已扫到的部分会保留。")
        : L("扫描只读，不会删除任何文件。\n点一下才会开始，工作台不会在打开页面时偷偷扫盘。"));
    m_btnDeep->setEnabled(!busy);
    m_btnClean->setEnabled(!busy && !selectedItems().isEmpty());
    m_btnQuarantine->setEnabled(!busy);
    m_scanBar->setVisible(busy);
    if (busy) {
        m_scanBar->setRange(0, 100);
        m_scanBar->setValue(0);
        m_scanBar->setFormat(label);
        m_status->setText(label);
    } else {
        m_scanBar->setRange(0, 100);
        m_scanBar->setValue(0);
        m_scanTimer->stop();
    }
}

void CleanWindow::applyStorage(const storage_scan::StorageReport& report) {
    m_storage = report;
    m_hasStorage = report.scanned;
    m_table->setRowCount(report.topDirs.size());
    for (int row = 0; row < report.topDirs.size(); ++row) {
        const storage_scan::DirUsage& usage = report.topDirs.at(row);
        m_table->setItem(row, 0, new QTableWidgetItem(usage.path));
        m_table->setItem(row, 1, new QTableWidgetItem(storage_scan::humanSize(usage.size)));
        m_table->setItem(row, 2, new QTableWidgetItem(usage.ownership));
    }
    QStringList lines;
    for (const QString& line : report.insights) {
        lines << line;
    }
    m_insight->setPlainText(lines.join(QStringLiteral("\n")));
    m_insight->setToolTip(lines.join(QStringLiteral("\n")));
}

QVector<junkscan::JunkItem> CleanWindow::selectedItems() const {
    QVector<junkscan::JunkItem> out;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        const QTreeWidgetItem* top = m_tree->topLevelItem(i);
        for (int j = 0; j < top->childCount(); ++j) {
            const QTreeWidgetItem* child = top->child(j);
            const int index = child->data(0, Qt::UserRole).toInt();
            if (index > 0 && child->checkState(0) == Qt::Checked && index - 1 < m_report.items.size()) {
                out << m_report.items.at(index - 1);
            }
        }
    }
    return out;
}

void CleanWindow::applyJunk(const junkscan::JunkReport& report) {
    m_report = report;
    rebuildTree();

    const QVector<junkscan::JunkItem> selected = selectedItems();
    Q_UNUSED(selected)

    const qint64 total = m_hasStorage ? m_storage.volume.total : 0;
    const qint64 free = m_hasStorage ? m_storage.volume.free : 0;
    m_bar->setData(total, free, report.greenBytes, report.yellowBytes, report.redBytes);

    const qint64 used = qMax<qint64>(0, total - free);
    qint64 system = used - report.greenBytes - report.yellowBytes - report.redBytes;
    system = qMax<qint64>(0, system);

    const auto pill = [](const QColor& color, const QString& label, qint64 bytes) {
        return QStringLiteral("<span style=\"color:%1;\">■</span> %2 %3")
            .arg(color.name(), label, storage_scan::humanSize(bytes));
    };
    QStringList parts;
    parts << pill(theme::low(), L("可自动清理"), report.greenBytes);
    parts << pill(theme::mid(), L("需人工判断"), report.yellowBytes);
    parts << pill(theme::high(), L("谨慎清理"), report.redBytes);
    parts << pill(theme::palette().muted, L("其它占用（用户文件等，含未量到）"), system);
    parts << pill(theme::palette().border.lighter(108), L("可用"), free);
    QString summary = QString(L("共 %1")).arg(storage_scan::humanSize(total));
    if (report.truncated) {
        summary += L("（本次扫描达到时间上限，结果只覆盖一部分）");
    }
    parts << summary;
    m_legend->setText(parts.join(L("　")));
    m_legend->setToolTip(QString(L("可自动清理 %1 ｜ 需人工判断 %2 ｜ 谨慎清理 %3 ｜ 系统及其他 %4 ｜ 可用 %5 ｜ 共 %6"))
                             .arg(storage_scan::humanSize(report.greenBytes),
                                  storage_scan::humanSize(report.yellowBytes),
                                  storage_scan::humanSize(report.redBytes),
                                  storage_scan::humanSize(system), storage_scan::humanSize(free),
                                  storage_scan::humanSize(total)));

    QStringList advice;
    advice << L("【系统占用（自动统计，不上灯）】");
    advice << L("· 本次没统计到系统资产项");
    advice << QString();
    advice << L("【想进一步释放，用系统自带工具】");
    advice << L("· 磁盘清理：cleanmgr /d C:");
    advice << L("· 存储感知：设置 → 系统 → 存储 → 打开存储感知");
    advice << L("· 休眠文件：powercfg /h off（确认不需要休眠再关）");
    m_advice->setPlainText(advice.join(QStringLiteral("\n")));
    m_advice->setToolTip(advice.join(QStringLiteral("\n")));

    m_emptyHint->hide();
    if (m_emptyState != nullptr) {
        m_emptyState->setVisible(report.items.isEmpty());
        m_tree->setVisible(!report.items.isEmpty());
    }

    const QString mode = report.mode == QLatin1String("deep") ? L("深度追查") : L("快扫");
    QString status = QString(L("%1完成：绿 %2 项 / 黄 %3 项 / 红 %4 项，用时 %5 ms"))
                         .arg(mode)
                         .arg(report.greenCount)
                         .arg(report.yellowCount)
                         .arg(report.redCount)
                         .arg(report.elapsedMs);
    if (report.cancelled) {
        status = L("扫描已暂停（结果可能不完整）");
    }
    m_status->setText(status);
    if (!report.error.isEmpty()) {
        m_status->setToolTip(report.error);
    }

    m_btnRefresh->setText(L("重新扫描 C 盘"));
    selectGreen();
}

void CleanWindow::rebuildTree() {
    if (!m_hasReport) {
        return;
    }
    m_tree->blockSignals(true);
    m_tree->clear();

    const QVector<ignore_list::Entry> entries = ignore_list::load();
    QVector<int> visible;
    QVector<int> ignored;
    for (int i = 0; i < m_report.items.size(); ++i) {
        const junkscan::JunkItem& item = m_report.items.at(i);
        if (ignore_list::matches(entries, item.key, item.path)) {
            ignored << i;
        } else {
            visible << i;
        }
    }

    const auto addChild = [this](QTreeWidgetItem* top, int index) {
        const junkscan::JunkItem& item = m_report.items.at(index);
        auto* child = new QTreeWidgetItem(top);
        child->setText(0, item.name);
        child->setText(1, storage_scan::humanSize(item.size));
        child->setText(2, item.path);
        child->setText(3, QStringLiteral("%1 ｜ 画像：%2").arg(item.why, item.profile));
        QString how = QStringLiteral("%1 ｜ 风险：%2").arg(item.action, item.tier);
        if (!item.closeFirst.isEmpty()) {
            how += L(" ｜ 建议先关闭：") + item.closeFirst.join(L("、"));
        }
        child->setText(4, how);
        child->setForeground(0, tierColor(item.tier));
        child->setData(0, Qt::UserRole, index + 1);
        child->setSizeHint(0, QSize(0, ROW_HEIGHT));
        child->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        child->setToolTip(0, item.path);
        child->setToolTip(3, child->text(3));
        child->setToolTip(4, how);
        if (item.tier == clean_rules::RISK_GREEN) {
            child->setFlags(child->flags() | Qt::ItemIsUserCheckable);
            child->setCheckState(0, Qt::Checked);
        } else {
            child->setFlags(child->flags() | Qt::ItemIsUserCheckable);
            child->setCheckState(0, Qt::Unchecked);
        }
    };

    if (m_groupMode == QLatin1String("app")) {
        QStringList order;
        QHash<QString, QVector<int>> groups;
        for (int index : visible) {
            const junkscan::JunkItem& item = m_report.items.at(index);
            const QString app = item.app.isEmpty() ? item.kind : item.app;
            if (!groups.contains(app)) {
                order << app;
            }
            groups[app] << index;
        }
        for (const QString& app : order) {
            const QVector<int>& group = groups.value(app);
            qint64 bytes = 0;
            for (int index : group) {
                bytes += m_report.items.at(index).size;
            }
            auto* top = new QTreeWidgetItem(m_tree);
            top->setText(0, app);
            top->setText(1, storage_scan::humanSize(bytes));
            top->setText(3, QString(L("%1 项")).arg(group.size()));
            QFont font = top->font(0);
            font.setBold(true);
            top->setFont(0, font);
            top->setFlags(top->flags() & ~Qt::ItemIsUserCheckable);
            addChild(top, 0);
            top->takeChildren();
            for (int index : group) {
                addChild(top, index);
            }
            top->setExpanded(true);
        }
    } else {
        const QStringList tiers = {clean_rules::RISK_GREEN, clean_rules::RISK_YELLOW, clean_rules::RISK_RED};
        for (const QString& tier : tiers) {
            QVector<int> group;
            qint64 bytes = 0;
            for (int index : visible) {
                if (m_report.items.at(index).tier == tier) {
                    group << index;
                    bytes += m_report.items.at(index).size;
                }
            }
            if (group.isEmpty()) {
                continue;
            }
            auto* top = new QTreeWidgetItem(m_tree);
            top->setText(0, itemTitle(tier));
            top->setText(1, storage_scan::humanSize(bytes));
            top->setText(3, QString(L("%1 项")).arg(group.size()));
            QFont font = top->font(0);
            font.setBold(true);
            top->setFont(0, font);
            top->setForeground(0, tierColor(tier));
            top->setFlags(top->flags() & ~Qt::ItemIsUserCheckable);
            for (int index : group) {
                addChild(top, index);
            }
            top->setExpanded(true);
        }
    }

    if (m_showIgnored && !ignored.isEmpty()) {
        qint64 bytes = 0;
        for (int index : ignored) {
            bytes += m_report.items.at(index).size;
        }
        auto* top = new QTreeWidgetItem(m_tree);
        top->setText(0, L("● 已忽略 —— 不再提醒（右键可取消忽略）"));
        top->setText(1, storage_scan::humanSize(bytes));
        QFont font = top->font(0);
        font.setBold(true);
        top->setFont(0, font);
        top->setForeground(0, theme::palette().faint);
        top->setFlags(top->flags() & ~Qt::ItemIsUserCheckable);
        for (int index : ignored) {
            const junkscan::JunkItem& item = m_report.items.at(index);
            auto* child = new QTreeWidgetItem(top);
            child->setText(0, item.name);
            child->setText(1, storage_scan::humanSize(item.size));
            child->setText(2, item.path);
            child->setText(3, L("已忽略 ｜ ") + item.why);
            child->setText(4, L("右键「取消忽略这一项」可以恢复"));
            child->setForeground(0, theme::palette().faint);
            child->setData(0, Qt::UserRole, -1);
            child->setFlags(child->flags() & ~Qt::ItemIsUserCheckable);
            top->addChild(child);
        }
        top->setExpanded(true);
    }

    m_tree->blockSignals(false);
    updateSelection();
}

void CleanWindow::updateSelection() {
    const QVector<junkscan::JunkItem> selected = selectedItems();
    qint64 bytes = 0;
    int green = 0;
    int yellow = 0;
    int red = 0;
    for (const junkscan::JunkItem& item : selected) {
        bytes += item.size;
        if (item.tier == clean_rules::RISK_GREEN) {
            ++green;
        } else if (item.tier == clean_rules::RISK_YELLOW) {
            ++yellow;
        } else {
            ++red;
        }
    }
    QString detail = QString(L("绿 %1 / 黄 %2")).arg(green).arg(yellow);
    if (red > 0) {
        detail += QString(L(" / 红 %1")).arg(red);
    }
    m_selectedLabel->setText(QString(L("已选 %1 项（%2）· 约 %3"))
                                 .arg(selected.size())
                                 .arg(detail, storage_scan::humanSize(bytes)));
    m_btnClean->setEnabled(!m_busy && !selected.isEmpty());
}

void CleanWindow::selectGreen() {
    m_tree->blockSignals(true);
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem* top = m_tree->topLevelItem(i);
        for (int j = 0; j < top->childCount(); ++j) {
            QTreeWidgetItem* child = top->child(j);
            const int index = child->data(0, Qt::UserRole).toInt();
            if (index <= 0) {
                continue;
            }
            const QString tier = m_report.items.at(index - 1).tier;
            if (tier == clean_rules::RISK_RED) {
                child->setCheckState(0, Qt::Unchecked);
            } else {
                child->setCheckState(0, tier == clean_rules::RISK_GREEN ? Qt::Checked : Qt::Unchecked);
            }
        }
    }
    m_tree->blockSignals(false);
    updateSelection();
}

void CleanWindow::setAllChecked(bool checked) {
    m_tree->blockSignals(true);
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem* top = m_tree->topLevelItem(i);
        for (int j = 0; j < top->childCount(); ++j) {
            QTreeWidgetItem* child = top->child(j);
            const int index = child->data(0, Qt::UserRole).toInt();
            if (index <= 0) {
                continue;
            }
            if (checked && m_report.items.at(index - 1).tier == clean_rules::RISK_RED) {
                continue;
            }
            child->setCheckState(0, checked ? Qt::Checked : Qt::Unchecked);
        }
    }
    m_tree->blockSignals(false);
    updateSelection();
}

QStringList CleanWindow::confirmLines(const QVector<junkscan::JunkItem>& items) const {
    qint64 total = 0;
    int yellow = 0;
    int red = 0;
    for (const junkscan::JunkItem& item : items) {
        total += item.size;
        if (item.tier == clean_rules::RISK_YELLOW) {
            ++yellow;
        } else if (item.tier == clean_rules::RISK_RED) {
            ++red;
        }
    }
    QStringList lines;
    lines << QString(L("将处理 %1 项，预计释放约 %2。")).arg(items.size()).arg(storage_scan::humanSize(total));
    lines << QString();
    lines << L("· 默认全部移入回收站，可以还原；");
    lines << L("· 程序目录里的内容只移入隔离区，可以还原；");
    lines << L("· 只有白名单内的临时文件才会被永久删除；");
    lines << L("· 微信 / QQ 数据目录与系统目录会被安全规则拦下，不会被碰。");
    if (yellow > 0) {
        lines << QString();
        lines << QString(L("⚠ 其中有 %1 项是黄色（需人工判断），确认你确实要清它们。")).arg(yellow);
    }
    if (red > 0) {
        lines << QString();
        lines << QString(L("⚠ 其中有 %1 项是红色（谨慎清理）：它们可能是系统或软件正在用的内容，"
                            "动了可能影响功能；确认你了解风险、并且已经看过每一项是什么。"))
                     .arg(red);
    }
    return lines;
}

void CleanWindow::executeClean() {
    const QVector<junkscan::JunkItem> selected = selectedItems();
    if (selected.isEmpty()) {
        QMessageBox::information(this, L("提示"), L("还没勾选任何一项"));
        return;
    }
    QMessageBox box(QMessageBox::Warning, L("确认清理"), confirmLines(selected).join(QStringLiteral("\n")),
                    QMessageBox::Yes | QMessageBox::No, this);
    box.setDefaultButton(QMessageBox::No);
    if (box.exec() != QMessageBox::Yes) {
        return;
    }

    QVector<clean_exec::CleanItem> items;
    for (const junkscan::JunkItem& junk : selected) {
        clean_exec::CleanItem item;
        item.ruleId = QStringLiteral("junk:") + junk.key;
        item.name = junk.name;
        item.groupId = junk.kind;
        item.groupName = junk.kind;
        item.path = junk.path;
        item.risk = junk.tier;
        item.channel = junk.channel;
        item.isDir = junk.isDir;
        item.size = junk.size;
        item.app = junk.app;
        items << item;
    }
    const QString qdir = quarantinePath();
    setBusy(true, L("清理中…"));
    m_cleanWatcher->setFuture(QtConcurrent::run([items, qdir]() { return clean_exec::run(items, qdir); }));
}

void CleanWindow::openQuarantine() {
    QuarantineDialog dialog(quarantinePath(), this);
    dialog.exec();
}

void CleanWindow::openSelectedDir() {
    QString target;
    if (QTreeWidgetItem* child = m_tree->currentItem()) {
        const int index = child->data(0, Qt::UserRole).toInt();
        if (index > 0) {
            target = m_report.items.at(index - 1).path;
        }
    }
    if (target.isEmpty() && m_table->currentRow() >= 0 && m_table->currentRow() < m_storage.topDirs.size()) {
        target = m_storage.topDirs.at(m_table->currentRow()).path;
    }
    if (target.isEmpty()) {
        QMessageBox::information(this, L("提示"), L("先在上面选一项"));
        return;
    }
    revealPath(target);
}

void CleanWindow::copySelectedPath() {
    QString target;
    if (QTreeWidgetItem* child = m_tree->currentItem()) {
        const int index = child->data(0, Qt::UserRole).toInt();
        if (index > 0) {
            target = m_report.items.at(index - 1).path;
        }
    }
    if (target.isEmpty() && m_table->currentRow() >= 0 && m_table->currentRow() < m_storage.topDirs.size()) {
        target = m_storage.topDirs.at(m_table->currentRow()).path;
    }
    if (target.isEmpty()) {
        QMessageBox::information(this, L("提示"), L("先选一项"));
        return;
    }
    QApplication::clipboard()->setText(target);
    m_status->setText(QString(L("已复制：%1")).arg(target.left(80)));
}

void CleanWindow::toggleIgnoreCurrent() {
    QTreeWidgetItem* child = m_tree->currentItem();
    if (child == nullptr) {
        return;
    }
    const int index = child->data(0, Qt::UserRole).toInt();
    if (index <= 0) {
        return;
    }
    const junkscan::JunkItem item = m_report.items.at(index - 1);
    if (ignore_list::isIgnored(item.key, item.path)) {
        const int removed = ignore_list::removeMatching(item.key, item.path);
        m_status->setText(QString(L("已取消忽略：%1（%2 条）")).arg(item.name).arg(removed));
    } else {
        ignore_list::add(item.key, item.path, item.name);
        m_status->setText(QString(L("已忽略：%1（可在「显示已忽略」里恢复）")).arg(item.name));
    }
    rebuildTree();
}
