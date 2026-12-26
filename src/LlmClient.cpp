#include "LlmClient.h"

#include "MemoryStore.h"
#include "TextUtils.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>
#include <QDebug>
#include <algorithm>

LlmClient::LlmClient(QObject* parent) : QObject(parent)
{
    m_nam.setTransferTimeout(180000);
}

void LlmClient::setMemory(MemoryStore* store, const MemoryConfig& cfg)
{
    m_mem = store;
    m_memCfg = cfg;
}

void LlmClient::resetHistory()
{
    m_history.clear();
}

void LlmClient::resetStream()
{
    m_rx.clear();
    m_raw.clear();
    m_emitted = 0;
    m_holding = false;
    m_toolCalls.clear();
    m_toolAcc.clear();
    m_completionTokens = 0;
    m_serverTps = 0.0;
}

void LlmClient::dropReply()
{
    if (!m_reply)
        return;
    QNetworkReply* r = m_reply;
    m_reply = nullptr;
    r->disconnect(this);
    r->abort();
    r->deleteLater();
}

void LlmClient::cancel()
{
    if (!m_reply)
        return;
    m_cancelled = true;
    m_done = true;
    dropReply();
    emit aborted();
}

// ---------------------------------------------------------------- messages

QString LlmClient::systemText(const QString& hint) const
{
    QString s = m_cfg.systemPrompt;

    // 括号里的动作/拟声：显示在字幕里，但不进 TTS
    s += QStringLiteral("\n\n偶尔可以用括号补一点动作或声音，比如（咳嗽）、（挪了下被子）、（小声）。"
                        "括号里的内容不会被念出来，只显示在字幕上。");

    if (m_mem && m_mem->enabled()) {
        s += QStringLiteral("\n\n");
        s += MemoryTools::promptSection();
        if (m_memCfg.indexItems > 0) {
            const QString idx = m_mem->indexForPrompt(m_memCfg.indexItems);
            if (!idx.isEmpty())
                s += QStringLiteral("\n\n【记忆笔记里已经有的】\n") + idx;
        }
    }

    if (!hint.isEmpty())
        s += QStringLiteral("\n\n【本轮补充】\n") + hint;

    return s;
}

QJsonArray LlmClient::buildMessages(const QString& userText, const QString& hint) const
{
    QJsonArray messages;
    QJsonObject sys;
    sys[QStringLiteral("role")] = QStringLiteral("system");
    sys[QStringLiteral("content")] = systemText(hint);
    messages.append(sys);

    for (const ChatTurn& t : m_history) {
        QJsonObject m;
        m[QStringLiteral("role")] = t.role;
        if (t.role == QStringLiteral("user"))
            m[QStringLiteral("content")] = m_cfg.userPrefix + t.text;
        else
            m[QStringLiteral("content")] = t.text;
        messages.append(m);
    }

    QJsonObject user;
    user[QStringLiteral("role")] = QStringLiteral("user");
    user[QStringLiteral("content")] = m_cfg.userPrefix + userText;
    messages.append(user);
    return messages;
}

void LlmClient::send(const QString& userText, const QString& turnHint, bool allowTools)
{
    if (m_reply) {
        emit failed(QStringLiteral("上一条还在生成"));
        return;
    }
    const QString text = userText.trimmed();
    if (text.isEmpty())
        return;

    resetStream();
    m_done = false;
    m_cancelled = false;
    m_toolRounds = 0;
    m_allowTools = allowTools;
    m_pendingUser = text;
    m_t0 = QDateTime::currentMSecsSinceEpoch();
    m_messages = buildMessages(text, turnHint);

    emit started();
    postChat(true);
}

void LlmClient::postChat(bool withTools)
{
    dropReply();

    const bool ollama = m_cfg.backend == QStringLiteral("ollama");
    const bool useTools = withTools && m_allowTools && m_mem && m_mem->enabled();
    QJsonObject body;

    if (ollama) {
        QJsonObject options;
        options[QStringLiteral("temperature")] = m_cfg.temperature;
        options[QStringLiteral("top_p")] = m_cfg.topP;
        options[QStringLiteral("top_k")] = m_cfg.topK;
        options[QStringLiteral("num_ctx")] = m_cfg.numCtx;
        options[QStringLiteral("num_predict")] = m_cfg.maxTokens;
        options[QStringLiteral("repeat_penalty")] = m_cfg.repeatPenalty;
        options[QStringLiteral("repeat_last_n")] = 128;
        // ollama 在 8 GB 卡上默认只 offload 一部分层（实测 21 tok/s）。给满能到
        // 60+；前提是显存别被 TTS 占走（见 tts.device 的说明）。
        if (m_cfg.numGpu != 0)
            options[QStringLiteral("num_gpu")] = m_cfg.numGpu;
        QJsonArray stop;
        stop.append(QStringLiteral("<|im_end|>"));
        stop.append(QStringLiteral("<|im_start|>"));
        options[QStringLiteral("stop")] = stop;

        body[QStringLiteral("model")] = m_cfg.ollamaModel;
        body[QStringLiteral("messages")] = m_messages;
        body[QStringLiteral("stream")] = true;
        body[QStringLiteral("options")] = options;
        if (useTools)
            body[QStringLiteral("tools")] = MemoryTools::schema();
    } else {
        body[QStringLiteral("model")] = QStringLiteral("sora-v51");
        body[QStringLiteral("messages")] = m_messages;
        body[QStringLiteral("stream")] = true;
        body[QStringLiteral("temperature")] = m_cfg.temperature;
        body[QStringLiteral("top_p")] = m_cfg.topP;
        body[QStringLiteral("top_k")] = m_cfg.topK;
        body[QStringLiteral("max_tokens")] = m_cfg.maxTokens;
        body[QStringLiteral("repeat_penalty")] = m_cfg.repeatPenalty;
        body[QStringLiteral("cache_prompt")] = true;
        QJsonArray stop;
        stop.append(QStringLiteral("<|im_end|>"));
        stop.append(QStringLiteral("<|im_start|>"));
        body[QStringLiteral("stop")] = stop;
        QJsonObject streamOpts;
        streamOpts[QStringLiteral("include_usage")] = true;
        body[QStringLiteral("stream_options")] = streamOpts;
        if (useTools)
            body[QStringLiteral("tools")] = MemoryTools::schema();
    }

    QString base = ollama ? m_cfg.ollamaUrl : m_cfg.baseUrl;
    while (base.endsWith('/'))
        base.chop(1);
    const QString path = ollama ? QStringLiteral("/api/chat") : QStringLiteral("/v1/chat/completions");

    QNetworkRequest req(QUrl(base + path));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    m_reply = m_nam.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(m_reply, &QNetworkReply::readyRead, this, &LlmClient::onReadyRead);
    connect(m_reply, &QNetworkReply::finished, this, &LlmClient::onFinished);
}

// ---------------------------------------------------------------- streaming

void LlmClient::feedText(const QString& piece)
{
    m_raw += piece;
    if (m_holding)
        return;

    // 从最后一个已发字符的前一格开始找，防止 "[[" 被拆在两次 delta 里
    const int p = m_raw.indexOf(QStringLiteral("[["), std::max(0, m_emitted - 1));
    if (p >= 0) {
        if (p > m_emitted) {
            const QString add = m_raw.mid(m_emitted, p - m_emitted);
            m_emitted = p;
            if (!add.isEmpty())
                emit delta(add);
        }
        m_holding = true;
        return;
    }

    const QString add = m_raw.mid(m_emitted);
    if (add.isEmpty())
        return;
    m_emitted = m_raw.size();
    emit delta(add);
}

void LlmClient::onReadyRead()
{
    if (!m_reply)
        return;
    m_rx.append(m_reply->readAll());
    int idx;
    while ((idx = m_rx.indexOf('\n')) >= 0) {
        QByteArray line = m_rx.left(idx);
        m_rx.remove(0, idx + 1);
        if (line.endsWith('\r'))
            line.chop(1);
        handleLine(line);
        if (m_done)
            return;
    }
}

void LlmClient::collectOllamaTools(const QJsonObject& msg)
{
    const QJsonArray arr = msg.value(QStringLiteral("tool_calls")).toArray();
    for (const QJsonValue& v : arr) {
        const QJsonObject tc = v.toObject();
        const QJsonObject fn = tc.value(QStringLiteral("function")).toObject();
        MemToolCall c;
        c.name = fn.value(QStringLiteral("name")).toString();
        c.source = QStringLiteral("tool");
        const QJsonValue args = fn.value(QStringLiteral("arguments"));
        if (args.isObject())
            c.args = args.toObject();
        else if (args.isString()) {
            const QJsonDocument d = QJsonDocument::fromJson(args.toString().toUtf8());
            if (d.isObject())
                c.args = d.object();
        }
        if (c.valid())
            m_toolCalls.append(c);
    }
}

void LlmClient::collectOpenAiTools(const QJsonArray& arr)
{
    for (const QJsonValue& v : arr) {
        const QJsonObject tc = v.toObject();
        const int idx = tc.value(QStringLiteral("index")).toInt(m_toolAcc.size());
        QPair<QString, QString> acc = m_toolAcc.value(idx);
        const QJsonObject fn = tc.value(QStringLiteral("function")).toObject();
        if (fn.contains(QStringLiteral("name")))
            acc.first = fn.value(QStringLiteral("name")).toString();
        if (fn.contains(QStringLiteral("arguments")))
            acc.second += fn.value(QStringLiteral("arguments")).toString();
        m_toolAcc.insert(idx, acc);
    }
}

void LlmClient::handleLine(const QByteArray& lineRaw)
{
    QByteArray line = lineRaw.trimmed();
    if (line.isEmpty())
        return;
    if (line.startsWith("event:") || line.startsWith(":"))
        return;

    if (line.startsWith("data:"))
        line = line.mid(5).trimmed();
    if (line == "[DONE]") {
        finishUp(true);
        return;
    }

    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(line, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return;
    const QJsonObject obj = doc.object();

    if (m_cfg.backend == QStringLiteral("ollama")) {
        if (obj.value(QStringLiteral("error")).isString()) {
            finishUp(false, obj.value(QStringLiteral("error")).toString());
            return;
        }
        const QJsonObject msg = obj.value(QStringLiteral("message")).toObject();
        if (msg.contains(QStringLiteral("tool_calls")))
            collectOllamaTools(msg);
        const QString piece = msg.value(QStringLiteral("content")).toString();
        if (!piece.isEmpty())
            feedText(piece);
        if (obj.value(QStringLiteral("done")).toBool()) {
            m_completionTokens = obj.value(QStringLiteral("eval_count")).toInt(0);
            const double durNs = obj.value(QStringLiteral("eval_duration")).toDouble(0);
            if (durNs > 0 && m_completionTokens > 0)
                m_serverTps = m_completionTokens / (durNs / 1e9);
            finishUp(true);
        }
        return;
    }

    // llama.cpp / OpenAI 兼容
    const QJsonObject errObj = obj.value(QStringLiteral("error")).toObject();
    if (!errObj.isEmpty()) {
        finishUp(false, errObj.value(QStringLiteral("message")).toString());
        return;
    }
    const QJsonArray choices = obj.value(QStringLiteral("choices")).toArray();
    if (choices.isEmpty())
        return;
    const QJsonObject c = choices.at(0).toObject();
    const QJsonObject d = c.value(QStringLiteral("delta")).toObject();
    if (d.contains(QStringLiteral("tool_calls")))
        collectOpenAiTools(d.value(QStringLiteral("tool_calls")).toArray());
    const QString piece = d.value(QStringLiteral("content")).toString();
    if (!piece.isEmpty())
        feedText(piece);

    const QJsonObject usage = obj.value(QStringLiteral("usage")).toObject();
    if (usage.contains(QStringLiteral("completion_tokens")))
        m_completionTokens = usage.value(QStringLiteral("completion_tokens")).toInt();
}

void LlmClient::onFinished()
{
    if (!m_reply)
        return;
    QNetworkReply* reply = m_reply;
    m_reply = nullptr;
    m_rx.append(reply->readAll());
    int idx;
    while ((idx = m_rx.indexOf('\n')) >= 0) {
        QByteArray line = m_rx.left(idx);
        m_rx.remove(0, idx + 1);
        if (line.endsWith('\r'))
            line.chop(1);
        if (!m_done)
            handleLine(line);
    }
    if (!m_done && !m_rx.trimmed().isEmpty())
        handleLine(m_rx);
    m_rx.clear();
    reply->deleteLater();

    if (m_cancelled)
        return;
    if (reply->error() != QNetworkReply::NoError && !m_done) {
        finishUp(false, reply->errorString());
        return;
    }
    finishUp(true);
}

// ---------------------------------------------------------------- tools

bool LlmClient::wantsToolRound(QVector<MemToolCall>* calls) const
{
    if (!m_allowTools || !m_mem || !m_mem->enabled())
        return false;

    QVector<MemToolCall> got = m_toolCalls;
    if (got.isEmpty())
        got = MemoryTools::parseTextProtocol(m_raw);
    if (got.isEmpty())
        return false;

    if (calls)
        *calls = got;
    return true;
}

void LlmClient::startToolRound()
{
    QVector<MemToolCall> calls;
    if (!wantsToolRound(&calls))
        return;

    const bool exhausted = m_toolRounds >= std::max(1, m_memCfg.toolRounds);
    ++m_toolRounds;

    // 模型这一轮只发了工具调用（或正文是幻觉），把已经显示的内容撤掉
    if (m_emitted > 0)
        emit retracted();

    QJsonObject assistant;
    assistant[QStringLiteral("role")] = QStringLiteral("assistant");
    assistant[QStringLiteral("content")] = m_raw;
    m_messages.append(assistant);

    QString blob;
    for (const MemToolCall& c : calls) {
        const QString r = MemoryTools::execute(m_mem, c, m_memCfg.searchLimit);
        emit toolCalled(c.name,
                        QString::fromUtf8(QJsonDocument(c.args).toJson(QJsonDocument::Compact)), r,
                        c.source);
        blob += r + QChar('\n');
    }

    QJsonObject back;
    back[QStringLiteral("role")] = QStringLiteral("user");
    // 统一用 user 角色回填：非原生 tool_calls 的场景下各家对 tool 角色支持不一致
    back[QStringLiteral("content")] =
        QStringLiteral("（这是自动执行的结果，不用复述，直接按你的方式接着说）\n") + blob.trimmed();
    m_messages.append(back);

    resetStream();
    m_done = false;
    if (exhausted) {
        // 轮次用完：关掉 tools，逼它用现有结果说话
        QJsonObject note;
        note[QStringLiteral("role")] = QStringLiteral("user");
        note[QStringLiteral("content")] = QStringLiteral("（不要再查也不再记了，就说你本来想说的。）");
        m_messages.append(note);
    }
    // 延后到事件循环，让当前这轮解析彻底退出
    QTimer::singleShot(0, this, [this, exhausted]() { postChat(!exhausted); });
}

void LlmClient::finishUp(bool ok, const QString& err)
{
    if (m_done)
        return;
    m_done = true;

    if (!ok) {
        dropReply();
        emit failed(err.isEmpty() ? QStringLiteral("模型请求失败") : err);
        return;
    }

    // 有工具调用 → 走下一轮
    QVector<MemToolCall> calls;
    if (wantsToolRound(&calls)) {
        dropReply();
        // 保持 m_done=true，直到 startToolRound 里重置
        QTimer::singleShot(0, this, [this]() { startToolRound(); });
        return;
    }

    // 之前因为遇到 "[[" 而暂停推送的内容，如果不是协议就补发
    if (m_holding && m_emitted < m_raw.size()) {
        const QString rest = m_raw.mid(m_emitted);
        m_emitted = m_raw.size();
        m_holding = false;
        if (!rest.isEmpty())
            emit delta(rest);
    }

    const QString cleaned = TextUtils::cleanReply(MemoryTools::stripProtocol(m_raw));
    const qint64 elapsed = std::max<qint64>(1, QDateTime::currentMSecsSinceEpoch() - m_t0);
    double tps = m_serverTps;
    if (tps <= 0) {
        int tokens = m_completionTokens;
        if (tokens <= 0)
            tokens = std::max(1, static_cast<int>(cleaned.size() / 1.6));
        tps = tokens * 1000.0 / static_cast<double>(elapsed);
    }

    m_history.append({QStringLiteral("user"), m_pendingUser});
    m_history.append({QStringLiteral("assistant"), cleaned});
    const int maxKeep = std::max(2, m_cfg.historyTurns * 2);
    while (m_history.size() > maxKeep)
        m_history.removeFirst();

    emit finished(cleaned, tps);
}
