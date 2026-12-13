#pragma once

#include "ui/naiva.h"
#include "ui/naiva_anim.h"

#include <QElapsedTimer>
#include <QPoint>
#include <QPointF>
#include <QString>
#include <QVector>
#include <QWidget>

class Config;
class QLabel;
class QMenu;
class QTimer;
class WavPlayer;

class FloatingBall : public QWidget {
    Q_OBJECT

public:
    explicit FloatingBall(Config* config, QWidget* parent = nullptr);
    ~FloatingBall() override;

    void showSaved();
    void savePosition();
    void applySettings();
    void startAnimation(const QString& name);
    void stopAnimation();
    void showBoostProgress(bool deep);
    void showBoostResult(qint64 releasedBytes, bool deep);
    void showBoostError(bool deep);

signals:
    void boostRequested();
    void deepBoostRequested(const QString& strength);
    void openRequested();
    void settingsRequested();
    void clipboardRequested();
    void hideRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    QRect screenBounds() const;
    void clampToScreen();
    void applyGeometry();
    void finishRelease();
    void tickPhysics();
    void tickAnimation();
    void playAudio(const naiva::AnimMeta& meta);
    void resetState();
    void showSkinMenu(QMenu* menu);
    void showResultText(const QString& text, int timeoutMs);
    void positionResultBubble();
    void hideResultBubble();

    Config* m_config = nullptr;
    naiva::Sprites m_sprites;
    naiva::FrameCache m_frames;
    naiva::AnimMeta m_animMeta;
    QString m_animName;
    int m_animIndex = 0;
    WavPlayer* m_audio = nullptr;
    QTimer* m_physTimer = nullptr;
    QTimer* m_animTimer = nullptr;
    QTimer* m_resultTimer = nullptr;
    QTimer* m_clickTimer = nullptr;
    QLabel* m_resultBubble = nullptr;
    QElapsedTimer m_animClock;
    QElapsedTimer m_clock;
    QPoint m_pressGlobal;
    QPoint m_pressOrigin;
    QVector<naiva::Sample> m_samples;
    QPointF m_velocity;
    int m_diameter = 88;
    bool m_pressed = false;
    bool m_dragging = false;
    bool m_dragMoved = false;
    bool m_flying = false;
    bool m_facingLeft = false;
    bool m_hover = false;
    bool m_resultVisible = false;
    bool m_pendingSingleClick = false;
    QString m_resultText;
};
