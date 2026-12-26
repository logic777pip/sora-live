#include "AudioCapture.h"

#include "EchoCancel.h"
#include "WavUtils.h"

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

#include <QDebug>
#include <algorithm>
#include <vector>

namespace {
constexpr int kSampleRate = 16000;
constexpr int kChunkMs = 100;
constexpr int kChunkBytes = kSampleRate * 2 * kChunkMs / 1000; // 3200

struct InBuffer {
    QByteArray data;
    WAVEHDR hdr{};
};
} // namespace

AudioCapture::AudioCapture(QObject* parent) : QThread(parent)
{
    m_preroll.reserve(kSampleRate * 2); // 最多保留 ~500ms
}

AudioCapture::~AudioCapture()
{
    stopCapture();
}

void AudioCapture::configure(double vadThreshold, int silenceMs, int minSpeechMs, int maxUtteranceMs)
{
    m_threshold = std::clamp(vadThreshold, 0.002, 0.4);
    m_silenceMs = std::clamp(silenceMs, 200, 3000);
    m_minSpeechMs = std::clamp(minSpeechMs, 100, 3000);
    m_maxUtteranceMs = std::clamp(maxUtteranceMs, 2000, 60000);
}

void AudioCapture::setCaptureEnabled(bool on)
{
    m_enabled = on;
}

void AudioCapture::setSuppressed(bool on)
{
    m_suppressed = on;
}

void AudioCapture::stopCapture()
{
    m_stop = true;
    if (!wait(1500))
        terminate();
}

void AudioCapture::handleChunk(const QByteArray& pcmIn)
{
    QByteArray pcm = pcmIn;

    // ① SpeexDSP AEC：先减掉扬声器回声，再做 VAD / 送 ASR
    if (m_aec && m_aec->enabled()) {
        const QByteArray cleaned = m_aec->process(pcm);
        if (cleaned.isEmpty())
            return; // 还没凑够一帧（20 ms）
        pcm = cleaned;
    }

    const double rms = Wav::rms16(pcm);
    emit level(rms);

    if (!m_enabled.load()) {
        m_speaking = false;
        m_buffer.clear();
        return;
    }

    // 自适应底噪
    if (!m_speaking && rms < m_threshold * 2.5)
        m_noiseFloor = m_noiseFloor * 0.99 + rms * 0.01;
    m_noiseFloor = std::clamp(m_noiseFloor, 0.0015, 0.08);

    const bool aecOn = m_aec && m_aec->enabled();
    const bool playing = m_playbackActive.load();

    // 放音期间跟踪"消完回声后还剩多少"——这是本机声学路径的真实残留，
    // 比任何经验常数都准。慢速 EMA，且只在非说话段更新，避免把人声本身学进去。
    if (playing && aecOn && !m_speaking) {
        m_playResidual = m_playResidual * 0.94 + rms * 0.06;
    } else if (!playing) {
        m_playResidual *= 0.9;
        if (m_playResidual < 1e-4)
            m_playResidual = 0.0;
    }
    m_playResidual = std::clamp(m_playResidual, 0.0, 0.12);

    // 放音期间：AEC 之后残留仍然存在，把门限抬一档，只让明显的人声触发打断。
    // 底门限从"实测残留"推：高出残留 ~9 dB（3 倍幅度）才算人声。
    double boost = 1.0;
    double absFloor = 0.006;
    if (playing && aecOn && m_bargeIn.load()) {
        boost = 2.4;
        absFloor = std::max(0.013, m_playResidual * 3.0);
    }

    const double onThreshold = std::max(m_threshold, m_noiseFloor * 2.6) * boost;
    const double offThreshold = std::max(m_threshold * 0.65, m_noiseFloor * 1.7) * boost;

    // 没有 AEC 可用时，维持"说话时闭嘴"的老策略，避免自激
    if (m_suppressed.load() && !(aecOn && m_bargeIn.load())) {
        if (m_speaking) {
            m_speaking = false;
            m_buffer.clear();
        }
        return;
    }

    if (!m_speaking) {
        // 维护 pre-roll（约 300ms）
        m_preroll.append(pcm);
        if (m_preroll.size() > kSampleRate * 2 * 300 / 1000)
            m_preroll.remove(0, m_preroll.size() - kSampleRate * 2 * 300 / 1000);

        if (rms > onThreshold && rms > absFloor) {
            m_speaking = true;
            m_speechAcc = static_cast<int>(m_preroll.size() / 32);
            m_silenceAcc = 0;
            m_buffer = m_preroll;
            m_preroll.clear();
            emit speechStarted();
            qInfo() << "[VAD] speech start, rms" << rms << "gate" << onThreshold
                    << "noise" << m_noiseFloor << "residual" << m_playResidual
                    << "aec_erle" << (aecOn ? m_aec->erleDb() : 0.0);
        }
        return;
    }

    m_buffer.append(pcm);
    if (rms > offThreshold) {
        m_silenceAcc = 0;
        m_speechAcc += kChunkMs;
    } else {
        m_silenceAcc += kChunkMs;
    }

    const int maxBytes = kSampleRate * 2 * m_maxUtteranceMs / 1000;
    const bool tooLong = m_buffer.size() >= maxBytes;
    if (m_silenceAcc >= m_silenceMs || tooLong) {
        m_speaking = false;
        if (m_speechAcc >= m_minSpeechMs && m_buffer.size() > kSampleRate) {
            emit utteranceReady(Wav::wrap(m_buffer, kSampleRate));
            qInfo() << "[VAD] utterance" << m_buffer.size() / 32 << "ms  speech" << m_speechAcc << "ms";
        }
        m_buffer.clear();
        m_preroll.clear();
        m_speechAcc = 0;
        m_silenceAcc = 0;
    }
}

void AudioCapture::run()
{
#ifdef Q_OS_WIN
    WAVEFORMATEX fmt{};
    fmt.wFormatTag = WAVE_FORMAT_PCM;
    fmt.nChannels = 1;
    fmt.nSamplesPerSec = kSampleRate;
    fmt.wBitsPerSample = 16;
    fmt.nBlockAlign = static_cast<WORD>(fmt.nChannels * fmt.wBitsPerSample / 8);
    fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * fmt.nBlockAlign;

    HWAVEIN h = nullptr;
    MMRESULT r = waveInOpen(&h, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL);
    if (r != MMSYSERR_NOERROR) {
        emit failed(QStringLiteral("无法打开麦克风（waveInOpen 错误码 %1）").arg(r));
        emit deviceState(false);
        m_ready = false;
        return;
    }

    const int kBuffers = 5;
    std::vector<InBuffer*> bufs;
    for (int i = 0; i < kBuffers; ++i) {
        auto* b = new InBuffer();
        b->data.resize(kChunkBytes);
        b->hdr.lpData = b->data.data();
        b->hdr.dwBufferLength = static_cast<DWORD>(kChunkBytes);
        if (waveInPrepareHeader(h, &b->hdr, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
            emit failed(QStringLiteral("waveInPrepareHeader 失败"));
            break;
        }
        waveInAddBuffer(h, &b->hdr, sizeof(WAVEHDR));
        bufs.push_back(b);
    }

    if (waveInStart(h) != MMSYSERR_NOERROR) {
        emit failed(QStringLiteral("waveInStart 失败"));
        waveInClose(h);
        m_ready = false;
        emit deviceState(false);
        return;
    }

    m_ready = true;
    emit deviceState(true);

    while (!m_stop.load()) {
        for (auto* b : bufs) {
            if (b->hdr.dwFlags & WHDR_DONE) {
                handleChunk(QByteArray(b->data.constData(), static_cast<int>(b->hdr.dwBytesRecorded)));
                b->hdr.dwFlags &= ~WHDR_DONE;
                waveInAddBuffer(h, &b->hdr, sizeof(WAVEHDR));
            }
        }
        msleep(4);
    }

    waveInStop(h);
    waveInReset(h);
    for (auto* b : bufs) {
        waveInUnprepareHeader(h, &b->hdr, sizeof(WAVEHDR));
        delete b;
    }
    waveInClose(h);
    m_ready = false;
    emit deviceState(false);
#else
    emit failed(QStringLiteral("当前平台不支持 WASAPI 采集"));
#endif
}
