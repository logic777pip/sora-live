#include "WavUtils.h"

#include <QtEndian>
#include <QFile>
#include <cmath>
#include <cstring>

namespace Wav {

static void put32(QByteArray& b, quint32 v)
{
    char tmp[4];
    qToLittleEndian(v, tmp);
    b.append(tmp, 4);
}

static void put16(QByteArray& b, quint16 v)
{
    char tmp[2];
    qToLittleEndian(v, tmp);
    b.append(tmp, 2);
}

QByteArray wrap(const QByteArray& pcm, int sampleRate, int channels, int bits)
{
    QByteArray out;
    out.reserve(pcm.size() + 44);
    out.append("RIFF", 4);
    put32(out, static_cast<quint32>(36 + pcm.size()));
    out.append("WAVE", 4);
    out.append("fmt ", 4);
    put32(out, 16);
    put16(out, 1); // PCM
    put16(out, static_cast<quint16>(channels));
    put32(out, static_cast<quint32>(sampleRate));
    put32(out, static_cast<quint32>(sampleRate * channels * bits / 8));
    put16(out, static_cast<quint16>(channels * bits / 8));
    put16(out, static_cast<quint16>(bits));
    out.append("data", 4);
    put32(out, static_cast<quint32>(pcm.size()));
    out.append(pcm);
    return out;
}

bool parse(const QByteArray& data, int* sampleRate, int* channels, int* bits, int* dataOffset)
{
    if (data.size() < 12)
        return false;
    if (std::memcmp(data.constData(), "RIFF", 4) != 0 || std::memcmp(data.constData() + 8, "WAVE", 4) != 0)
        return false;

    int pos = 12;
    int rate = 0, ch = 1, bps = 16;
    while (pos + 8 <= data.size()) {
        const char* id = data.constData() + pos;
        quint32 size = qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(data.constData() + pos + 4));
        const int body = pos + 8;
        if (std::memcmp(id, "fmt ", 4) == 0 && body + 16 <= data.size()) {
            ch = qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(data.constData() + body + 2));
            rate = static_cast<int>(qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(data.constData() + body + 4)));
            bps = qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(data.constData() + body + 14));
        } else if (std::memcmp(id, "data", 4) == 0) {
            if (sampleRate)
                *sampleRate = rate > 0 ? rate : 32000;
            if (channels)
                *channels = ch > 0 ? ch : 1;
            if (bits)
                *bits = bps > 0 ? bps : 16;
            if (dataOffset)
                *dataOffset = body;
            return true;
        }
        pos = body + static_cast<int>(size) + (static_cast<int>(size) & 1);
    }
    // 没有 data 块：把整块当作裸 PCM
    if (sampleRate)
        *sampleRate = rate > 0 ? rate : 32000;
    if (channels)
        *channels = ch;
    if (bits)
        *bits = bps;
    if (dataOffset)
        *dataOffset = 0;
    return false;
}

bool writeFile(const QString& path, const QByteArray& pcm, int sampleRate, int channels)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    const QByteArray wav = wrap(pcm, sampleRate, channels);
    return f.write(wav) == wav.size();
}

QByteArray floatToS16(const QByteArray& f32le)
{
    const int n = f32le.size() / 4;
    QByteArray out;
    out.resize(n * 2);
    const float* in = reinterpret_cast<const float*>(f32le.constData());
    qint16* dst = reinterpret_cast<qint16*>(out.data());
    for (int i = 0; i < n; ++i) {
        float v = in[i];
        if (v > 1.0f)
            v = 1.0f;
        if (v < -1.0f)
            v = -1.0f;
        dst[i] = static_cast<qint16>(v * 32767.0f);
    }
    return out;
}

double rms16(const QByteArray& pcm)
{
    const int n = pcm.size() / 2;
    if (n <= 0)
        return 0.0;
    const qint16* s = reinterpret_cast<const qint16*>(pcm.constData());
    double acc = 0.0;
    for (int i = 0; i < n; ++i) {
        const double v = s[i] / 32768.0;
        acc += v * v;
    }
    return std::sqrt(acc / n);
}

} // namespace Wav
