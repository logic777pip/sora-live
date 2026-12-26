#include "TtsClient.h"

#include "TextUtils.h"
#include "WavUtils.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QDebug>
#include <cmath>

namespace {
// 服务端报错时说的话（GPT-SoVITS: {"message": "...", "Exception": "..."}）
QString errorDetail(const QByteArray& body)
{
    if (body.isEmpty())
        return QString();
    QJsonParseError pe{};
    const QJsonDocument d = QJsonDocument::fromJson(body, &pe);
    if (pe.error == QJsonParseError::NoError && d.isObject()) {
        const QJsonObject o = d.object();
        const QString m = o.value(QStringLiteral("message")).toString();
        const QString ex = o.value(QStringLiteral("Exception")).toString();
        if (!m.isEmpty())
            return ex.isEmpty() ? m : m + QStringLiteral(": ") + ex;
    }
    QString plain = QString::fromUtf8(body).trimmed();
    if (plain.size() > 200)
        plain = plain.left(200) + QStringLiteral("…");
    return plain;
}

// GPT-SoVITS api_v2 的 raw 流没有文件头，采样参数来自配置
int bytesPerSample(const QString& fmt)
{
    return fmt.compare(QStringLiteral("f32le"), Qt::CaseInsensitive) == 0 ? 4 : 2;
}

// 参考音频允许写相对路径（相对 exe 目录），服务端要的是绝对路径
QString resolvePath(const QString& p)
{
    if (p.isEmpty())
        return p;
    QFileInfo fi(p);
    if (fi.isAbsolute())
        return QDir::toNativeSeparators(p);
    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList bases = {appDir, QDir(appDir).absoluteFilePath(QStringLiteral("..")),
                               QDir(appDir).absoluteFilePath(QStringLiteral("../.."))};
    for (const QString& b : bases) {
        const QString cand = QDir(b).absoluteFilePath(p);
        if (QFileInfo::exists(cand))
            return QDir::toNativeSeparators(QDir::cleanPath(cand));
    }
    return QDir::toNativeSeparators(QDir(appDir).absoluteFilePath(p));
}
} // namespace

TtsClient::TtsClient(QObject* parent) : QObject(parent)
{
    m_nam.setTransferTimeout(180000);
}

void TtsClient::speak(const QString& text)
{
    const bool idle = m_queue.isEmpty() && !m_reply;
    const QStringList parts = TextUtils::splitForTts(text);
    if (parts.isEmpty())
        return;
    if (idle) {
        m_gotFirst = false;
        m_emittedBytes = 0;
        m_streamEnded = false;
        m_turnT0 = QDateTime::currentMSecsSinceEpoch();
    }
    m_queue.append(parts);
    if (!m_reply)
        startNext();
}

void TtsClient::enqueueText(const QString& text)
{
    speak(text);
}

void TtsClient::endOfUtterance()
{
    m_streamEnded = true;
    maybeFinish();
}

void TtsClient::cancel()
{
    m_queue.clear();
    m_streamEnded = false;
    if (m_reply) {
        QNetworkReply* r = m_reply;
        m_reply = nullptr;
        r->abort();
        r->deleteLater();
    }
    m_rx.clear();
    m_rawPcm.clear();
    m_rawMode = false;
}

void TtsClient::maybeFinish()
{
    if (m_queue.isEmpty() && !m_reply && m_streamEnded) {
        m_streamEnded = false;
        emit allDone();
    }
}

void TtsClient::startNext()
{
    if (m_reply)
        return;
    while (!m_queue.isEmpty()) {
        const QString sentence = m_queue.takeFirst().trimmed();
        if (sentence.isEmpty())
            continue;
        emit sentenceStarted(sentence);
        m_rx.clear();
        m_rawPcm.clear();
        m_rawMode = false;
        m_reqT0 = QDateTime::currentMSecsSinceEpoch();
        if (m_cfg.protocol.compare(QStringLiteral("gsv-lite"), Qt::CaseInsensitive) == 0)
            startGsvLite(sentence);
        else
            startGptSoVits(sentence);
        return;
    }
    maybeFinish();
}

void TtsClient::startGptSoVits(const QString& sentence)
{
    QJsonObject body;
    body["text"] = sentence;
    body["text_lang"] = m_cfg.textLang;
    body["ref_audio_path"] = resolvePath(m_cfg.refAudio);
    body["prompt_text"] = m_cfg.promptText;
    body["prompt_lang"] = m_cfg.promptLang;
    body["text_split_method"] = m_cfg.streamingMode > 0 ? QStringLiteral("cut0")
                                                        : QStringLiteral("cut5");
    body["batch_size"] = 1;
    body["speed_factor"] = m_cfg.speed;
    body["temperature"] = m_cfg.temperature;
    body["top_k"] = m_cfg.topK;
    body["top_p"] = m_cfg.topP;
    body["repetition_penalty"] = 1.35;
    body["sample_steps"] = 32;
    body["seed"] = -1;
    body["parallel_infer"] = m_cfg.streamingMode > 0 ? false : true;
    body["media_type"] = QStringLiteral("raw");
    body["streaming_mode"] = m_cfg.streamingMode;
    body["overlap_length"] = m_cfg.overlapLen;
    body["min_chunk_length"] = m_cfg.minChunkLength;

    QString base = m_cfg.baseUrl;
    while (base.endsWith('/'))
        base.chop(1);
    QString ep = m_cfg.endpoint.isEmpty() ? QStringLiteral("/tts") : m_cfg.endpoint;
    if (!ep.startsWith('/'))
        ep.prepend('/');

    QNetworkRequest req{QUrl(base + ep)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", "audio/raw");
    req.setTransferTimeout(180000);

    m_reply = m_nam.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(m_reply, &QNetworkReply::readyRead, this, &TtsClient::onReadyRead);
    connect(m_reply, &QNetworkReply::finished, this, &TtsClient::onFinished);
}

void TtsClient::startGsvLite(const QString& sentence)
{
    QJsonObject body;
    body["text"] = sentence;
    body["speaker_audio"] = m_cfg.speakerAudio;
    body["prompt_audio"] = m_cfg.promptAudio;
    if (!m_cfg.promptText.trimmed().isEmpty())
        body["prompt_text"] = m_cfg.promptText;
    body["stream_mode"] = QStringLiteral("token");
    body["stream_chunk"] = m_cfg.streamChunk;
    body["overlap_len"] = m_cfg.overlapLen;
    body["boost_first_chunk"] = true;
    body["top_k"] = 15;
    body["top_p"] = 1.0;
    body["temperature"] = m_cfg.temperature;
    body["repetition_penalty"] = 1.35;
    body["noise_scale"] = 0.5;
    body["speed"] = m_cfg.speed;

    QString base = m_cfg.baseUrl;
    while (base.endsWith('/'))
        base.chop(1);
    QString ep = m_cfg.endpoint.isEmpty() ? QStringLiteral("/tts/stream") : m_cfg.endpoint;
    if (!ep.startsWith('/'))
        ep.prepend('/');

    QNetworkRequest req{QUrl(base + ep)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", "text/event-stream, audio/wav");
    req.setTransferTimeout(180000);

    m_reply = m_nam.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(m_reply, &QNetworkReply::readyRead, this, &TtsClient::onReadyRead);
    connect(m_reply, &QNetworkReply::finished, this, &TtsClient::onFinished);
}

void TtsClient::emitPcm(const QByteArray& pcmIn)
{
    QByteArray pcm = pcmIn;
    if (pcm.isEmpty())
        return;
    if (!m_gotFirst) {
        m_gotFirst = true;
        emit firstAudio(static_cast<int>(QDateTime::currentMSecsSinceEpoch() - m_reqT0));
    }
    m_emittedBytes += pcm.size();
    emit audioChunk(pcm, m_cfg.sampleRate);
}

void TtsClient::handleRawAudio(const QByteArray& chunk)
{
    if (chunk.isEmpty())
        return;
    m_rawMode = true;
    m_rawPcm.append(chunk);
    const int bps = bytesPerSample(m_cfg.pcmFormat);
    const int keep = m_rawPcm.size() % bps;
    QByteArray ready = m_rawPcm;
    if (keep > 0) {
        ready.chop(keep);
        m_rawPcm = m_rawPcm.right(keep);
    } else {
        m_rawPcm.clear();
    }
    if (ready.isEmpty())
        return;
    if (bps == 4) {
        // float32 → int16，避免上层再判断格式
        emitPcm(Wav::floatToS16(ready));
    } else {
        emitPcm(ready);
    }
}

void TtsClient::onReadyRead()
{
    if (!m_reply)
        return;
    const QByteArray chunk = m_reply->readAll();
    if (chunk.isEmpty())
        return;
    const QByteArray ct = m_reply->header(QNetworkRequest::ContentTypeHeader).toByteArray();
    if (m_rawMode || !ct.startsWith("text/event-stream")) {
        // GPT-SoVITS 返回 audio/raw，GSV-Lite 兜底也可能直接给 WAV/裸流
        if (chunk.startsWith("RIFF") || m_rawMode || m_cfg.protocol != QStringLiteral("gsv-lite"))
            handleRawAudio(chunk);
        else {
            m_rx.append(chunk);
            int idx;
            while ((idx = m_rx.indexOf('\n')) >= 0) {
                QByteArray line = m_rx.left(idx);
                m_rx.remove(0, idx + 1);
                if (line.endsWith('\r'))
                    line.chop(1);
                handleSseLine(line);
            }
        }
        return;
    }

    m_rx.append(chunk);
    int idx;
    while ((idx = m_rx.indexOf('\n')) >= 0) {
        QByteArray line = m_rx.left(idx);
        m_rx.remove(0, idx + 1);
        if (line.endsWith('\r'))
            line.chop(1);
        handleSseLine(line);
    }
}

void TtsClient::handleSseLine(const QByteArray& lineRaw)
{
    const QByteArray line = lineRaw.trimmed();
    if (line.isEmpty() || line.startsWith("event:") || line.startsWith(":"))
        return;
    if (!line.startsWith("data:"))
        return;
    const QByteArray payload = line.mid(5).trimmed();
    QJsonParseError pe{};
    const QJsonDocument doc = QJsonDocument::fromJson(payload, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject())
        return;
    const QJsonObject o = doc.object();
    if (o.contains(QStringLiteral("error"))) {
        emit failed(o.value(QStringLiteral("error")).toString());
        return;
    }
    const QString b64 = o.value(QStringLiteral("audio")).toString();
    if (b64.isEmpty())
        return;
    const QByteArray audio = QByteArray::fromBase64(b64.toLatin1());
    if (audio.isEmpty())
        return;
    const int rate = o.value(QStringLiteral("sample_rate")).toInt(32000);
    const double dur = o.value(QStringLiteral("duration")).toDouble(0.0);
    emitAudio(audio, rate, dur);
}

void TtsClient::emitAudio(const QByteArray& audioRaw, int sampleRate, double duration)
{
    QByteArray audio = audioRaw;
    QByteArray pcm;

    if (audio.startsWith("RIFF")) {
        int rate = sampleRate, ch = 1, bits = 16, off = 44;
        if (Wav::parse(audio, &rate, &ch, &bits, &off) && audio.size() > off) {
            pcm = audio.mid(off);
            sampleRate = rate;
        } else {
            pcm = audio.mid(44);
        }
    } else {
        const double expectF32 = duration > 0 ? duration * sampleRate * 4.0 : -1;
        const double expectS16 = duration > 0 ? duration * sampleRate * 2.0 : -1;
        const qsizetype n = audio.size();
        if (expectF32 > 0 && std::fabs(double(n) - expectF32) < std::fabs(double(n) - expectS16))
            pcm = Wav::floatToS16(audio);
        else if (duration <= 0 && n > 8192 && (n % 4 == 0))
            pcm = Wav::floatToS16(audio);
        else
            pcm = audio;
    }
    if (pcm.size() & 1)
        pcm.chop(1);
    if (pcm.isEmpty())
        return;
    m_emittedBytes += pcm.size();
    emit audioChunk(pcm, sampleRate);
}

void TtsClient::onFinished()
{
    if (!m_reply)
        return;
    QNetworkReply* r = m_reply;

    const int code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray tail = r->readAll();
    // 4xx/5xx 的 body 是错误说明，不是音频——别把它当 PCM 播出去（会「咔」一声）
    if (code < 400 && !tail.isEmpty()) {
        if (m_rawMode || m_cfg.protocol != QStringLiteral("gsv-lite"))
            handleRawAudio(tail);
        else {
            m_rx.append(tail);
            for (const QByteArray& line : m_rx.split('\n')) {
                QByteArray l = line;
                if (l.endsWith('\r'))
                    l.chop(1);
                handleSseLine(l);
            }
        }
    }
    // 残包（不足一个样本）补零后照样送出，避免最后一个音节被吞
    if (!m_rawPcm.isEmpty()) {
        m_rawPcm.append(QByteArray(bytesPerSample(m_cfg.pcmFormat) - m_rawPcm.size(), '\0'));
        QByteArray rest = m_rawPcm;
        m_rawPcm.clear();
        if (m_cfg.pcmFormat.compare(QStringLiteral("f32le"), Qt::CaseInsensitive) == 0)
            emitPcm(Wav::floatToS16(rest));
        else
            emitPcm(rest);
    }

    const auto err = r->error();
    const QString errStr = r->errorString();
    m_reply = nullptr;
    r->deleteLater();

    if (code >= 400) {
        const QString detail = errorDetail(tail);
        emit failed(detail.isEmpty() ? QStringLiteral("TTS 服务返回 HTTP %1").arg(code)
                                     : QStringLiteral("TTS 服务返回 HTTP %1 · %2").arg(code).arg(detail));
    } else if (err != QNetworkReply::NoError && err != QNetworkReply::OperationCanceledError)
        emit failed(QStringLiteral("TTS 请求失败：%1").arg(errStr));

    if (!m_queue.isEmpty())
        startNext();
    else
        maybeFinish();
}
