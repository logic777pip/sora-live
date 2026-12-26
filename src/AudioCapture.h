#pragma once

#include <QByteArray>
#include <QThread>
#include <atomic>

class EchoCancel;

// 16kHz / 单声道 / 16bit 采集 + SpeexDSP 回声消除 + 能量 VAD + 端点检测
class AudioCapture : public QThread {
    Q_OBJECT
public:
    explicit AudioCapture(QObject* parent = nullptr);
    ~AudioCapture() override;

    void configure(double vadThreshold, int silenceMs, int minSpeechMs, int maxUtteranceMs);
    void setCaptureEnabled(bool on);
    void setSuppressed(bool on);      // 完全抑制（未启用 AEC 时用）
    void setEchoCancel(EchoCancel* aec) { m_aec = aec; }
    void setPlaybackActive(bool on) { m_playbackActive = on; } // 扬声器是否在放音
    void setBargeIn(bool on) { m_bargeIn = on; }
    void stopCapture();

    bool deviceReady() const { return m_ready.load(); }

signals:
    void level(double rms);
    void speechStarted();
    void utteranceReady(QByteArray wav);
    void failed(QString reason);
    void deviceState(bool ready);

protected:
    void run() override;

private:
    void handleChunk(const QByteArray& pcm);

    std::atomic<bool> m_stop{false};
    std::atomic<bool> m_enabled{true};
    std::atomic<bool> m_suppressed{false};
    std::atomic<bool> m_ready{false};
    std::atomic<bool> m_playbackActive{false};
    std::atomic<bool> m_bargeIn{true};
    EchoCancel* m_aec = nullptr;

    double m_threshold = 0.018;
    int m_silenceMs = 650;
    int m_minSpeechMs = 280;
    int m_maxUtteranceMs = 15000;

    // VAD 状态（仅采集线程访问）
    QByteArray m_preroll;
    QByteArray m_buffer;
    bool m_speaking = false;
    int m_silenceAcc = 0;
    int m_speechAcc = 0;
    double m_noiseFloor = 0.005;
    // 放音期间 AEC 之后的残留能量估计（EMA）。扬声器音量、机型、AEC 收敛度不同，
    // 残留差异可达十几 dB，固定门限必然要么误触发要么打断不了，
    // 所以用实测残留自适应抬门限。
    double m_playResidual = 0.0;
    int m_chunkMs = 100;
};
