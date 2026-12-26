#pragma once

#include "Config.h"

#include <QNetworkAccessManager>
#include <QObject>
#include <QProcess>
#include <QTimer>

// 管理 llama-server / whisper-server / GSV-TTS API 三个旁路子进程
class EngineManager : public QObject {
    Q_OBJECT
public:
    explicit EngineManager(QObject* parent = nullptr);
    ~EngineManager() override;

    void configure(const Config& cfg, const QString& appDir);
    void startAll();
    void stopAll();
    void restartFailed();

    // 运行时反馈：让健康状态反映「真能用」而不是「端口有人接」。
    // TTS 合成失败 / ASR 单句耗时异常都会记在这里，连续多次即自动重启对应服务。
    void noteTtsFailure(const QString& why);
    void noteAsrLatency(int ms);
    void selfTestTts();

    QString llmState() const { return m_llm.state; }
    QString asrState() const { return m_asr.state; }
    QString ttsState() const { return m_tts.state; }
    QString llmDetail() const { return m_llm.detail; }
    QString asrDetail() const { return m_asr.detail; }
    QString ttsDetail() const { return m_tts.detail; }
    bool llmReady() const { return m_llm.state.startsWith(QStringLiteral("就绪")); }
    bool asrReady() const { return m_asr.state.startsWith(QStringLiteral("就绪")); }
    bool ttsReady() const { return m_tts.state.startsWith(QStringLiteral("就绪")); }

signals:
    void statusChanged();
    void logLine(const QString& engine, const QString& line);

private:
    struct Engine {
        QString id;
        QString state = QStringLiteral("未启动");
        QString detail;
        QString exe;
        QString workDir;
        QStringList args;
        QString baseUrl;
        QString healthPath = QStringLiteral("/health");
        QString logFile;           // 非空则把子进程 stdout/stderr 落到文件（不用管道）
        QProcess* proc = nullptr;
        bool wantRun = false;
        int restarts = 0;
        qint64 lastStart = 0;
        bool external = false;
        // —— 运行时健康 ——
        bool selfChecked = false;  // 是否已通过一次真实自检
        int selfTries = 0;         // 自检尝试次数（防止死循环）
        int failStreak = 0;        // 连续失败次数
        int slowStreak = 0;        // ASR：连续「太慢」次数
        qint64 lastRecover = 0;    // 上次自动恢复时间（节流）
        QString lastError;
    };

    void setupLlama();
    void setupAsr();
    void setupTts();
    void startEngine(Engine& e);
    void probeAndStart(Engine& e);
    void stopEngine(Engine& e);
    void setState(Engine& e, const QString& st, const QString& detail);
    void tickHealth();
    void probe(Engine& e);
    QString resolve(const QString& p) const;
    static QString portOf(const QString& url);

    // 自愈
    void recoverEngine(Engine& e, const QString& why);
    void killPortOccupant(const QString& url);   // netstat + taskkill
    void boostProcessPriority(QProcess* p);
    void ttsSelfTestReply(class QNetworkReply* r);

    Config m_cfg;
    QString m_appDir;
    Engine m_llm, m_asr, m_tts;
    QNetworkAccessManager m_nam;
    QTimer m_health;
    bool m_busyProbe = false;
    bool m_ttsTesting = false;
};

