#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

class MemoryStore;

// 一次记忆工具调用。三种来源共用同一个结构：
//   ① 模型的原生 tool_calls（支持 function calling 的模型）
//   ② 模型输出的文本协议 [[记住: …]] / [[回忆: …]] / [[忘记: …]]（不支持 tools 的角色模型）
//   ③ 客户端的规则命中（用户明确说「记住 …」或「你上次说的 …」）
struct MemToolCall {
    QString name; // memory_save | memory_search | memory_forget
    QJsonObject args;
    QString source; // tool | text | rule（只用于日志）

    bool valid() const { return !name.isEmpty(); }
};

class MemoryTools {
public:
    // 提供给 Ollama / OpenAI 兼容接口的 tools 定义
    static QJsonArray schema();

    // 写进 system prompt 的能力说明 + 文本协议约定
    static QString promptSection();

    static bool hasProtocol(const QString& text);
    // 从回复里抠出协议调用（取第一条）；同一条回复里出现多个时按顺序全部取出
    static QVector<MemToolCall> parseTextProtocol(const QString& text);
    // 把协议标记从正文里剥掉（给 UI / 历史用）
    static QString stripProtocol(const QString& text);

    // 规则层：用户说「记住 xxx」→ 直接落库，不等模型
    static bool matchExplicitSave(const QString& userText, QString* payload);
    // 规则层：像在翻旧账（上次 / 之前 / 我说过 / 还记得 …）
    static bool looksLikeRecall(const QString& userText);

    // 执行并返回给模型看的结果文本
    static QString execute(MemoryStore* store, const MemToolCall& call, int searchLimit);
};
