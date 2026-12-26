#pragma once

#include <QString>
#include <functional>

// 单实例守卫。
//
// 桌宠是常驻后台的程序，用户很容易重复双击图标。第二个实例会：
//   ① 再拉起一套 whisper/GPT-SoVITS（端口冲突），
//   ② 再建一个透明悬浮窗叠在第一个上面（看起来像"重影"），
//   ③ 两个进程抢同一个 config.json（位置/尺寸互相覆盖）。
//
// 这里用本地命名管道做互斥：抢到名字的是主实例；抢不到的把 "raise" 发给主实例，
// 让主实例把自己提到最前，然后自己安静退出。
namespace SingleInstance {

// 返回 true 表示"我是唯一实例，继续跑"；
// 返回 false 表示"已有实例在跑，已经通知它前置，本进程应当立刻退出"。
bool claim(const QString& key);

// 收到第二个实例的唤醒请求时回调（在主线程触发）。必须在事件循环启动后调用。
void onActivate(std::function<void()> cb);

} // namespace SingleInstance
