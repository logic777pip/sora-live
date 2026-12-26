#pragma once

#include <QString>

// 统一日志出口。
//
// Windows GUI 子系统没有控制台，qInfo/qWarning 默认全部丢弃，
// 导致 VAD / AEC / TTS 的内部诊断在排障时看不到。
// 这里安装一个 Qt 消息处理器，把所有级别（除 debug）按
// "[HH:mm:ss.zzz] 内容" 落到 logs/sora-live.log，格式与 AppController::log 一致。
//
// 注意：安装后 AppController::log 只负责调用 qInfo，不要再自己写文件，
// 否则同一行会被写两次。
namespace AppLog {

// 幂等；logDir 为空时使用 <appDir>/logs
void install(const QString& appDir);

QString filePath();

} // namespace AppLog
