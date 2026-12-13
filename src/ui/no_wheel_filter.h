#pragma once

#include <QComboBox>
#include <QEvent>
#include <QObject>
#include <QWidget>

// 下拉框只允许点开再选，鼠标滚轮经过时不能顺手改掉设置。
// 装在 QApplication 上，连下拉弹出的列表一起拦，滚页面时不会误改。
class NoWheelFilter final : public QObject {
public:
    explicit NoWheelFilter(QObject* parent = nullptr) : QObject(parent) {}

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Wheel) {
            auto* widget = qobject_cast<QWidget*>(watched);
            if (widget != nullptr && belongsToCombo(widget)) {
                event->ignore();
                return true;
            }
        }
        return QObject::eventFilter(watched, event);
    }

private:
    static bool belongsToCombo(const QWidget* widget) {
        for (const QWidget* current = widget; current != nullptr; current = current->parentWidget()) {
            if (qobject_cast<const QComboBox*>(current) != nullptr) return true;
        }
        return false;
    }
};
