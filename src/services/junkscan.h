// 备忘：清单只是给人看的建议，真正删东西还是走 clean_exec 的通道校验，别在这里做任何删除。
// 提醒（Qt）：扫描是同步阻塞的，界面必须丢到 QtConcurrent 里跑，主线程只收结果。
#pragma once

#include "core/clean_exec.h"
#include "core/clean_rules.h"

#include <QString>
#include <QStringList>
#include <QVector>

namespace junkscan {

// 提醒（数据结构）：JunkItem 是给界面渲染的一行，key 用来做忽略名单，channel 决定处理方式文案。
struct JunkItem {
    QString key;
    QString name;
    QString kind;
    QString path;
    QString tier;
    QString channel;
    QString why;
    QString profile;
    QString action;
    QString app;
    QStringList closeFirst;
    bool isDir = false;
    qint64 size = 0;
    qint64 files = 0;
    QString blocked;

    bool selectable() const { return blocked.isEmpty(); }
};

struct JunkReport {
    QVector<JunkItem> items;
    int greenCount = 0;
    int yellowCount = 0;
    int redCount = 0;
    qint64 greenBytes = 0;
    qint64 yellowBytes = 0;
    qint64 redBytes = 0;
    qint64 elapsedMs = 0;
    QString mode = QStringLiteral("fast");
    bool cancelled = false;
    bool truncated = false;
    QString error;

    int count() const { return items.size(); }
};

JunkReport scan(bool deep = false, clean_exec::ProgressFn progress = clean_exec::ProgressFn(),
                clean_exec::CancelFn cancel = clean_exec::CancelFn());

QString tierTitle(const QString& tier);

}  // namespace junkscan
