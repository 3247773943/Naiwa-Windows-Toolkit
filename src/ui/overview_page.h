#pragma once

#include <QHash>
#include <QPoint>
#include <QVector>
#include <QWidget>

class Config;
class QLabel;
class QPushButton;
class QTimer;
class ModuleCard;
class Sparkline;

class OverviewPage : public QWidget {
    Q_OBJECT

public:
    explicit OverviewPage(Config* config, QWidget* parent = nullptr);

    void reload();
    void refreshDisk();
    void setBoostSummary(const QString& text);
    void setMemorySample(int percent, quint64 usedMB, quint64 totalMB, const QVector<int>& history);
    void setClipboardSummary(int today, int total, qint64 bytes);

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
    void diskRequested();
    void clipboardRequested();
    void updateRequested();

private:
    QLabel* m_heroPercent = nullptr;
    QLabel* m_heroDetail = nullptr;
    QLabel* m_heroHint = nullptr;
    Sparkline* m_spark = nullptr;
    QLabel* m_memValue = nullptr;
    QLabel* m_memHint = nullptr;
    QLabel* m_diskValue = nullptr;
    QLabel* m_diskHint = nullptr;
    QLabel* m_clipValue = nullptr;
    QLabel* m_clipHint = nullptr;
    QLabel* m_versionValue = nullptr;
    QLabel* m_versionHint = nullptr;
    QLabel* m_lastBoost = nullptr;
    QTimer* m_diskTimer = nullptr;
    QPushButton* m_userName = nullptr;
    ModuleCard* m_ballCard = nullptr;
    QHash<QString, ModuleCard*> m_cards;
    Config* m_config = nullptr;
};
