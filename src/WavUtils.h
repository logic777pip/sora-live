#pragma once

#include <QByteArray>
#include <QString>

namespace Wav {

QByteArray wrap(const QByteArray& pcm, int sampleRate, int channels = 1, int bits = 16);

// 解析 RIFF 头，成功返回 true 并给出 data 块偏移
bool parse(const QByteArray& data, int* sampleRate, int* channels, int* bits, int* dataOffset);

bool writeFile(const QString& path, const QByteArray& pcm, int sampleRate, int channels = 1);

QByteArray floatToS16(const QByteArray& f32le);

// 归一化 RMS（0~1），仅支持 16bit PCM
double rms16(const QByteArray& pcm);

} // namespace Wav
