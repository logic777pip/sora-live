#pragma once

#include <QPointer>
#include <QTimer>
#include <QWidget>

class QPropertyAnimation;

// 桌宠头顶的气泡：流式打字机 + 自动显隐
class SpeechBubble : public QWidget {
    Q_OBJECT
public:
    explicit SpeechBubble(QWidget* parent = nullptr);

    void setAnchor(const QRect& petGlobalRect);
    void showMessage(const QString& name, const QString& text, bool streaming, bool dim = false);
    void appendDelta(const QString& delta);
    void setStreaming(bool on);
    void setText(const QString& text);
    void finish(int hideDelayMs);
    void hideNow();
    void setMaxWidth(int px) { m_maxWidth = px; }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    void relayout();
    void scheduleHide(int ms);
    void fadeTo(double target, int ms);

    QString m_name;
    QString m_full;
    QString m_visible;
    bool m_streaming = false;
    bool m_dim = false;
    int m_reveal = 0;
    int m_maxWidth = 380;
    QRect m_anchor;
    QTimer m_typeTimer;
    QTimer m_hideTimer;
    QPropertyAnimation* m_fade = nullptr; // 由 destroyed 信号保证置空
    qreal m_opacity = 1.0;
};
