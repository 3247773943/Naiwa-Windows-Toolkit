#pragma once

#include <QDialog>

class Config;
class QCheckBox;

// 启动时发现新版本用的小弹窗：能直接打开发布页，也能只跳过这一个版本。
class UpdateDialog : public QDialog {
    Q_OBJECT

public:
    UpdateDialog(QWidget* parent, Config* config, const QString& tag, const QString& url,
                 const QString& notes);

private:
    Config* m_config = nullptr;
    QString m_tag;
    QCheckBox* m_skip = nullptr;
};
