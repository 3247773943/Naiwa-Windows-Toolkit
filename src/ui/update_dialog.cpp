#include "ui/update_dialog.h"

#include "core/config.h"
#include "core/theme.h"
#include "core/version.h"

#include <QCheckBox>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

UpdateDialog::UpdateDialog(QWidget* parent, Config* config, const QString& tag, const QString& url,
                           const QString& notes)
    : QDialog(parent), m_config(config), m_tag(tag) {
    setWindowTitle(QStringLiteral("发现新版本"));
    setModal(false);
    resize(560, 420);

    const theme::Palette palette = theme::palette();
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(22, 20, 22, 18);
    layout->setSpacing(12);

    auto* title = new QLabel(QStringLiteral("奶娃工作台有新版本"), this);
    title->setStyleSheet(theme::titleStyle());
    layout->addWidget(title);

    auto* version = new QLabel(QStringLiteral("当前 v%1 · 最新 %2")
                                   .arg(QString::fromLatin1(app::VERSION), tag),
                               this);
    version->setStyleSheet(QStringLiteral("color:%1;").arg(palette.muted.name()));
    layout->addWidget(version);

    auto* body = new QTextBrowser(this);
    QString text = notes.trimmed();
    if (text.isEmpty()) {
        body->setPlainText(QStringLiteral("发布页上写了这个版本的改动，点下面的按钮去看看。"));
    } else {
        // 发布说明第一行是「# 奶娃工作台 vX 发布说明」，弹窗自己已经有标题，去掉这行再渲染。
        text = text.left(1600);
        const QStringList lines = text.split(QLatin1Char('\n'));
        if (!lines.isEmpty() && lines.first().startsWith(QStringLiteral("# "))) {
            text = lines.mid(1).join(QLatin1Char('\n')).trimmed();
        }
        body->setMarkdown(text);
    }
    body->setOpenExternalLinks(false);
    body->setStyleSheet(QStringLiteral("QTextBrowser{background:%1;border:1px solid %2;border-radius:10px;"
                                       "padding:10px;color:%3;}")
                            .arg(palette.surfaceAlt.name(), palette.border.name(), palette.text.name()));
    layout->addWidget(body, 1);

    m_skip = new QCheckBox(QStringLiteral("这个版本先不提醒"), this);
    m_skip->setStyleSheet(QStringLiteral("color:%1;").arg(palette.muted.name()));
    layout->addWidget(m_skip);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch();
    auto* later = new QPushButton(QStringLiteral("以后再说"), this);
    later->setObjectName(QStringLiteral("Ghost"));
    later->setCursor(Qt::PointingHandCursor);
    buttons->addWidget(later);
    auto* open = new QPushButton(QStringLiteral("打开发布页"), this);
    open->setObjectName(QStringLiteral("Primary"));
    open->setCursor(Qt::PointingHandCursor);
    buttons->addWidget(open);
    layout->addLayout(buttons);

    connect(later, &QPushButton::clicked, this, &QDialog::reject);
    connect(open, &QPushButton::clicked, this, [this, url] {
        QDesktopServices::openUrl(QUrl(url));
        accept();
    });

    // 关闭或“以后再说”时，只有勾了才记住；不勾下次启动还会提。
    connect(this, &QDialog::rejected, this, [this] {
        if (m_skip != nullptr && m_skip->isChecked() && m_config != nullptr) {
            m_config->set(QStringLiteral("update.skipped_version"), m_tag);
            m_config->save();
        }
    });
}
