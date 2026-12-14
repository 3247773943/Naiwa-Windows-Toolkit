#pragma once

#include "services/convert/conversion_types.h"

#include <QFrame>
#include <QFutureWatcher>
#include <QHash>
#include <QVector>
#include <QWidget>

class Config;
class QCheckBox;
class QComboBox;
class QContextMenuEvent;
class QDoubleSpinBox;
class QDragEnterEvent;
class QDragLeaveEvent;
class QDragMoveEvent;
class QDropEvent;
class QLabel;
class QLineEdit;
class QPushButton;
class QRadioButton;
class QResizeEvent;
class QSlider;
class QSpinBox;
class QTableWidget;

class ConverterDropArea : public QFrame {
    Q_OBJECT
public:
    explicit ConverterDropArea(QWidget* parent = nullptr);
    void setCompact(bool compact);

signals:
    void filesDropped(const QStringList& paths);
    void browseRequested();

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void setActive(bool active);
    bool m_active = false;
    bool m_compact = false;
    QLabel* m_art = nullptr;
};

class ConverterPage : public QWidget {
    Q_OBJECT
public:
    explicit ConverterPage(Config* config, QWidget* parent = nullptr);
    ~ConverterPage() override;

    void addFiles(const QStringList& paths);
    void onShown();

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Item {
        QString id;
        QString path;
        QString displayName;
        QString parentId;
        QString extractDir;
        QString viewPath;
        QString skipReason;
        QString error;
        convert::Category category = convert::Category::Unsupported;
        qint64 bytes = 0;
        bool archive = false;
        bool expanded = false;
        bool hasView = false;
        convert::JobStatus status = convert::JobStatus::Pending;
        int progress = 0;
    };

    void buildUi();
    QWidget* buildHeader();
    QWidget* buildQueuePanel();
    QWidget* buildSettingsPanel();
    QWidget* buildOutputPanel();
    void installDropFilters();

    void addPath(const QString& path, const QString& parentId = QString());
    void askExpandArchive(const QString& id);
    void expandArchive(const QString& id);
    void collapseArchive(const QString& id);
    QString extractRootFor(const QString& id) const;

    void refreshQueue();
    void refreshDropState();
    void refreshTargets();
    void refreshParticipation();
    void refreshSettings();
    void refreshOutputDirLabel();
    void refreshSendToState();
    void refreshButtons();
    void setStatus(const QString& text, bool error = false);

    bool itemParticipates(const Item& item, const QString& target, QString* reason = nullptr) const;
    bool targetAvailable(const QString& target, int* count = nullptr) const;
    QString recommendedTarget() const;
    QStringList participatingPaths() const;
    QStringList targetCandidates() const;
    void onTargetChanged();
    void applyTargetSettings(const QString& target);
    void refreshPresets();
    void applyPreset(const QString& id);
    void refreshNamePreview();
    void refreshPdfSplit();
    bool validatePageRange(bool showHint);
    qint64 currentImageTargetBytes() const;
    qint64 currentVideoTargetBytes() const;

    void startBatch();
    void launchNext();
    void finishJob();
    convert::ConversionJob buildJobForItem(const Item& item, const QString& target,
                                           int index, int total) const;
    QVector<convert::ConversionJob> buildJobs(const QString& target);

    void removeItem(const QString& id);
    void removeSelected();
    void clearQueue();
    Item* itemById(const QString& id);
    const Item* itemById(const QString& id) const;
    int rowOf(const QString& id) const;
    void updateItemRow(const QString& id);

    QString defaultOutputDir() const;
    QString currentOutputDir() const;
    void chooseOutputDir();
    void resetOutputDir();
    void openOutputFolder();

    void openPluginCenter(const QString& highlightId = QString());
    void previewOutput(const QString& path);
    void createSendToShortcut();
    void removeSendToShortcut();

    void loadSettings();
    void saveSettings();

    Config* m_config = nullptr;

    ConverterDropArea* m_dropArea = nullptr;
    QLabel* m_dropHint = nullptr;
    QLabel* m_detectLabel = nullptr;
    QLabel* m_skippedLabel = nullptr;
    QWidget* m_queueBox = nullptr;
    QTableWidget* m_table = nullptr;
    QPushButton* m_clearButton = nullptr;

    QWidget* m_settingsPanel = nullptr;
    QComboBox* m_targetCombo = nullptr;
    QLabel* m_targetHint = nullptr;
    QWidget* m_presetRow = nullptr;
    QComboBox* m_presetCombo = nullptr;
    QLabel* m_presetExample = nullptr;
    QString m_presetCategoryKey;
    QLabel* m_participationLabel = nullptr;
    QWidget* m_imageGroup = nullptr;
    QWidget* m_videoGroup = nullptr;
    QWidget* m_audioGroup = nullptr;
    QWidget* m_pdfGroup = nullptr;
    QWidget* m_pdfImageGroup = nullptr;
    QWidget* m_archiveGroup = nullptr;
    QWidget* m_officeNote = nullptr;
    QWidget* m_frameIntervalRow = nullptr;
    QWidget* m_frameLimitRow = nullptr;
    QWidget* m_gifFpsRow = nullptr;
    QLabel* m_engineLabel = nullptr;
    QSlider* m_qualitySlider = nullptr;
    QLabel* m_qualityValue = nullptr;
    QComboBox* m_sizeCombo = nullptr;
    QComboBox* m_backgroundCombo = nullptr;
    QCheckBox* m_stripBox = nullptr;
    QDoubleSpinBox* m_frameIntervalSpin = nullptr;
    QSpinBox* m_frameLimitSpin = nullptr;
    QSpinBox* m_gifFpsSpin = nullptr;
    QComboBox* m_dpiCombo = nullptr;
    QWidget* m_imageTargetRow = nullptr;
    QCheckBox* m_imageTargetBox = nullptr;
    QSpinBox* m_imageTargetSpin = nullptr;
    QComboBox* m_imageTargetUnit = nullptr;
    QLabel* m_imageTargetHint = nullptr;
    QWidget* m_videoCompressGroup = nullptr;
    QComboBox* m_videoPresetCombo = nullptr;
    QComboBox* m_videoHeightCombo = nullptr;
    QSlider* m_videoCrfSlider = nullptr;
    QLabel* m_videoCrfValue = nullptr;
    QCheckBox* m_videoTargetBox = nullptr;
    QSpinBox* m_videoTargetSpin = nullptr;
    QComboBox* m_videoTargetUnit = nullptr;
    QLabel* m_videoEstimate = nullptr;
    QWidget* m_pdfSplitGroup = nullptr;
    QLineEdit* m_pageRangeEdit = nullptr;
    QLabel* m_pageRangeHint = nullptr;
    QLabel* m_splitCountLabel = nullptr;
    QRadioButton* m_splitOneFileRadio = nullptr;
    QRadioButton* m_splitEachPageRadio = nullptr;
    QString m_pdfPagePath;
    int m_pdfPageCount = 0;

    QWidget* m_outputPanel = nullptr;
    QLabel* m_outputDirLabel = nullptr;
    QPushButton* m_chooseOutputButton = nullptr;
    QPushButton* m_resetOutputButton = nullptr;
    QPushButton* m_openButton = nullptr;
    QPushButton* m_sendToButton = nullptr;
    QLabel* m_sendToHint = nullptr;
    QLabel* m_statusLabel = nullptr;
    QPushButton* m_startButton = nullptr;
    QWidget* m_nameTemplateRow = nullptr;
    QLineEdit* m_nameTemplateEdit = nullptr;
    QLabel* m_namePreview = nullptr;
    QLabel* m_lastResultLabel = nullptr;
    QPushButton* m_viewLastButton = nullptr;

    QVector<Item> m_items;
    QStringList m_tempDirs;
    QStringList m_lastOutputs;
    QString m_lastOutputPath;

    QVector<convert::ConversionJob> m_runQueue;
    QHash<QString, QStringList> m_jobItems;
    QFutureWatcher<convert::ConversionResult>* m_watcher = nullptr;
    QString m_currentJobId;
    int m_batchTotal = 0;
    int m_batchDone = 0;
    int m_batchFailed = 0;
    bool m_batchRunning = false;
    bool m_loading = false;
    bool m_choosingTarget = false;
    bool m_targetUserChosen = false;
};
