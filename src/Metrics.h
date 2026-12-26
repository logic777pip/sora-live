#pragma once

#include "Config.h"

#include <QObject>
#include <QString>
#include <QTimer>

class QProcess;

struct MetricsSnapshot {
    double cpuPct = 0;
    double procMemMB = 0;
    double ramUsedMB = 0;
    double ramTotalMB = 0;
    double gpuPct = 0;
    double vramUsedMB = 0;
    double vramTotalMB = 0;
    double gpuTemp = 0;
    double gpuPower = 0;
    bool gpuValid = false;

    double tokPerSec = 0;
    int llmLatencyMs = 0;
    int asrMs = 0;
    int ttsFirstMs = 0;
    double ttsRtf = 0;
    int turns = 0;

    QString llmState = QStringLiteral("未连接");
    QString asrState = QStringLiteral("未连接");
    QString ttsState = QStringLiteral("未连接");
    QString backend = QStringLiteral("llama.cpp");
};

class Metrics : public QObject {
    Q_OBJECT
public:
    explicit Metrics(QObject* parent = nullptr);

    void configure(const MetricsConfig& cfg);
    void start();
    void stop();

    void setEngineStates(const QString& llm, const QString& asr, const QString& tts);
    void setBackend(const QString& name);
    void setLlmStats(double tokPerSec, int latencyMs);
    void setAsrMs(int ms);
    void setTtsStats(int firstMs, double rtf);
    void setTurns(int turns);

signals:
    void updated(const MetricsSnapshot& snap);

private:
    void tick();
    void queryGpu();
    double sampleCpu();

    MetricsConfig m_cfg;
    MetricsSnapshot m_snap;
    QTimer m_timer;
    QProcess* m_smi = nullptr;
    quint64 m_lastIdle = 0;
    quint64 m_lastKernel = 0;
    quint64 m_lastUser = 0;
};
