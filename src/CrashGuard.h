#pragma once

#include <QString>

// 崩溃现场记录：把未捕获异常 / 访问违例 / terminate 写进 logs/crash.log，
// 便于桌宠这类常驻程序事后定位（不改变程序行为，只记录）。
namespace CrashGuard {
void install(const QString& appDir);
QString logPath();
} // namespace CrashGuard
