#pragma once

#include "core/update_checker.h"

#include <QDialog>
#include <QString>

class Config;
class QCheckBox;
class QFile;
class QLabel;
class QNetworkAccessManager;
class QNetworkReply;
class QProgressBar;
class QPushButton;

// 启动时发现新版本用的小弹窗：能下载安装包、校验哈希、拉起安装器，也能只跳过这个版本。
class UpdateDialog : public QDialog {
    Q_OBJECT

public:
    UpdateDialog(QWidget* parent, Config* config, const UpdateInfo& info);
    ~UpdateDialog() override;

private:
    void onPrimary();
    void startDownload();
    void cancelDownload();
    void installDownloaded();
    void finishDownload();
    void openReleasePage();
    void setStatus(const QString& text);
    QString targetDirectory() const;
    QString targetFile() const;

    Config* m_config = nullptr;
    UpdateInfo m_info;
    const UpdateAsset* m_asset = nullptr;
    QCheckBox* m_skip = nullptr;
    QLabel* m_status = nullptr;
    QProgressBar* m_progress = nullptr;
    QPushButton* m_primary = nullptr;
    QPushButton* m_later = nullptr;
    QPushButton* m_open = nullptr;
    QNetworkAccessManager* m_network = nullptr;
    QNetworkReply* m_reply = nullptr;
    QFile* m_file = nullptr;
    class QCryptographicHash* m_hash = nullptr;
    QString m_downloadedPath;
    qint64 m_received = 0;
    bool m_downloading = false;
    bool m_canceled = false;
};
