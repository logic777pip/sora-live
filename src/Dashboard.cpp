#include "Dashboard.h"

#include "Theme.h"

#include <QGuiApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>
#include <QScreen>
#include <QtMath>
#include <algorithm>

namespace {
QColor stateColor(const QString& s)
{
    if (s.contains(QStringLiteral("就绪")) || s.contains(QStringLiteral("运行")))
        return Theme::Good;
    if (s.contains(QStringLiteral("启动")) || s.contains(QStringLiteral("加载")))
        return Theme::Warn;
    if (s.contains(QStringLiteral("失败")) || s.contains(QStringLiteral("错误")))
        return Theme::Bad;
    return QColor(130, 134, 146);
}
} // namespace

Dashboard::Dashboard(QWidget* parent) : QWidget(parent)
{
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setFixedSize(430, 336);
    setWindowTitle(QStringLiteral("SoraLiveDashboard"));
    setCursor(Qt::SizeAllCursor);
}

void Dashboard::setSnapshot(const MetricsSnapshot& s)
{
    m_s = s;
    m_hist.append(s.tokPerSec);
    while (m_hist.size() > 60)
        m_hist.removeFirst();
    if (isVisible())
        update();
}

void Dashboard::showNear(const QRect& petRect)
{
    QScreen* scr = QGuiApplication::screenAt(petRect.center());
    if (!scr)
        scr = QGuiApplication::primaryScreen();
    const QRect a = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    int x = petRect.right() + 12;
    if (x + width() > a.right() - 8)
        x = petRect.left() - width() - 12;
    if (x < a.left() + 8)
        x = a.left() + 8;
    int y = petRect.bottom() - height();
    y = std::clamp(y, a.top() + 8, a.bottom() - height() - 8);
    move(x, y);

    setWindowOpacity(0.0);
    show();
    raise();
    auto* anim = new QPropertyAnimation(this, "windowOpacity", this);
    anim->setDuration(160);
    anim->setStartValue(0.0);
    anim->setEndValue(1.0);
    anim->setEasingCurve(QEasingCurve::OutCubic);
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

void Dashboard::drawRing(QPainter* p, const QPointF& c, qreal r, double pct, const QString& label,
                         const QString& sub, const QColor& color)
{
    pct = std::clamp(pct, 0.0, 100.0);
    p->setBrush(Qt::NoBrush);
    p->setPen(QPen(QColor(255, 255, 255, 24), 5.0, Qt::SolidLine, Qt::RoundCap));
    p->drawEllipse(c, r, r);

    p->setPen(QPen(color, 5.0, Qt::SolidLine, Qt::RoundCap));
    p->drawArc(QRectF(c.x() - r, c.y() - r, r * 2, r * 2), 90 * 16, -int(pct / 100.0 * 360 * 16));

    QFont vf = Theme::uiFont(13, true);
    p->setFont(vf);
    p->setPen(Theme::Text);
    p->drawText(QRectF(c.x() - r, c.y() - 9, r * 2, 18), Qt::AlignCenter,
                QStringLiteral("%1%").arg(int(std::lround(pct))));

    QFont lf = Theme::uiFont(10);
    p->setFont(lf);
    p->setPen(Theme::TextDim);
    p->drawText(QRectF(c.x() - 50, c.y() + r + 6, 100, 14), Qt::AlignCenter, label);

    QFont sf = Theme::uiFont(9);
    p->setFont(sf);
    p->setPen(QColor(120, 124, 136));
    p->drawText(QRectF(c.x() - 55, c.y() + r + 21, 110, 13), Qt::AlignCenter, sub);
}

void Dashboard::drawStatusRow(QPainter* p, int y, const QString& name, const QString& state,
                              const QString& detail, const QColor& dot)
{
    p->setPen(Qt::NoPen);
    p->setBrush(dot);
    p->drawEllipse(QPointF(276, y + 7), 3.4, 3.4);

    QFont nf = Theme::uiFont(10, true);
    p->setFont(nf);
    p->setPen(Theme::Text);
    p->drawText(QRectF(286, y - 2, 60, 18), Qt::AlignLeft | Qt::AlignVCenter, name);

    QFont sf = Theme::uiFont(9);
    p->setFont(sf);
    p->setPen(Theme::TextDim);
    p->drawText(QRectF(340, y - 2, 76, 18), Qt::AlignRight | Qt::AlignVCenter, state);

    if (!detail.isEmpty()) {
        p->setPen(QColor(120, 124, 136));
        p->drawText(QRectF(276, y + 15, 140, 14), Qt::AlignLeft | Qt::AlignVCenter, detail);
    }
}

void Dashboard::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const QRectF panel(1, 1, width() - 2, height() - 2);
    QPainterPath path;
    path.addRoundedRect(panel, 16, 16);

    QLinearGradient g(0, 0, 0, height());
    g.setColorAt(0.0, QColor(27, 28, 36, 246));
    g.setColorAt(1.0, QColor(17, 18, 24, 248));
    p.setPen(QPen(QColor(255, 255, 255, 24), 1.0));
    p.setBrush(g);
    p.drawPath(path);

    // 顶部高光
    QLinearGradient hl(0, 0, 0, 60);
    hl.setColorAt(0.0, QColor(232, 158, 176, 26));
    hl.setColorAt(1.0, QColor(232, 158, 176, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(hl);
    p.drawRoundedRect(QRectF(1, 1, width() - 2, 60), 16, 16);

    QFont tf = Theme::uiFont(12, true);
    p.setFont(tf);
    p.setPen(Theme::Text);
    p.drawText(QRectF(20, 14, 200, 20), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("资源仪表盘"));

    QFont hf = Theme::uiFont(9);
    p.setFont(hf);
    p.setPen(Theme::TextDim);
    p.drawText(QRectF(104, 16, 200, 16), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("· 实时刷新"));

    // 关闭按钮
    m_closeRect = QRect(width() - 38, 10, 26, 26);
    p.setPen(QPen(QColor(255, 255, 255, 60), 1.4, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(m_closeRect.center() + QPoint(-4, -4), m_closeRect.center() + QPoint(4, 4));
    p.drawLine(m_closeRect.center() + QPoint(4, -4), m_closeRect.center() + QPoint(-4, 4));

    // 左：四个环
    const double ramPct = m_s.ramTotalMB > 0 ? m_s.ramUsedMB / m_s.ramTotalMB * 100.0 : 0;
    const double vramPct = m_s.vramTotalMB > 0 ? m_s.vramUsedMB / m_s.vramTotalMB * 100.0 : 0;

    drawRing(&p, QPointF(84, 116), 34, m_s.cpuPct, QStringLiteral("CPU"),
             QStringLiteral("本进程 %1MB").arg(int(m_s.procMemMB)), Theme::Accent2);
    drawRing(&p, QPointF(196, 116), 34, m_s.gpuPct, QStringLiteral("GPU"),
             m_s.gpuValid ? QStringLiteral("%1°C · %2W").arg(int(m_s.gpuTemp)).arg(int(m_s.gpuPower))
                          : QStringLiteral("无数据"),
             m_s.gpuPct > 85 ? Theme::Warn : Theme::Accent);
    drawRing(&p, QPointF(84, 218), 34, ramPct, QStringLiteral("内存"),
             QStringLiteral("%1/%2G").arg(m_s.ramUsedMB / 1024.0, 0, 'f', 1).arg(m_s.ramTotalMB / 1024.0, 0, 'f', 1),
             ramPct > 85 ? Theme::Warn : Theme::Accent2);
    drawRing(&p, QPointF(196, 218), 34, vramPct, QStringLiteral("显存"),
             m_s.gpuValid ? QStringLiteral("%1/%2G").arg(m_s.vramUsedMB / 1024.0, 0, 'f', 1).arg(m_s.vramTotalMB / 1024.0, 0, 'f', 1)
                          : QStringLiteral("--"),
             vramPct > 90 ? Theme::Bad : Theme::Accent);

    // 右：状态
    p.setPen(QPen(QColor(255, 255, 255, 18), 1));
    p.drawLine(QPointF(258, 52), QPointF(258, 286));

    QFont big = Theme::uiFont(24, true);
    p.setFont(big);
    p.setPen(Theme::Accent);
    p.drawText(QRectF(272, 52, 100, 30), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("%1").arg(m_s.tokPerSec, 0, 'f', 1));
    QFont unit = Theme::uiFont(9);
    p.setFont(unit);
    p.setPen(Theme::TextDim);
    p.drawText(QRectF(348, 60, 70, 18), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("tok/s"));

    drawStatusRow(&p, 94, QStringLiteral("LLM"), m_s.llmState,
                  QStringLiteral("首字 %1ms").arg(m_s.llmLatencyMs), stateColor(m_s.llmState));
    drawStatusRow(&p, 134, QStringLiteral("ASR"), m_s.asrState,
                  QStringLiteral("识别 %1ms").arg(m_s.asrMs), stateColor(m_s.asrState));
    drawStatusRow(&p, 174, QStringLiteral("TTS"), m_s.ttsState,
                  QStringLiteral("首包 %1ms · RTF %2").arg(m_s.ttsFirstMs).arg(m_s.ttsRtf, 0, 'f', 2),
                  stateColor(m_s.ttsState));

    // tok/s 波形
    const QRectF histRect(272, 214, 140, 52);
    p.setPen(QPen(QColor(255, 255, 255, 14), 1));
    p.setBrush(QColor(255, 255, 255, 8));
    p.drawRoundedRect(histRect, 8, 8);
    if (m_hist.size() > 1) {
        double mx = 1.0;
        for (double v : m_hist)
            mx = std::max(mx, v);
        QPainterPath line;
        for (int i = 0; i < m_hist.size(); ++i) {
            const qreal x = histRect.left()
                + histRect.width() * i / qreal(std::max(1, int(m_hist.size()) - 1));
            const qreal y = histRect.bottom() - 4 - (histRect.height() - 8) * (m_hist[i] / mx);
            if (i == 0)
                line.moveTo(x, y);
            else
                line.lineTo(x, y);
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(232, 158, 176, 200), 1.4));
        p.drawPath(line);
    }

    // 底部
    p.setPen(QColor(120, 124, 136));
    p.setFont(Theme::uiFont(9));
    p.drawText(QRectF(20, height() - 30, width() - 40, 16), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("轮次 %1  ·  后端 %2  ·  立绘占位 (Live2D 待接入)")
                   .arg(m_s.turns)
                   .arg(m_s.backend));
}

void Dashboard::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton) {
        if (m_closeRect.contains(e->position().toPoint())) {
            hide();
            emit closeRequested();
            return;
        }
        m_dragging = true;
        m_dragOffset = e->globalPosition().toPoint() - pos();
    }
}

void Dashboard::mouseMoveEvent(QMouseEvent* e)
{
    if (m_dragging)
        move(e->globalPosition().toPoint() - m_dragOffset);
}

void Dashboard::mouseReleaseEvent(QMouseEvent*)
{
    m_dragging = false;
}
