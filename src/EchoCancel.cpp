#include "EchoCancel.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

extern "C" {
#include "speex/speex_echo.h"
#include "speex/speex_preprocess.h"
#include "speex/speex_resampler.h"
}

namespace {
constexpr int kRefKeepMs = 700; // 参考缓冲最多保留

double rmsS16(const spx_int16_t* x, int n)
{
    if (n <= 0)
        return 0.0;
    double acc = 0.0;
    for (int i = 0; i < n; ++i)
        acc += double(x[i]) * double(x[i]);
    return std::sqrt(acc / n) / 32768.0;
}
} // namespace

EchoCancel::EchoCancel() = default;

EchoCancel::~EchoCancel()
{
    release();
}

void EchoCancel::release()
{
    if (m_echo) {
        speex_echo_state_destroy(static_cast<SpeexEchoState*>(m_echo));
        m_echo = nullptr;
    }
    if (m_pre) {
        speex_preprocess_state_destroy(static_cast<SpeexPreprocessState*>(m_pre));
        m_pre = nullptr;
    }
    if (m_rs) {
        speex_resampler_destroy(static_cast<SpeexResamplerState*>(m_rs));
        m_rs = nullptr;
    }
    m_ref.clear();
    m_mic.clear();
    m_rsIn.clear();
    m_refRate = 0;
}

void EchoCancel::shutdown()
{
    QMutexLocker lock(&m_mutex);
    release();
}

bool EchoCancel::init(int sampleRate, int frameMs, int filterMs, int delayMs, bool denoise)
{
    QMutexLocker lock(&m_mutex);
    release();
    m_rate = std::max(8000, sampleRate);
    m_frame = std::max(64, m_rate * frameMs / 1000);
    m_filterMs = std::clamp(filterMs, 60, 1200);
    m_delayMs = std::clamp(delayMs, 0, 600);
    m_denoise = denoise;
    rebuild();
    return m_echo != nullptr;
}

void EchoCancel::rebuild()
{
    const int filterLen = std::max(m_frame, m_rate * m_filterMs / 1000);
    m_echo = speex_echo_state_init(m_frame, filterLen);
    if (!m_echo)
        return;
    // 让 AEC 知道采样率，内部据此设置残余回声抑制等参数
    int sr = m_rate;
    speex_echo_ctl(static_cast<SpeexEchoState*>(m_echo), SPEEX_ECHO_SET_SAMPLING_RATE, &sr);

    if (m_denoise) {
        m_pre = speex_preprocess_state_init(m_frame, m_rate);
        if (m_pre) {
            int on = 1;
            speex_preprocess_ctl(static_cast<SpeexPreprocessState*>(m_pre), SPEEX_PREPROCESS_SET_DENOISE, &on);
            int agc = 0;
            speex_preprocess_ctl(static_cast<SpeexPreprocessState*>(m_pre), SPEEX_PREPROCESS_SET_AGC, &agc);
            int dereverb = 0;
            speex_preprocess_ctl(static_cast<SpeexPreprocessState*>(m_pre), SPEEX_PREPROCESS_SET_DEREVERB, &dereverb);
            // 残余回声抑制交给 preprocess（比 MDF 自带的更狠）
            speex_preprocess_ctl(static_cast<SpeexPreprocessState*>(m_pre), SPEEX_PREPROCESS_SET_ECHO_STATE, m_echo);
        }
    }
    m_ref.clear();
    m_mic.clear();
    m_rsIn.clear();
    m_refRate = 0;
    m_erleDb = 0.0;
}

void EchoCancel::setParams(int filterMs, int delayMs, bool denoise)
{
    QMutexLocker lock(&m_mutex);
    const int f = std::clamp(filterMs, 60, 1200);
    const int d = std::clamp(delayMs, 0, 600);
    if (f == m_filterMs && d == m_delayMs && denoise == m_denoise)
        return;
    m_filterMs = f;
    m_delayMs = d;
    m_denoise = denoise;
    release();
    rebuild();
}

void EchoCancel::reset()
{
    QMutexLocker lock(&m_mutex);
    if (m_echo)
        speex_echo_state_reset(static_cast<SpeexEchoState*>(m_echo));
    m_ref.clear();
    m_mic.clear();
    m_rsIn.clear();
    m_erleDb = 0.0;
}

int EchoCancel::referenceBacklogMs() const
{
    QMutexLocker lock(&m_mutex);
    return int(m_ref.size() / 2) * 1000 / std::max(1, m_rate);
}

void EchoCancel::feedReference(const QByteArray& pcm16, int srcRate)
{
    if (pcm16.isEmpty())
        return;
    QMutexLocker lock(&m_mutex);
    if (!m_echo)
        return;

    if (srcRate <= 0)
        srcRate = m_rate;

    QByteArray converted;
    if (srcRate == m_rate) {
        converted = pcm16;
    } else {
        if (!m_rs || m_refRate != srcRate) {
            if (m_rs)
                speex_resampler_destroy(static_cast<SpeexResamplerState*>(m_rs));
            int err = 0;
            m_rs = speex_resampler_init(1, static_cast<spx_uint32_t>(srcRate),
                                        static_cast<spx_uint32_t>(m_rate), 4, &err);
            m_refRate = srcRate;
            m_rsIn.clear();
            if (err != RESAMPLER_ERR_SUCCESS || !m_rs) {
                m_rs = nullptr;
                return;
            }
        }
        m_rsIn.append(pcm16);
        if (m_rsIn.size() & 1)
            m_rsIn.chop(1); // 丢弃半个样本，保持对齐
        const qsizetype inSamples = m_rsIn.size() / 2;
        if (inSamples <= 0)
            return;
        // 输出上限：按比例 + 余量
        const int outCap = int(inSamples * double(m_rate) / srcRate) + 32;
        converted.resize(outCap * 2);
        spx_uint32_t inLen = static_cast<spx_uint32_t>(inSamples);
        spx_uint32_t outLen = static_cast<spx_uint32_t>(outCap);
        speex_resampler_process_int(
            static_cast<SpeexResamplerState*>(m_rs), 0,
            reinterpret_cast<const spx_int16_t*>(m_rsIn.constData()), &inLen,
            reinterpret_cast<spx_int16_t*>(converted.data()), &outLen);
        converted.resize(int(outLen) * 2);
        m_rsIn.remove(0, int(inLen) * 2);
    }

    m_ref.append(converted);
    const int cap = m_rate * 2 * kRefKeepMs / 1000;
    if (m_ref.size() > cap)
        m_ref.remove(0, m_ref.size() - cap);
}

QByteArray EchoCancel::process(const QByteArray& micPcm16)
{
    QMutexLocker lock(&m_mutex);
    if (!m_echo || !m_enabled.load()) {
        m_mic.clear();
        return micPcm16;
    }

    m_mic.append(micPcm16);
    const int frameBytes = m_frame * 2;
    if (m_mic.size() < frameBytes)
        return QByteArray();

    QByteArray out;
    out.reserve(m_mic.size());

    std::vector<spx_int16_t> rec(m_frame), play(m_frame), echoOut(m_frame), cleaned(m_frame);
    const int delayBytes = m_rate * 2 * m_delayMs / 1000;

    double erleAcc = 0.0;
    int erleCount = 0;

    while (m_mic.size() >= frameBytes) {
        std::memcpy(rec.data(), m_mic.constData(), frameBytes);
        m_mic.remove(0, frameBytes);

        // 参考信号：始终保留 delayBytes 的延迟量，凑不够就给静音（不消耗，避免延迟被吃掉）
        std::fill(play.begin(), play.end(), 0);
        if (m_ref.size() >= delayBytes + frameBytes) {
            std::memcpy(play.data(), m_ref.constData(), frameBytes);
            m_ref.remove(0, frameBytes);
        }

        speex_echo_cancellation(static_cast<SpeexEchoState*>(m_echo), rec.data(), play.data(),
                                echoOut.data());
        if (m_pre)
            speex_preprocess_run(static_cast<SpeexPreprocessState*>(m_pre), echoOut.data());

        if (rmsS16(rec.data(), m_frame) > 0.002) {
            double in = rmsS16(rec.data(), m_frame);
            double outR = rmsS16(echoOut.data(), m_frame);
            if (outR > 1e-6)
                erleAcc += 20.0 * std::log10(in / outR);
            else
                erleAcc += 40.0;
            ++erleCount;
        }

        out.append(reinterpret_cast<const char*>(echoOut.data()), frameBytes);
    }

    if (erleCount > 0) {
        const double inst = erleAcc / erleCount;
        const double prev = m_erleDb.load();
        m_erleDb.store(prev * 0.85 + inst * 0.15);
    }
    return out;
}
