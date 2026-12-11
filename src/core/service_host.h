// 备忘：服务端只做三件事——注册 SCM、在命名管道上应答、把日志写到 ProgramData。
// 提醒（Qt）：这个文件会被 --service 早分支调用，绝不能 include 任何 QWidget/QApplication 头。
#pragma once

#include <QString>

#include <atomic>

namespace service_host {

QString serviceName();
QString serviceDisplayName();
QString serviceDescription();
QString pipeName();
QString logFilePath();

// 写一行服务日志： <日期> <时间> [pid=N] <msg>；目录不存在会尝试创建，失败则静默。
void logLine(const QString& message);

// 由 SCM 调用的阻塞入口；从命令行 --service 调用。不是服务环境时记录 1063 后返回。
void runAsService();

// 管道循环：stop 置真或 wakePipe() 后退出。返回 0 表示正常退出。
int runPipeLoop(std::atomic_bool* stop, const QString& pipeName = QString());

// 以一次空连接叫醒阻塞在 ConnectNamedPipe 的服务线程。
void wakePipe(const QString& pipeName = QString());

}  // namespace service_host
