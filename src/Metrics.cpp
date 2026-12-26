#include "Metrics.h"

#include <QDateTime>
#include <QProcess>
#include <QStringList>
#include <algorithm>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#endif

Metrics::Metrics(QObject* parent) : QObject(parent)
{
    m_timer.setInterval(1200);
    connect(&m_timer, &QTimer::timeout, this, &Metrics::tick);
}

void Metrics::configure(const MetricsConfig& cfg)
{
    m_cfg = cfg;
    m_timer.setInterval(std::clamp(cfg.intervalMs, 500, 10000));
}

void Metrics::start()
{
    m_timer.start();
    tick();
}

void Metrics::stop()
{
    m_timer.stop();
}

void Metrics::setEngineStates(const QString& llm, const QString& asr, const QString& tts)
{
    m_snap.llmState = llm;
    m_snap.asrState = asr;
    m_snap.ttsState = tts;
}

void Metrics::setBackend(const QString& name)
{
    m_snap.backend = name;
}

void Metrics::setLlmStats(double tokPerSec, int latencyMs)
{
    m_snap.tokPerSec = tokPerSec;
    m_snap.llmLatencyMs = latencyMs;
}

void Metrics::setAsrMs(int ms)
{
    m_snap.asrMs = ms;
}

void Metrics::setTtsStats(int firstMs, double rtf)
{
    m_snap.ttsFirstMs = firstMs;
    m_snap.ttsRtf = rtf;
}

void Metrics::setTurns(int turns)
{
    m_snap.turns = turns;
}

double Metrics::sampleCpu()
{
#ifdef Q_OS_WIN
    FILETIME idleTime, kernelTime, userTime;
    if (!GetSystemTimes(&idleTime, &kernelTime, &userTime))
        return 0.0;
    auto toU64 = [](const FILETIME& ft) -> quint64 {
        return (quint64(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    };
    const quint64 idle = toU64(idleTime);
    const quint64 kernel = toU64(kernelTime);
    const quint64 user = toU64(userTime);
    if (m_lastKernel == 0 && m_lastUser == 0) {
        m_lastIdle = idle;
        m_lastKernel = kernel;
        m_lastUser = user;
        return 0.0;
    }
    const quint64 dIdle = idle - m_lastIdle;
    const quint64 dKernel = kernel - m_lastKernel;
    const quint64 dUser = user - m_lastUser;
    m_lastIdle = idle;
    m_lastKernel = kernel;
    m_lastUser = user;
    const quint64 total = dKernel + dUser;
    if (total == 0)
        return m_snap.cpuPct;
    const double busy = double(total - dIdle) / double(total) * 100.0;
    return std::clamp(busy, 0.0, 100.0);
#else
    return 0.0;
#endif
}

void Metrics::tick()
{
    m_snap.cpuPct = sampleCpu();
#ifdef Q_OS_WIN
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        m_snap.ramTotalMB = double(ms.ullTotalPhys) / (1024.0 * 1024.0);
        m_snap.ramUsedMB = double(ms.ullTotalPhys - ms.ullAvailPhys) / (1024.0 * 1024.0);
    }
    PROCESS_MEMORY_COUNTERS pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)))
        m_snap.procMemMB = double(pmc.WorkingSetSize) / (1024.0 * 1024.0);
#endif
    queryGpu();
    emit updated(m_snap);
}

void Metrics::queryGpu()
{
    if (m_smi)
        return;
    m_smi = new QProcess(this);
    m_smi->setProgram(m_cfg.nvidiaSmi);
    m_smi->setArguments({QStringLiteral("--query-gpu=utilization.gpu,memory.used,memory.total,temperature.gpu,power.draw"),
                         QStringLiteral("--format=csv,noheader,nounits")});
    m_smi->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_smi, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this](int, QProcess::ExitStatus) {
                const QString out = QString::fromLocal8Bit(m_smi->readAll()).trimmed();
                m_smi->deleteLater();
                m_smi = nullptr;
                if (out.isEmpty())
                    return;
                const QStringList lines = out.split('\n', Qt::SkipEmptyParts);
                if (lines.isEmpty())
                    return;
                const QStringList f = lines.first().split(',');
                if (f.size() < 5)
                    return;
                bool ok = false;
                m_snap.gpuPct = f[0].trimmed().toDouble(&ok);
                m_snap.gpuValid = ok;
                m_snap.vramUsedMB = f[1].trimmed().toDouble();
                m_snap.vramTotalMB = f[2].trimmed().toDouble();
                m_snap.gpuTemp = f[3].trimmed().toDouble();
                m_snap.gpuPower = f[4].trimmed().toDouble();
                emit updated(m_snap);
            });
    connect(m_smi, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
        if (!m_smi)
            return;
        m_smi->deleteLater();
        m_smi = nullptr;
        m_snap.gpuValid = false;
    });
    m_smi->start();
}
