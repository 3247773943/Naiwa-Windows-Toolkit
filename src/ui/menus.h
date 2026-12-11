// 备忘：8 个固定项和分隔位置照抄 Python 版，别顺手重排。
#pragma once

class QMenu;
class BallWindow;

class QWidget;

QMenu* buildBallMenu(BallWindow* ball, QWidget* owner = nullptr);
