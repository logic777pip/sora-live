#include "AsrClient.h"

#include "TextUtils.h"

#include <QDateTime>
#include <QHttpMultiPart>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QDebug>

AsrClient::AsrClient(QObject* parent) : QObject(parent)
{
    m_nam.setTransferTimeout(90000);
}

void AsrClient::cancel()
{
    if (!m_reply)
        return;
    QNetworkReply* r = m_reply;
    m_reply = nullptr;
    r->abort();
    r->deleteLater();
}

void AsrClient::transcribe(const QByteArray& wav)
{
    if (m_reply) {
        emit failed(QStringLiteral("上一段还在识别"));
        return;
    }
    if (wav.isEmpty()) {
        emit failed(QStringLiteral("音频为空"));
        return;
    }

    QString base = m_cfg.baseUrl;
    while (base.endsWith('/'))
        base.chop(1);
    QNetworkRequest req(QUrl(base + QStringLiteral("/inference")));
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(90000);

    auto* multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);

    QHttpPart filePart;
    filePart.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("audio/wav"));
    filePart.setHeader(QNetworkRequest::ContentDispositionHeader,
                       QStringLiteral("form-data; name=\"file\"; filename=\"utterance.wav\""));
    filePart.setBody(wav);
    multi->append(filePart);

    auto addField = [&](const QString& name, const QString& value) {
        QHttpPart p;
        p.setHeader(QNetworkRequest::ContentDispositionHeader,
                    QStringLiteral("form-data; name=\"%1\"").arg(name));
        p.setBody(value.toUtf8());
        multi->append(p);
    };
    addField(QStringLiteral("response_format"), QStringLiteral("json"));
    addField(QStringLiteral("prompt"), QStringLiteral("以下是普通话的句子。"));
    addField(QStringLiteral("temperature"), QStringLiteral("0.0"));
    addField(QStringLiteral("temperature_inc"), QStringLiteral("0.2"));
    if (!m_cfg.language.isEmpty() && m_cfg.language != QStringLiteral("auto"))
        addField(QStringLiteral("language"), m_cfg.language);

    m_t0 = QDateTime::currentMSecsSinceEpoch();
    m_reply = m_nam.post(req, multi);
    multi->setParent(m_reply);

    connect(m_reply, &QNetworkReply::finished, this, [this]() {
        if (!m_reply)
            return;
        QNetworkReply* r = m_reply;
        m_reply = nullptr;
        const QByteArray body = r->readAll();
        const auto err = r->error();
        const QString errStr = r->errorString();
        r->deleteLater();

        if (err != QNetworkReply::NoError) {
            finish(QString(), QStringLiteral("识别服务不可用：%1").arg(errStr));
            return;
        }

        QString text;
        QJsonParseError pe{};
        const QJsonDocument doc = QJsonDocument::fromJson(body, &pe);
        if (pe.error == QJsonParseError::NoError && doc.isObject()) {
            text = doc.object().value(QStringLiteral("text")).toString();
        } else {
            text = QString::fromUtf8(body);
        }
        finish(text, QString());
    });
}

void AsrClient::finish(const QString& text, const QString& error)
{
    const int ms = static_cast<int>(QDateTime::currentMSecsSinceEpoch() - m_t0);
    if (!error.isEmpty()) {
        emit failed(error);
        return;
    }
    QString t = text;
    t.replace(QStringLiteral("[00:00"), QString());
    t = TextUtils::toSimplified(t).trimmed();
    if (TextUtils::looksLikeAsrHallucination(t)) {
        emit recognized(QString(), ms);
        return;
    }
    emit recognized(t, ms);
}
