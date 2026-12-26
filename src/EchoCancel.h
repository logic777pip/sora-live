#pragma once

#include <QByteArray>
#include <QMutex>
#include <atomic>

// SpeexDSP 回声消除封装
//
//  参考信号（扬声器在播的 PCM）→ 重采样到 16k → 延迟对齐 → 自适应滤波器
//  麦克风信号（16k）→ 减去估计的回声 → 可选降噪 → 交给 VAD
//
// 只做"算法"部分：播放/采集链路各自由 AudioPlayer / AudioCapture 负责。
class EchoCancel {
public:
    EchoCancel();
    ~EchoCancel();

    // sampleRate 必须与采集一致（本工程为 16000）
    bool init(int sampleRate = 16000, int frameMs = 20, int filterMs = 480, int delayMs = 120,
              bool denoise = true);
    void shutdown();
    bool ready() const { return m_echo != nullptr; }

    void setEnabled(bool on) { m_enabled = on; }
    bool enabled() const { return m_enabled; }
    void setParams(int filterMs, int delayMs, bool denoise);

    // 播放侧线程调用：与写入声卡的数据同一时刻传入（线程安全）
    void feedReference(const QByteArray& pcm16, int srcRate);
    // 采集侧线程调用：返回消除回声后的 16k PCM
    QByteArray process(const QByteArray& micPcm16);
    void reset();

    double erleDb() const { return m_erleDb; }        // 回声抑制量（越大越好）
    int referenceBacklogMs() const;                   // 参考缓冲积压
    int frameSamples() const { return m_frame; }
    int sampleRate() const { return m_rate; }

private:
    void rebuild();
    void release();

    mutable QMutex m_mutex;
    void* m_echo = nullptr; // SpeexEchoState*
    void* m_pre = nullptr;  // SpeexPreprocessState*
    void* m_rs = nullptr;   // SpeexResamplerState*

    int m_rate = 16000;
    int m_frame = 320;
    int m_filterMs = 480;
    int m_delayMs = 120;
    bool m_denoise = true;
    int m_refRate = 0;

    QByteArray m_ref;    // 16k s16 参考 FIFO
    QByteArray m_mic;    // 采集残帧
    QByteArray m_rsIn;   // 重采样输入残包
    std::atomic<bool> m_enabled{true};
    std::atomic<double> m_erleDb{0.0};
};
