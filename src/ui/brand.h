#pragma once

#include <QIcon>
#include <QPixmap>

QIcon makeBrandIcon(int size = 64);
QPixmap makeBrandPixmap(int size = 64);

// 备忘：旧清理窗口还在叫 ballIcon，迁移期给个同名入口。
inline QIcon ballIcon() { return makeBrandIcon(32); }

// 备忘：旧清理模块用的是 brand::ballIcon()，迁移期保留这层名字。
namespace brand {
inline QIcon ballIcon() { return makeBrandIcon(32); }
} // namespace brand
