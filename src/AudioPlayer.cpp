#include "AudioPlayer.h"

#include <QDebug>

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

#include <algorithm>
#include <vector>

namespace {
constexpr int kBufferBytes = 4096; // 32kHz s16 ≈ 64ms

struct OutBuffer {
    QByteArray data;
    WAVEHDR hdr{};
    bool prepared = false;
    bool inUse = false;
};
} // namespace

AudioPlayer::AudioPlayer(QObject* parent) : QThread(parent) {}

AudioPlayer::~AudioPlayer()
{
    shutdown();
}

void AudioPlayer::enqueue(const QByteArray& pcm16, int sampleRate)
{
    if (pcm16.isEmpty())
        return;
    {
        QMutexLocker lock(&m_mutex);
        if (sampleRate > 0 && sampleRate != m_rateRequest)
            m_rateRequest = sampleRate;
        m_queue.append(pcm16);
        // 防止无限堆积（最多 60s）
        const int cap = m_rateRequest * 2 * 60;
        if (m_queue.size() > cap)
            m_queue.remove(0, m_queue.size() - cap);
    }
}

void AudioPlayer::stopAll()
{
    m_flush = true;
}

void AudioPlayer::shutdown()
{
    m_stop = true;
    if (!wait(2000))
        terminate();
}

void AudioPlayer::setVolume(double v)
{
    m_volume = std::clamp(v, 0.0, 1.0);
}

void AudioPlayer::setMuted(bool m)
{
    m_muted = m;
}

int AudioPlayer::queuedBytes() const
{
    QMutexLocker lock(&m_mutex);
    return m_queue.size();
}

void AudioPlayer::publishPlaying(bool on)
{
    if (m_playing.exchange(on) != on)
        emit playingChanged(on);
}

void AudioPlayer::run()
{
#ifdef Q_OS_WIN
    HWAVEOUT h = nullptr;
    WAVEFORMATEX fmt{};
    auto openDevice = [&]() -> bool {
        fmt = {};
        fmt.wFormatTag = WAVE_FORMAT_PCM;
        fmt.nChannels = 1;
        fmt.nSamplesPerSec = static_cast<DWORD>(m_rate);
        fmt.wBitsPerSample = 16;
        fmt.nBlockAlign = 2;
        fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * 2;
        if (waveOutOpen(&h, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
            h = nullptr;
            return false;
        }
        return true;
    };

    if (!openDevice()) {
        qWarning() << "[AudioPlayer] waveOutOpen failed";
        return;
    }

    const int kBuffers = 6;
    std::vector<OutBuffer*> bufs;
    for (int i = 0; i < kBuffers; ++i) {
        auto* b = new OutBuffer();
        b->data.resize(kBufferBytes);
        b->hdr.lpData = b->data.data();
        b->hdr.dwBufferLength = static_cast<DWORD>(kBufferBytes);
        bufs.push_back(b);
    }

    while (!m_stop.load()) {
        // 打断
        if (m_flush.exchange(false)) {
            waveOutReset(h);
            {
                QMutexLocker lock(&m_mutex);
                m_queue.clear();
            }
            for (auto* b : bufs) {
                if (b->prepared) {
                    waveOutUnprepareHeader(h, &b->hdr, sizeof(WAVEHDR));
                    b->prepared = false;
                }
                b->inUse = false;
                b->hdr.dwFlags = 0;
            }
            publishPlaying(false);
        }

        // 采样率变化 → 重开设备
        int wantRate;
        {
            QMutexLocker lock(&m_mutex);
            wantRate = m_rateRequest;
        }
        if (wantRate != m_rate) {
            bool busy = false;
            for (auto* b : bufs)
                busy = busy || (b->inUse && !(b->hdr.dwFlags & WHDR_DONE));
            if (!busy) {
                for (auto* b : bufs) {
                    if (b->prepared) {
                        waveOutUnprepareHeader(h, &b->hdr, sizeof(WAVEHDR));
                        b->prepared = false;
                    }
                    b->inUse = false;
                }
                waveOutClose(h);
                m_rate = wantRate;
                if (!openDevice())
                    break;
            }
        }

        bool anyPlaying = false;
        for (auto* b : bufs) {
            // 回收完成缓冲
            if (b->inUse && (b->hdr.dwFlags & WHDR_DONE)) {
                if (b->prepared) {
                    waveOutUnprepareHeader(h, &b->hdr, sizeof(WAVEHDR));
                    b->prepared = false;
                }
                b->inUse = false;
            }
            if (b->inUse) {
                anyPlaying = true;
                continue;
            }

            QByteArray chunk;
            {
                QMutexLocker lock(&m_mutex);
                if (!m_queue.isEmpty()) {
                    const int n = std::min<int>(kBufferBytes, m_queue.size());
                    chunk = m_queue.left(n);
                    m_queue.remove(0, n);
                }
            }
            if (chunk.isEmpty())
                continue;

            // 要求块大小对齐到 2 字节
            if (chunk.size() & 1)
                chunk.chop(1);
            if (chunk.isEmpty())
                continue;

            std::memcpy(b->data.data(), chunk.constData(), static_cast<size_t>(chunk.size()));
            b->hdr.dwBufferLength = static_cast<DWORD>(chunk.size());
            b->hdr.dwFlags = 0;
            if (waveOutPrepareHeader(h, &b->hdr, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
                qWarning() << "[AudioPlayer] prepare failed";
                continue;
            }
            b->prepared = true;
            if (waveOutWrite(h, &b->hdr, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
                qWarning() << "[AudioPlayer] write failed";
                waveOutUnprepareHeader(h, &b->hdr, sizeof(WAVEHDR));
                b->prepared = false;
                continue;
            }
            b->inUse = true;
            anyPlaying = true;
            m_playedSec += chunk.size() / (2.0 * m_rate);
            // 参考信号：交给声卡的同一块数据（AEC 用）
            emit chunkWritten(chunk, m_rate);
        }

        // 音量（每轮更新，成本极低）
        const DWORD vol = m_muted.load() ? 0 : static_cast<DWORD>(std::clamp(m_volume.load(), 0.0, 1.0) * 0xFFFF);
        waveOutSetVolume(h, vol | (vol << 16));

        bool queued = false;
        {
            QMutexLocker lock(&m_mutex);
            queued = !m_queue.isEmpty();
        }
        publishPlaying(anyPlaying || queued);
        msleep(4);
    }

    waveOutReset(h);
    for (auto* b : bufs) {
        if (b->prepared)
            waveOutUnprepareHeader(h, &b->hdr, sizeof(WAVEHDR));
        delete b;
    }
    waveOutClose(h);
#else
    Q_UNUSED(this)
#endif
}
