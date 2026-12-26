#pragma once

#include "Config.h"
#include "MemoryTools.h"

#include <QJsonArray>
#include <QMap>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPair>
#include <QVector>

struct ChatTurn {
    QString role; // user / assistant
    QString text;
};

class MemoryStore;
class QNetworkReply;

class LlmClient : public QObject {
    Q_OBJECT
public:
    explicit LlmClient(QObject* parent = nullptr);

    void configure(const LlmConfig& cfg) { m_cfg = cfg; }
    const LlmConfig& config() const { return m_cfg; }
    void setMemory(MemoryStore* store, const MemoryConfig& cfg);

    // turnHint：客户端规则层（显式记忆 / 预检索）给本轮的补充说明
    // allowTools=false：这一轮已经由客户端确定性地做完了记忆操作，别再让模型插一脚
    void send(const QString& userText, const QString& turnHint = QString(), bool allowTools = true);
    void cancel();
    void resetHistory();
    bool busy() const { return m_reply != nullptr; }
    const QVector<ChatTurn>& history() const { return m_history; }

signals:
    void started();
    void delta(const QString& text);
    // 本轮已吐出的内容作废：模型发的是记忆工具调用，不是回复
    void retracted();
    void toolCalled(const QString& name, const QString& args, const QString& result, const QString& source);
    void finished(const QString& fullText, double tokensPerSec);
    void failed(const QString& reason);
    void aborted();

private:
    QJsonArray buildMessages(const QString& userText, const QString& hint) const;
    QString systemText(const QString& hint) const;

    void postChat(bool withTools);
    void onReadyRead();
    void onFinished();
    void handleLine(const QByteArray& line);
    void feedText(const QString& piece);
    void collectOllamaTools(const QJsonObject& msg);
    void collectOpenAiTools(const QJsonArray& arr);
    bool wantsToolRound(QVector<MemToolCall>* calls) const;
    void startToolRound();
    void finishUp(bool ok, const QString& err = QString());
    void resetStream();
    void dropReply();

    LlmConfig m_cfg;
    MemoryConfig m_memCfg;
    MemoryStore* m_mem = nullptr;

    QNetworkAccessManager m_nam;
    QNetworkReply* m_reply = nullptr;
    QByteArray m_rx;
    QJsonArray m_messages;

    QString m_raw;      // 本轮完整输出（含协议标记）
    int m_emitted = 0;  // 已经推进 UI 的字符数
    bool m_holding = false; // 疑似协议标记，暂停推送

    QString m_pendingUser;
    QVector<ChatTurn> m_history;

    QVector<MemToolCall> m_toolCalls;
    QMap<int, QPair<QString, QString>> m_toolAcc; // OpenAI 增量：index -> (name, arguments)

    int m_toolRounds = 0;
    bool m_allowTools = true;
    qint64 m_t0 = 0;
    int m_completionTokens = 0;
    double m_serverTps = 0.0;
    bool m_done = false;
    bool m_cancelled = false;
};
