#include "ui/clip_actions.h"

#include "core/clip_store.h"
#include "services/clip_listener.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QImage>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QUrl>

namespace clip_actions {

namespace {

bool confirmSensitive(QWidget* parent) {
    QMessageBox box(QMessageBox::Question, QStringLiteral("确认复制敏感内容"),
                    QStringLiteral("这条内容被标记为敏感（可能是密码、身份证或卡号），确认要复制到剪贴板吗？"),
                    QMessageBox::NoButton, parent);
    QPushButton* ok = box.addButton(QStringLiteral("仍要复制"), QMessageBox::AcceptRole);
    box.addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
    box.exec();
    return box.clickedButton() == ok;
}

}  // namespace

bool copyToClipboard(const ClipItem& item, ClipListener* listener, QWidget* parent, QString* message) {
    const auto fail = [message](const QString& text) {
        if (message != nullptr) {
            *message = text;
        }
        return false;
    };

    if (item.id == 0) {
        return fail(QStringLiteral("没有选中内容。"));
    }
    if (item.sensitive && !confirmSensitive(parent)) {
        return fail(QStringLiteral("已取消复制。"));
    }

    QClipboard* clipboard = QGuiApplication::clipboard();
    if (item.isImage()) {
        const QImage image(item.imagePath);
        if (image.isNull()) {
            return fail(QStringLiteral("图片文件已经找不到了。"));
        }
        clipboard->setImage(image);
    } else if (item.isFiles()) {
        QList<QUrl> urls;
        for (const QString& path : item.files()) {
            urls << QUrl::fromLocalFile(path);
        }
        if (urls.isEmpty()) {
            return fail(QStringLiteral("文件路径已经找不到了。"));
        }
        auto* mime = new QMimeData();
        mime->setUrls(urls);
        clipboard->setMimeData(mime);
    } else {
        if (item.content.isEmpty()) {
            return fail(QStringLiteral("这条内容为空。"));
        }
        clipboard->setText(item.content);
        if (listener != nullptr) {
            listener->markSelfWrite(item.content);
        }
    }

    if (message != nullptr) {
        *message = QStringLiteral("已复制到剪贴板。");
    }
    return true;
}

}  // namespace clip_actions
