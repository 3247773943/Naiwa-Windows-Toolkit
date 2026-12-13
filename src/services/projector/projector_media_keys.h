// 备忘：只在前台窗口属于本次投屏时拦截四个方向键，其他时候完全不碰键盘。
#pragma once

#include <QObject>
#include <QSet>
#include <QThreadPool>

#include <windows.h>

namespace projector {

class ProjectorMediaKeys : public QObject {
    Q_OBJECT

public:
    explicit ProjectorMediaKeys(QObject* parent = nullptr);
    ~ProjectorMediaKeys() override;

    bool start(const QString& serial, quintptr targetWindow, QString* error = nullptr);
    void setTarget(quintptr targetWindow);
    void stop();
    bool active() const;

private:
    void handleDown(int vk);
    void handleUp(int vk);
    static LRESULT CALLBACK hookProc(int code, WPARAM wParam, LPARAM lParam);

    QString m_serial;
    quintptr m_target = 0;
    QThreadPool m_pool;
    QSet<int> m_down;
    bool m_rightHeld = false;
    void* m_hook = nullptr;
};

}  // namespace projector
