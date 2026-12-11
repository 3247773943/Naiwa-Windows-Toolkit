// 备忘：更新弹窗只负责展示和下载安装；网络全部走 services/updater，界面线程不碰 socket。
#pragma once

#include "services/updater.h"

#include <QDialog>
#include <QFutureWatcher>
#include <memory>

class Config;
class QCheckBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QTextEdit;

class UpdateDialog : public QDialog {
    Q_OBJECT

public:
    explicit UpdateDialog(Config* config, const updater::UpdateInfo& info, QWidget* parent = nullptr);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void buildUi();
    void startDownload();
    void onDownloadFinished();
    void onProgress(qint64 done, qint64 total);
    void askInstall();
    void installNow();
    void openPage();
    void applySkip();
    void setStatus(const QString& text, bool error = false);
    void refreshButtonState();

    Config* m_config = nullptr;
    updater::UpdateInfo m_info;
    QLabel* m_subtitle = nullptr;
    QLabel* m_status = nullptr;
    QLabel* m_note = nullptr;
    QTextEdit* m_notes = nullptr;
    QProgressBar* m_progress = nullptr;
    QCheckBox* m_skip = nullptr;
    QPushButton* m_updateButton = nullptr;
    QPushButton* m_laterButton = nullptr;
    QPushButton* m_pageButton = nullptr;
    QFutureWatcher<QString>* m_downloadWatcher = nullptr;
    std::shared_ptr<std::atomic_bool> m_cancel;
    QString m_installer;
    bool m_downloading = false;
    bool m_installing = false;
};
