#include "SpeechBubble.h"

#include "Theme.h"

#include <QFontMetrics>
#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>
#include <QScreen>
#include <algorithm>

SpeechBubble::SpeechBubble(QWidget* parent) : QWidget(parent)
{
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setWindowTitle(QStringLiteral("SoraLiveBubble"));

    m_typeTimer.setInterval(16);
    connect(&m_typeTimer, &QTimer::timeout, this, [this]() {
        if (m_reveal < m_full.size()) {
            const int step = m_streaming ? 2 : 4;
            m_reveal = std::min<int>(m_full.size(), m_reveal + step);
            relayout();
        } else if (!m_streaming) {
            m_typeTimer.stop();
        }
    });

    m_hideTimer.setSingleShot(true);
    connect(&m_hideTimer, &QTimer::timeout, this, [this]() {
        if (m_streaming)
            return;
        fadeTo(0.0, 220);
    });
}

void SpeechBubble::setAnchor(const QRect& petGlobalRect)
{
    m_anchor = petGlobalRect;
    if (!m_full.isEmpty())
        relayout();
}

void SpeechBubble::showMessage(const QString& name, const QString& text, bool streaming, bool dim)
{
    m_name = name;
    m_full = text;
    m_streaming = streaming;
    m_dim = dim;
    m_reveal = streaming ? std::min<int>(text.size(), 2) : 0;
    m_hideTimer.stop();
    fadeTo(1.0, 140);
    relayout();
    show();
    raise();
    if (!m_typeTimer.isActive())
        m_typeTimer.start();
}

void SpeechBubble::appendDelta(const QString& delta)
{
    if (delta.isEmpty())
        return;
    m_full += delta;
    if (m_reveal > m_full.size())
        m_reveal = m_full.size();
    if (!isVisible())
        show();
    relayout();
    if (!m_typeTimer.isActive())
        m_typeTimer.start();
}

void SpeechBubble::setStreaming(bool on)
{
    m_streaming = on;
    if (!on && m_reveal >= m_full.size() && m_hideTimer.isActive() == false) {
        // 等打字机播完再进入倒计时
    }
}

void SpeechBubble::setText(const QString& text)
{
    m_full = text;
    m_reveal = text.size();
    relayout();
}

void SpeechBubble::finish(int hideDelayMs)
{
    m_streaming = false;
    scheduleHide(hideDelayMs);
}

void SpeechBubble::hideNow()
{
    m_hideTimer.stop();
    m_typeTimer.stop();
    hide();
}

void SpeechBubble::scheduleHide(int ms)
{
    m_hideTimer.start(std::max(600, ms));
}

void SpeechBubble::fadeTo(double target, int ms)
{
    if (qFuzzyCompare(m_opacity, target) && isVisible())
        return;
    // 先停掉旧动画；旧动画是 DeleteWhenStopped，指针可能已失效，
    // 因此统一用 destroyed 信号把 m_fade 清空，绝不对它二次解引用。
    QPointer<QPropertyAnimation> old = m_fade;
    m_fade = nullptr;
    if (old) {
        old->stop();
        old->deleteLater();
    }
    auto* anim = new QPropertyAnimation(this, "windowOpacity", this);
    anim->setDuration(ms);
    anim->setStartValue(windowOpacity() < 0.02 && target > 0.5 ? 0.0 : windowOpacity());
    anim->setEndValue(target);
    anim->setEasingCurve(QEasingCurve::OutCubic);
    connect(anim, &QPropertyAnimation::finished, this, [this, target]() {
        m_opacity = target;
        if (target <= 0.01)
            hide();
    });
    // 动画自销毁后必须把成员指针置空，否则下一次 fadeTo 会踩野指针（历史崩溃点）
    connect(anim, &QObject::destroyed, this, [this, anim]() {
        if (m_fade == anim)
            m_fade = nullptr;
    });
    m_fade = anim;
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

void SpeechBubble::relayout()
{
    QFont nameFont = Theme::uiFont(12, true);
    QFont bodyFont = Theme::uiFont(14);

    const int padX = 16;
    const int padTop = 10;
    const int padBottom = 14;
    const int tailH = 10;

    QFontMetrics bodyFm(bodyFont);
    const int textW = std::min(m_maxWidth, 360);
    const QRect textRect = bodyFm.boundingRect(QRect(0, 0, textW, 4000), Qt::TextWordWrap, m_full);
    const int bodyH = std::max(24, textRect.height());
    const int nameH = 18;

    const int w = std::min(m_maxWidth, std::max(180, textRect.width() + padX * 2 + 6));
    const int h = padTop + nameH + 4 + bodyH + padBottom + tailH;

    // 可见字符
    m_visible = m_full.left(std::min<int>(m_reveal, m_full.size()));

    QSize newSize(w, h);
    if (size() != newSize)
        resize(newSize);

    if (m_anchor.isValid()) {
        QScreen* scr = QGuiApplication::screenAt(m_anchor.center());
        if (!scr)
            scr = QGuiApplication::primaryScreen();
        const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);
        int x = m_anchor.center().x() - w / 2;
        int y = m_anchor.top() + int(m_anchor.height() * 0.12) - h;
        if (y < avail.top() + 8)
            y = m_anchor.top() + int(m_anchor.height() * 0.55);
        x = std::clamp(x, avail.left() + 8, avail.right() - w - 8);
        y = std::clamp(y, avail.top() + 8, avail.bottom() - h - 8);
        move(x, y);
    }
    update();
}

void SpeechBubble::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const qreal tailH = 10.0;
    const QRectF body(1, 1, width() - 2, height() - 2 - tailH);

    QPainterPath path;
    path.addRoundedRect(body, 14, 14);
    const qreal tailX = std::clamp(body.center().x(), body.left() + 26.0, body.right() - 26.0);
    QPainterPath tail;
    tail.moveTo(tailX - 8, body.bottom() - 1);
    tail.lineTo(tailX + 2, body.bottom() + tailH);
    tail.lineTo(tailX + 10, body.bottom() - 1);
    tail.closeSubpath();
    path = path.united(tail);

    QLinearGradient g(0, 0, 0, height());
    g.setColorAt(0.0, QColor(30, 30, 38, 246));
    g.setColorAt(1.0, QColor(20, 21, 27, 246));
    p.setPen(QPen(m_dim ? QColor(255, 255, 255, 22) : QColor(232, 158, 176, 70), 1.0));
    p.setBrush(g);
    p.drawPath(path);

    // 左侧竖线点缀
    p.setPen(Qt::NoPen);
    p.setBrush(m_dim ? Theme::Accent2 : Theme::Accent);
    p.drawRoundedRect(QRectF(body.left() + 1.0, body.top() + 10, 2.6, body.height() - 22), 1.3, 1.3);

    // 名字
    QFont nameFont = Theme::uiFont(12, true);
    p.setFont(nameFont);
    p.setPen(m_dim ? Theme::Accent2 : Theme::Accent);
    p.drawText(QRectF(16, 8, width() - 32, 16), Qt::AlignLeft | Qt::AlignVCenter, m_name);

    // 正文
    QFont bodyFont = Theme::uiFont(14);
    p.setFont(bodyFont);
    p.setPen(m_dim ? QColor(210, 214, 224) : Theme::Text);
    const QRectF textBox(16, 30, width() - 32, body.height() - 40);
    p.drawText(textBox, Qt::TextWordWrap | Qt::AlignLeft | Qt::AlignTop, m_visible);

    // 流式光标
    if (m_streaming && m_reveal >= m_full.size()) {
        QFontMetrics fm(bodyFont);
        const QString lastLine = m_visible.section(QChar('\n'), -1);
        const int lineW = std::min<int>(int(fm.horizontalAdvance(lastLine)), int(textBox.width()));
        const int lines = std::max(1, fm.boundingRect(QRect(0, 0, int(textBox.width()), 4000),
                                                       Qt::TextWordWrap, m_visible).height() / fm.lineSpacing());
        const qreal cy = textBox.top() + (lines - 1) * fm.lineSpacing();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(232, 158, 176, 200));
        p.drawRoundedRect(QRectF(textBox.left() + lineW + 2, cy + 3, 6, fm.ascent() - 4), 2, 2);
    }
}
