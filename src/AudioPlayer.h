#pragma once

#include <QByteArray>
#include <QMutex>
#include <QThread>
#include <atomic>

// 32kHz / 单声道 / 16bit PCM 流式播放（waveOut，低延迟队列）
class AudioPlayer : public QThread {
    Q_OBJECT
public:
    explicit AudioPlayer(QObject* parent = nullptr);
    ~AudioPlayer() override;

    void enqueue(const QByteArray& pcm16, int sampleRate = 32000);
    void stopAll(); // 立即打断（barge-in）
    void shutdown();
    void setVolume(double v);
    void setMuted(bool m);

    bool isPlaying() const { return m_playing.load(); }
    int queuedBytes() const;
    double playedSeconds() const { return m_playedSec; }

signals:
    void playingChanged(bool playing);
    // 每块数据真正交给声卡时发出，作为 AEC 的参考信号（播放线程直连）
    void chunkWritten(QByteArray pcm, int sampleRate);

protected:
    void run() override;

private:
    void publishPlaying(bool on);

    mutable QMutex m_mutex;
    QByteArray m_queue;
    int m_rate = 32000;
    int m_rateRequest = 32000;
    std::atomic<bool> m_stop{false};
    std::atomic<bool> m_flush{false};
    std::atomic<bool> m_playing{false};
    std::atomic<double> m_volume{0.9};
    std::atomic<bool> m_muted{false};
    double m_playedSec = 0.0;
};
