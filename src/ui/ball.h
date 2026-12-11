// 备忘：球体三态（漂浮 / 贴边 / 展开）都靠 applyState 收口，奶娃皮肤另走 ball_naiva.cpp。
// 提醒（数据结构）：State 只有三个值，加态要同时改 applyState / sizeForState / startMorph，m_edge 0=none 1=左 2=右 3=上 4=下。
#pragma once

#include "core/boost.h"
#include "core/meminfo.h"
#include "ui/naiva.h"
#include "ui/naiva_anim.h"

#include <QElapsedTimer>
#include <QMenu>
#include <QPoint>
#include <QPointF>
#include <QVector>
#include <QWidget>

class CampusWindow;
class CleanWindow;
class ClipListener;
class ClipStore;
class ClipWindow;
class Config;
class SettingsWindow;
class ToastWindow;
class WavPlayer;

class BallWindow : public QWidget {
    Q_OBJECT

public:
    enum State { Floating, Snapped, Expanded };

    explicit BallWindow(Config* config, QWidget* parent = nullptr);
    ~BallWindow() override;

    void boostNow();
    bool isBusy() const { return m_busy; }
    int currentPercent() const { return m_mem.valid ? m_mem.percent : -1; }
    QString skinName() const { return m_skin; }
    bool isNaiva() const { return m_skin == QLatin1String("naiva"); }
    void applySkin();
    void toastPlaceholder(const QString& what);
    void openSettings();
    void openCleanWindow();
    void attachClipboard(ClipStore* store, ClipListener* listener);
    void openClipWindow();
    void openCampusWindow();
    void showToast(const QString& text, const QString& sub, bool large);
    void captureDebug(const QString& dir);

    static QPoint clampPosition(const QPoint& pos, const QSize& size, const QRect& area);
    static QPoint flushPosition(const QPoint& center, const QSize& size, const QRect& area, int edge);

signals:
    void percentChanged(int percent);
    void busyChanged(bool busy);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private slots:
    void onPollMem();
    void onPollDisk();
    void onAnimTick();
    void onHoverTick();
    void onMorphTick();
    void onCollapse();
    void onBoostFinished(const BoostResult& result);
    void onNaivaTick();
    void onNaivaAnimTick();
    void onConfigChanged(const QString& key);

private:
    QRect screenArea() const;
    QSize barSize() const;
    QSize visualSize() const;
    QSize sizeForState(State state) const;
    void applyState(State state, bool instant = false);
    void startMorph(State state);
    void restoreGeometry();
    void attachToEdge(int edge);
    int nearestEdge() const;
    int edgeDistance() const;

    void paintBall(QPainter& p);
    void paintBar(QPainter& p);

    // ---- 奶娃皮肤（实现见 ball_naiva.cpp）
    QSize naivaVisualSize() const;
    QRect naivaBounds() const;
    void naivaApplyGeometry();
    void naivaResetState();
    void naivaPaint(QPainter& p);
    QPixmap naivaFrame();
    void naivaStartAnim(const QString& name);
    void naivaStopAnim();
    bool naivaAnimActive() const { return m_animMeta.valid; }
    void naivaFinishRelease();
    void naivaPlayAudio(const naiva::AnimMeta& meta);
    void extendSkinMenu(QMenu* menu);
    void setSkinVolume(int percent);
    void resetSkinSettings();
    qint64 nowMs() const { return m_clock.isValid() ? m_clock.elapsed() : 0; }

    Config* m_config = nullptr;
    ToastWindow* m_toast = nullptr;
    SettingsWindow* m_settings = nullptr;
    CleanWindow* m_clean = nullptr;
    ClipWindow* m_clipWindow = nullptr;
    CampusWindow* m_campus = nullptr;
    ClipStore* m_clipStore = nullptr;
    ClipListener* m_clipListener = nullptr;
    QMenu* m_menu = nullptr;
    WavPlayer* m_audio = nullptr;

    int m_diameter = 88;
    State m_state = Floating;
    int m_edge = 0;  // 0=none 1=left 2=right 3=top 4=bottom

    MemInfo m_mem;
    DiskInfo m_disk;
    bool m_diskLow = false;

    bool m_hovered = false;
    qreal m_hoverScale = 1.0;
    qreal m_hoverTarget = 1.0;

    bool m_busy = false;
    int m_spin = 0;
    qreal m_pulseT = -1.0;

    bool m_pressed = false;
    bool m_moved = false;
    QPoint m_pressGlobal;
    QPoint m_pressOrigin;

    // morph
    bool m_morphing = false;
    QRect m_morphFrom;
    QRect m_morphTo;
    qreal m_morphProgress = 0.0;

    // 皮肤
    QString m_skin = QStringLiteral("default");
    naiva::Sprites m_sprites;
    bool m_naivaHover = false;
    bool m_naivaDrag = false;
    bool m_naivaDragMoved = false;
    bool m_naivaFacingLeft = false;
    bool m_naivaFlying = false;
    QPointF m_naivaVel;
    QVector<naiva::Sample> m_naivaSamples;
    naiva::AnimMeta m_animMeta;
    QString m_animName;
    int m_animIndex = 0;
    naiva::FrameCache m_frameCache;
    bool m_capturing = false;

    QElapsedTimer m_clock;
    QElapsedTimer m_animClock;
    qint64 m_lastBoostMs = -1000000;

    class QTimer* m_memTimer = nullptr;
    class QTimer* m_diskTimer = nullptr;
    class QTimer* m_animTimer = nullptr;
    class QTimer* m_hoverTimer = nullptr;
    class QTimer* m_morphTimer = nullptr;
    class QTimer* m_collapseTimer = nullptr;
    class QTimer* m_pulseTimer = nullptr;
    class QTimer* m_physTimer = nullptr;
    class QTimer* m_naivaAnimTimer = nullptr;
};
