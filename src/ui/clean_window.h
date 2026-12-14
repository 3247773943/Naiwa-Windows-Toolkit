// 备忘：清理窗口只负责「给你看、让你选」，真正删东西全部交给 clean_exec，窗口里不写删除逻辑。
// 提醒（Qt）：扫描和清理都会卡住主线程，必须丢进 QtConcurrent 里跑，界面只收结果刷新。
#pragma once

#include "core/clean_exec.h"
#include "core/storage_scan.h"
#include "services/junkscan.h"

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QMutex>
#include <QWidget>

#include <atomic>
#include <memory>

class QCheckBox;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QTableWidget;
class QTextEdit;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;
class Config;
class EmptyState;

// 提醒（数据结构）：容量条只吃五个数（总/可用/绿/黄/红），系统与其他由它自己算差值。
class SegmentedBar : public QWidget {
public:
    explicit SegmentedBar(QWidget* parent = nullptr);
    void setData(qint64 total, qint64 freeBytes, qint64 green, qint64 yellow, qint64 red);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    qint64 m_total = 0;
    qint64 m_free = 0;
    qint64 m_green = 0;
    qint64 m_yellow = 0;
    qint64 m_red = 0;
};

struct CleanLoadResult {
    storage_scan::StorageReport storage;
    junkscan::JunkReport junk;
};

struct StorageAnalysisResult {
    storage_scan::StorageReport dirs;
    storage_scan::LargeFileReport large;
};

class UsageBars : public QWidget {
public:
    explicit UsageBars(QWidget* parent = nullptr);
    void setItems(const QVector<storage_scan::DirUsage>& items);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QVector<storage_scan::DirUsage> m_items;
};

// 提醒（数据结构）：工作线程只往这里写 done/total/path，界面用 150ms 定时器读；
// 两边都被 mutex 保护，这样跨线程就不用为了「刷新一个百分比」去发跨线程信号。
struct ScanProgress {
    QMutex mutex;
    int done = 0;
    int total = 0;
    QString path;
    bool junkPhase = false;
    std::atomic<qint64> bytesScanned{0};   // 分析阶段持续累加，用来算真实百分比
    qint64 bytesUsed = 0;                  // 本卷已用字节，分母
};

class CleanWindow : public QWidget {
    Q_OBJECT
public:
    explicit CleanWindow(Config* config, QWidget* parent = nullptr);

    void refreshAll();
    bool isBusy() const { return m_busy; }
    bool hasData() const { return m_hasStorage || m_hasReport; }

private:
    void buildUi();
    void applyStorage(const storage_scan::StorageReport& report);
    void applyJunk(const junkscan::JunkReport& report);
    void rebuildTree();
    void updateSelection();
    void setBusy(bool busy, const QString& label, bool scanning = false);
    void startLoad(bool deep);
    void startAnalysis();
    void applyAnalysis(const StorageAnalysisResult& result);
    void updateScanProgress();

    QVector<junkscan::JunkItem> selectedItems() const;
    void selectGreen();
    void setAllChecked(bool checked);
    void executeClean();
    void openQuarantine();
    void openSelectedDir();
    void copySelectedPath();
    void toggleIgnoreCurrent();
    QStringList confirmLines(const QVector<junkscan::JunkItem>& items) const;
    QString quarantinePath() const;

    static QColor tierColor(const QString& tier);
    static QString itemTitle(const QString& tier);

    Config* m_config = nullptr;

    storage_scan::StorageReport m_storage;
    junkscan::JunkReport m_report;
    bool m_hasStorage = false;
    bool m_hasReport = false;
    bool m_showIgnored = false;
    QString m_groupMode = QStringLiteral("app");
    bool m_busy = false;
    bool m_deepScan = false;
    std::shared_ptr<std::atomic_bool> m_cancel;
    std::shared_ptr<ScanProgress> m_progress;
    QTimer* m_scanTimer = nullptr;
    QElapsedTimer m_scanClock;

    SegmentedBar* m_bar = nullptr;
    QLabel* m_legend = nullptr;
    QTextEdit* m_insight = nullptr;
    QTextEdit* m_advice = nullptr;
    QTableWidget* m_table = nullptr;
    QTreeWidget* m_tree = nullptr;
    QLabel* m_emptyHint = nullptr;
    EmptyState* m_emptyState = nullptr;
    QComboBox* m_analysisDrive = nullptr;
    QPushButton* m_btnAnalyze = nullptr;
    QPushButton* m_btnAnalyzeCancel = nullptr;
    QProgressBar* m_analysisBar = nullptr;
    QLabel* m_analysisStatus = nullptr;
    UsageBars* m_usageBars = nullptr;
    QTableWidget* m_largeTable = nullptr;
    QLabel* m_status = nullptr;
    QLabel* m_selectedLabel = nullptr;
    QProgressBar* m_scanBar = nullptr;
    QPushButton* m_btnRefresh = nullptr;
    QPushButton* m_btnDeep = nullptr;
    QPushButton* m_btnClean = nullptr;
    QPushButton* m_btnQuarantine = nullptr;
    QPushButton* m_btnOpenDir = nullptr;
    QPushButton* m_btnCopyPath = nullptr;
    QComboBox* m_groupCombo = nullptr;
    QCheckBox* m_chkIgnored = nullptr;

    QFutureWatcher<CleanLoadResult>* m_loadWatcher = nullptr;
    QFutureWatcher<StorageAnalysisResult>* m_analysisWatcher = nullptr;
    QFutureWatcher<clean_exec::CleanReport>* m_cleanWatcher = nullptr;
    std::shared_ptr<std::atomic_bool> m_analysisCancel;
};
