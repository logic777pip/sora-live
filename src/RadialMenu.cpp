#include "RadialMenu.h"

#include "Theme.h"

#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QVariantAnimation>
#include <QtMath>
#include <algorithm>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
constexpr int kMenuSize = 400;
constexpr qreal kRadius = 116.0;
constexpr qreal kItemR = 25.0;
} // namespace

RadialMenu::RadialMenu(QWidget* parent) : QWidget(parent)
{
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    resize(kMenuSize, kMenuSize);

    m_items = {
        {Talk, QStringLiteral("说话"), QStringLiteral("语音开关")},
        {Type, QStringLiteral("打字"), QStringLiteral("键盘对话")},
        {Avatar, QStringLiteral("形象"), QStringLiteral("切换立绘")},
        {Dashboard, QStringLiteral("仪表"), QStringLiteral("资源占用")},
        {Mute, QStringLiteral("静音"), QStringLiteral("TTS 开关")},
        {Settings, QStringLiteral("设置"), QStringLiteral("连接与参数")},
        {Quit, QStringLiteral("退出"), QStringLiteral("结束程序")},
    };

    m_animObj = new QVariantAnimation(this);
    m_animObj->setDuration(170);
    m_animObj->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_animObj, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        m_anim = v.toReal();
        update();
    });
    connect(m_animObj, &QVariantAnimation::finished, this, [this]() {
        if (m_closing) {
            m_closing = false;
            hide();
        }
    });
}

void RadialMenu::popupAt(const QPoint& globalPos, const QRect& avoidRect)
{
    QScreen* scr = QGuiApplication::screenAt(globalPos);
    if (!scr)
        scr = QGuiApplication::primaryScreen();
    const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    // 默认居中于鼠标点
    const QPoint base = globalPos - QPoint(kMenuSize / 2, kMenuSize / 2);
    QRect target = placeNear(base, avoidRect, avail);
    move(target.topLeft());

    m_hover = -1;
    m_closing = false;
    m_anim = 0.0;
    show();
    raiseToTop();
    setFocus();
    m_animObj->stop();
    m_animObj->setStartValue(0.0);
    m_animObj->setEndValue(1.0);
    m_animObj->start();
}

QRect RadialMenu::placeNear(const QPoint& base, const QRect& avoid, const QRect& avail) const
{
    auto clampInto = [&avail](const QPoint& p) {
        // 屏幕可用区比菜单还小时（高缩放的笔记本屏），hi 会小于 lo —— std::clamp 要求 lo<=hi，
        // 否则是 UB。这里退化成"贴左上角"。
        const int maxX = std::max(avail.left(), avail.right() - kMenuSize);
        const int maxY = std::max(avail.top(), avail.bottom() - kMenuSize);
        return QRect(QPoint(std::clamp(p.x(), avail.left(), maxX),
                            std::clamp(p.y(), avail.top(), maxY)),
                     QSize(kMenuSize, kMenuSize));
    };

    const QRect fallback = clampInto(base);
    if (avoid.isEmpty() || !fallback.intersects(avoid))
        return fallback;

    // 压在身上了：依次试右 / 左 / 下 / 上四个方位，取第一个不重叠且在屏幕内的
    const int gap = 10;
    const int cx = base.x() + kMenuSize / 2;
    const int cy = base.y() + kMenuSize / 2;
    const QPoint candidates[] = {
        QPoint(avoid.right() + gap, cy - kMenuSize / 2),
        QPoint(avoid.left() - gap - kMenuSize, cy - kMenuSize / 2),
        QPoint(cx - kMenuSize / 2, avoid.bottom() + gap),
        QPoint(cx - kMenuSize / 2, avoid.top() - gap - kMenuSize),
    };
    for (const QPoint& c : candidates) {
        const QRect r = clampInto(c);
        if (!r.intersects(avoid))
            return r;
    }

    // 屏幕太窄，躲不开：留在鼠标点，靠层序保证点得到（raiseToTop）
    return fallback;
}

void RadialMenu::raiseToTop()
{
#ifdef Q_OS_WIN
    SetWindowPos(reinterpret_cast<HWND>(winId()), HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
#else
    raise();
#endif
}

void RadialMenu::setRuntimeState(const QString& stateText, bool listening, bool muted)
{
    m_stateText = stateText;
    m_listening = listening;
    m_muted = muted;
    update();
}

QPointF RadialMenu::itemCenter(int index, qreal radius) const
{
    const int n = m_items.size();
    const qreal angleDeg = -90.0 + 360.0 * index / n;
    const qreal a = qDegreesToRadians(angleDeg);
    return QPointF(width() / 2.0 + std::cos(a) * radius, height() / 2.0 + std::sin(a) * radius);
}

int RadialMenu::hitTest(const QPointF& p) const
{
    int best = -1;
    qreal bestD = 1e9;
    for (int i = 0; i < m_items.size(); ++i) {
        const QPointF c = itemCenter(i, kRadius);
        const qreal d = QLineF(p, c).length();
        if (d < kItemR + 14 && d < bestD) {
            bestD = d;
            best = i;
        }
    }
    return best;
}

void RadialMenu::drawGlyph(QPainter* p, int action, const QRectF& r, const QColor& color)
{
    QPen pen(color, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p->setPen(pen);
    p->setBrush(Qt::NoBrush);
    const QPointF c = r.center();

    switch (action) {
    case Talk: {
        QPainterPath mic;
        mic.addRoundedRect(QRectF(c.x() - 4.2, c.y() - 8.0, 8.4, 11.0), 4.2, 4.2);
        p->drawPath(mic);
        QRectF arc(c.x() - 7.0, c.y() - 5.0, 14.0, 12.0);
        p->drawArc(arc, 180 * 16, 180 * 16);
        p->drawLine(QPointF(c.x(), c.y() + 7.0), QPointF(c.x(), c.y() + 9.5));
        p->drawLine(QPointF(c.x() - 3.5, c.y() + 9.5), QPointF(c.x() + 3.5, c.y() + 9.5));
        break;
    }
    case Type: {
        p->drawRoundedRect(QRectF(c.x() - 9, c.y() - 5.5, 18, 11), 2.4, 2.4);
        p->setBrush(color);
        for (int i = -1; i <= 1; ++i)
            p->drawEllipse(QPointF(c.x() + i * 4.2, c.y()), 1.0, 1.0);
        p->drawLine(QPointF(c.x() - 4.5, c.y() + 3.0), QPointF(c.x() + 4.5, c.y() + 3.0));
        break;
    }
    case Avatar: {
        p->drawEllipse(QPointF(c.x(), c.y() - 4.2), 4.2, 4.2);
        QPainterPath body;
        body.moveTo(c.x() - 7.5, c.y() + 8.0);
        body.cubicTo(c.x() - 7.0, c.y() + 0.5, c.x() + 7.0, c.y() + 0.5, c.x() + 7.5, c.y() + 8.0);
        p->drawPath(body);
        break;
    }
    case Dashboard: {
        p->setBrush(color);
        p->setPen(Qt::NoPen);
        p->drawRoundedRect(QRectF(c.x() - 8.0, c.y() + 1.0, 3.6, 7.0), 1.4, 1.4);
        p->drawRoundedRect(QRectF(c.x() - 1.8, c.y() - 4.0, 3.6, 12.0), 1.4, 1.4);
        p->drawRoundedRect(QRectF(c.x() + 4.4, c.y() - 7.5, 3.6, 15.5), 1.4, 1.4);
        break;
    }
    case Mute: {
        QPainterPath spk;
        spk.moveTo(c.x() - 8.5, c.y() - 3.2);
        spk.lineTo(c.x() - 4.6, c.y() - 3.2);
        spk.lineTo(c.x() - 0.6, c.y() - 7.0);
        spk.lineTo(c.x() - 0.6, c.y() + 7.0);
        spk.lineTo(c.x() - 4.6, c.y() + 3.2);
        spk.lineTo(c.x() - 8.5, c.y() + 3.2);
        spk.closeSubpath();
        p->drawPath(spk);
        if (m_muted) {
            p->setPen(QPen(Theme::Bad, 1.7, Qt::SolidLine, Qt::RoundCap));
            p->drawLine(QPointF(c.x() + 2.5, c.y() + 4.5), QPointF(c.x() + 8.5, c.y() - 4.5));
            p->drawLine(QPointF(c.x() + 2.5, c.y() - 4.5), QPointF(c.x() + 8.5, c.y() + 4.5));
        } else {
            p->drawArc(QRectF(c.x() + 0.5, c.y() - 5.0, 7.0, 10.0), -60 * 16, 120 * 16);
            p->drawArc(QRectF(c.x() - 0.5, c.y() - 8.0, 12.0, 16.0), -60 * 16, 120 * 16);
        }
        break;
    }
    case Settings: {
        p->drawEllipse(c, 4.6, 4.6);
        for (int i = 0; i < 8; ++i) {
            const qreal a = qDegreesToRadians(i * 45.0);
            p->drawLine(QPointF(c.x() + std::cos(a) * 6.6, c.y() + std::sin(a) * 6.6),
                        QPointF(c.x() + std::cos(a) * 9.4, c.y() + std::sin(a) * 9.4));
        }
        break;
    }
    case Quit: {
        p->drawArc(QRectF(c.x() - 7.0, c.y() - 7.0, 14.0, 14.0), 55 * 16, 250 * 16);
        p->drawLine(QPointF(c.x(), c.y() - 9.5), QPointF(c.x(), c.y() + 0.5));
        break;
    }
    default:
        break;
    }
}

void RadialMenu::paintEvent(QPaintEvent*)
{
    if (m_anim <= 0.005)
        return;

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.setOpacity(std::clamp(m_anim, 0.0, 1.0));

    const QPointF center(width() / 2.0, height() / 2.0);
    p.save();
    p.translate(center);
    p.scale(0.88 + 0.12 * m_anim, 0.88 + 0.12 * m_anim);
    p.translate(-center);

    // 背景光盘
    QRadialGradient bg(center, kRadius + 62);
    bg.setColorAt(0.0, QColor(26, 27, 35, 244));
    bg.setColorAt(0.55, QColor(20, 21, 28, 238));
    bg.setColorAt(0.86, QColor(16, 17, 22, 224));
    bg.setColorAt(1.0, QColor(12, 13, 17, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(bg);
    p.drawEllipse(center, kRadius + 66, kRadius + 66);

    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(232, 158, 176, 46), 1.0));
    p.drawEllipse(center, kRadius, kRadius);
    p.setPen(QPen(QColor(255, 255, 255, 16), 1.0, Qt::DashLine));
    p.drawEllipse(center, kRadius - 42, kRadius - 42);

    // 中心
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(30, 31, 40, 245));
    p.drawEllipse(center, 36, 36);
    p.setBrush(QColor(232, 158, 176, 26));
    p.drawEllipse(center, 30, 30);

    QFont nameFont(Theme::uiFamily());
    nameFont.setPixelSize(20);
    nameFont.setBold(true);
    p.setFont(nameFont);
    p.setPen(Theme::Accent);
    p.drawText(QRectF(center.x() - 30, center.y() - 20, 60, 26), Qt::AlignCenter, QStringLiteral("穹"));

    QFont tiny = Theme::uiFont(9);
    p.setFont(tiny);
    p.setPen(Theme::TextDim);
    p.drawText(QRectF(center.x() - 34, center.y() + 6, 68, 16), Qt::AlignCenter,
               m_stateText + (m_listening ? QStringLiteral(" · 听") : QStringLiteral(" · 静")));

    // 菜单项
    for (int i = 0; i < m_items.size(); ++i) {
        const QPointF c = itemCenter(i, kRadius);
        const bool hov = (i == m_hover);
        const QRectF circle(c.x() - kItemR, c.y() - kItemR, kItemR * 2, kItemR * 2);

        if (hov) {
            QRadialGradient glow(c, kItemR + 16);
            glow.setColorAt(0.0, QColor(232, 158, 176, 90));
            glow.setColorAt(1.0, QColor(232, 158, 176, 0));
            p.setPen(Qt::NoPen);
            p.setBrush(glow);
            p.drawEllipse(c, kItemR + 16, kItemR + 16);
        }

        p.setBrush(hov ? Theme::Accent : QColor(46, 48, 60, 246));
        p.setPen(QPen(hov ? QColor(255, 255, 255, 60) : QColor(255, 255, 255, 22), 1.0));
        p.drawEllipse(circle);

        drawGlyph(&p, m_items[i].action, circle, hov ? QColor(26, 18, 22) : Theme::Text);

        // 标签
        const qreal angleDeg = -90.0 + 360.0 * i / m_items.size();
        const qreal a = qDegreesToRadians(angleDeg);
        const qreal labelR = kRadius + 44;
        const QPointF lp(center.x() + std::cos(a) * labelR, center.y() + std::sin(a) * labelR);
        QFont lf = Theme::uiFont(hov ? 12 : 11, hov);
        p.setFont(lf);
        p.setPen(hov ? Theme::Accent : QColor(216, 219, 228, 226));
        QRectF lr(lp.x() - 46, lp.y() - 10, 92, 20);
        int flags = Qt::AlignCenter;
        if (std::cos(a) > 0.35)
            flags = Qt::AlignLeft | Qt::AlignVCenter;
        else if (std::cos(a) < -0.35)
            flags = Qt::AlignRight | Qt::AlignVCenter;
        p.drawText(lr, flags, m_items[i].label);
    }

    if (m_hover >= 0) {
        QFont hf = Theme::uiFont(9);
        p.setFont(hf);
        p.setPen(QColor(255, 255, 255, 120));
        p.drawText(QRectF(center.x() - 60, center.y() + 60, 120, 16), Qt::AlignCenter,
                   m_items[m_hover].hint);
    }

    p.restore();
}

void RadialMenu::mouseMoveEvent(QMouseEvent* e)
{
    const int h = hitTest(e->position());
    if (h != m_hover) {
        m_hover = h;
        update();
    }
}

void RadialMenu::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::RightButton) {
        m_closing = true;
        m_animObj->stop();
        m_animObj->setStartValue(m_anim);
        m_animObj->setEndValue(0.0);
        m_animObj->start();
        return;
    }
    const int idx = hitTest(e->position());
    if (idx >= 0) {
        const int action = m_items[idx].action;
        hide();
        emit triggered(action);
    }
}

void RadialMenu::keyPressEvent(QKeyEvent* e)
{
    if (e->key() == Qt::Key_Escape) {
        hide();
        return;
    }
    QWidget::keyPressEvent(e);
}

void RadialMenu::hideEvent(QHideEvent* e)
{
    m_anim = 0.0;
    m_hover = -1;
    emit closed();
    QWidget::hideEvent(e);
}
