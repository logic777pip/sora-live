#pragma once

#include "Config.h"

#include <QNetworkAccessManager>
#include <QObject>
#include <QStringList>

class QNetworkReply;

// 两种后端：
//   gptsovits —— GPT-SoVITS api_v2（POST /tts，raw 流为 32k int16），本机 sora 模型走这条
//   gsv-lite  —— GSV-TTS-Lite /tts/stream（SSE + base64），保留兼容
class TtsClient : public QObject {
    Q_OBJECT
public:
    explicit TtsClient(QObject* parent = nullptr);

    void configure(const TtsConfig& cfg) { m_cfg = cfg; }
    const TtsConfig& config() const { return m_cfg; }

    void speak(const QString& text);       // 整段（内部按句切）
    void enqueueText(const QString& text); // 增量喂入（流式回复）
    void endOfUtterance();                 // 模型这一轮说完了
    void cancel();
    bool busy() const { return m_reply != nullptr; }
    int pendingSentences() const { return m_queue.size(); }

signals:
    void audioChunk(QByteArray pcm, int sampleRate);
    void firstAudio(int latencyMs);
    void sentenceStarted(const QString& text);
    void allDone();
    void failed(const QString& reason);

private:
    void startNext();
    void startGptSoVits(const QString& sentence);
    void startGsvLite(const QString& sentence);
    void onReadyRead();
    void onFinished();
    void handleSseLine(const QByteArray& line);
    void handleRawAudio(const QByteArray& chunk);
    void emitAudio(const QByteArray& audio, int sampleRate, double duration);
    void emitPcm(const QByteArray& pcm);
    void maybeFinish();

    TtsConfig m_cfg;
    QNetworkAccessManager m_nam;
    QNetworkReply* m_reply = nullptr;
    QStringList m_queue;
    QByteArray m_rx;      // SSE 行缓冲
    QByteArray m_rawPcm;  // 裸流残包（按样本宽度对齐）
    bool m_rawMode = false;
    bool m_gotFirst = false;
    bool m_streamEnded = false;
    qint64 m_reqT0 = 0;
    qint64 m_turnT0 = 0;
    int m_emittedBytes = 0;
};
