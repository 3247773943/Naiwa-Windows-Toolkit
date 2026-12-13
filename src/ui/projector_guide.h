// 备忘：首次进投屏器必须看完五页说明；右上角按钮以后可随时重看。
#pragma once

#include <QWidget>

class QLabel;
class QPushButton;
class QStackedWidget;

class ProjectorGuide : public QWidget {
    Q_OBJECT

public:
    explicit ProjectorGuide(QWidget* parent = nullptr);

    void start(bool firstRun);
    bool firstRun() const { return m_firstRun; }

signals:
    void accepted();
    void closed();

private:
    void buildUi();
    void setStep(int index);
    void updateStep();
    QString pageHtml(int index) const;

    QStackedWidget* m_stack = nullptr;
    QLabel* m_stepLabel = nullptr;
    QLabel* m_titleLabel = nullptr;
    QLabel* m_pageLabel = nullptr;
    QLabel* m_hintLabel = nullptr;
    QPushButton* m_backButton = nullptr;
    QPushButton* m_nextButton = nullptr;
    QPushButton* m_closeButton = nullptr;
    int m_step = 0;
    bool m_firstRun = true;
};

