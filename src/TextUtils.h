#pragma once

#include <QString>
#include <QStringList>

namespace TextUtils {

// 清洗模型输出：去特殊 token / 前缀 / markdown，统一省略号
QString cleanReply(const QString& raw);

// 按句切分，供流式 TTS 尽早出声
QStringList splitForTts(const QString& text);

// 去掉动作括号、引号、markdown，只留可朗读内容
QString ttsText(const QString& s);

// 繁体 → 简体（whisper 的 zh 输出经常是繁体，先转再送 LLM/气泡）
QString toSimplified(const QString& s);

// whisper 常见幻觉 / 空转写
bool looksLikeAsrHallucination(const QString& s);

QString randomPatLine();

} // namespace TextUtils
