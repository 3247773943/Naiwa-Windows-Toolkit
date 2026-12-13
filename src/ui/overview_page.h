#pragma once

#include <QHash>
#include <QPoint>
#include <QWidget>

class Config;
class QLabel;
class QPushButton;
class ModuleCard;

class OverviewPage : public QWidget {
    Q_OBJECT

public:
    explicit OverviewPage(Config* config, QWidget* parent = nullptr);

    void reload();
    void setBoostSummary(const QString& text);

private:
    void editUserName();
    void togglePin(const QString& id, bool pinned);
    void refreshPins();

signals:
    void boostRequested();
    void ballRequested();
    void moduleRequested(const QString& id);
    void moduleDragged(const QString& id, const QPoint& globalPos);
    void pinsChanged();

private:
    QLabel* m_heroPercent = nullptr;
    QLabel* m_heroDetail = nullptr;
    QLabel* m_heroHint = nullptr;
    QLabel* m_statMem = nullptr;
    QLabel* m_statAvail = nullptr;
    QLabel* m_statBoost = nullptr;
    QLabel* m_lastBoost = nullptr;
    QPushButton* m_userName = nullptr;
    ModuleCard* m_ballCard = nullptr;
    QHash<QString, ModuleCard*> m_cards;
    Config* m_config = nullptr;
};
