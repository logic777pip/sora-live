#pragma once

#include "Config.h"

#include <QNetworkAccessManager>
#include <QObject>

class QNetworkReply;

class AsrClient : public QObject {
    Q_OBJECT
public:
    explicit AsrClient(QObject* parent = nullptr);

    void configure(const AsrConfig& cfg) { m_cfg = cfg; }
    void transcribe(const QByteArray& wav);
    void cancel();
    bool busy() const { return m_reply != nullptr; }

signals:
    void recognized(const QString& text, int elapsedMs);
    void failed(const QString& reason);

private:
    void finish(const QString& text, const QString& error);

    AsrConfig m_cfg;
    QNetworkAccessManager m_nam;
    QNetworkReply* m_reply = nullptr;
    qint64 m_t0 = 0;
};
