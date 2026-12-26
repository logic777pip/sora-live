#include "ChatInput.h"

#include "Theme.h"

#include <QGuiApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>
#include <QScreen>
#include <algorithm>

ChatInput::ChatInput(QWidget* parent) : QWidget(parent)
{
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setFixedSize(400, 62);
    setWindowTitle(QStringLiteral("SoraLiveInput"));

    m_edit = new QLineEdit(this);
    m_edit->setPlaceholderText(QStringLiteral("对穹说点什么…  Enter 发送 · Esc 关闭"));
    m_edit->setFrame(false);
    m_edit->setStyleSheet(QStringLiteral(
        "QLineEdit { background: transparent; border: none; color: #ECEFF4;"
        "  selection-background-color: #E89EB0; selection-color: #1a1216;"
        "  font-size: 14px; }"));
    m_edit->setGeometry(24, 18, 330, 26);
    QFont f = Theme::uiFont(14);
    m_edit->setFont(f);

    connect(m_edit, &QLineEdit::returnPressed, this, [this]() {
        const QString t = m_edit->text().trimmed();
        if (t.isEmpty())
            return;
        m_edit->clear();
        emit submitted(t);
    });
}

void ChatInput::setBusy(bool busy)
{
    m_busy = busy;
    m_edit->setEnabled(!busy);
    m_edit->setPlaceholderText(busy ? QStringLiteral("穹正在说话…")
                                    : QStringLiteral("对穹说点什么…  Enter 发送 · Esc 关闭"));
}

void ChatInput::popupNear(const QRect& petRect)
{
    QScreen* scr = QGuiApplication::screenAt(petRect.center());
    if (!scr)
        scr = QGuiApplication::primaryScreen();
    const QRect a = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    int x = petRect.center().x() - width() / 2;
    int y = petRect.bottom() - 10;
    if (y + height() > a.bottom() - 8)
        y = petRect.top() - height() + 10;
    x = std::clamp(x, a.left() + 8, a.right() - width() - 8);
    y = std::clamp(y, a.top() + 8, a.bottom() - height() - 8);
    move(x, y);

    m_edit->clear();
    setWindowOpacity(0.0);
    show();
    raise();
    activateWindow();
    m_edit->setFocus(Qt::MouseFocusReason);

    auto* anim = new QPropertyAnimation(this, "windowOpacity", this);
    anim->setDuration(140);
    anim->setStartValue(0.0);
    anim->setEndValue(1.0);
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

void ChatInput::closeInput()
{
    hide();
}

void ChatInput::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    QPainterPath path;
    path.addRoundedRect(QRectF(1, 1, width() - 2, height() - 2), 16, 16);

    QLinearGradient g(0, 0, 0, height());
    g.setColorAt(0.0, QColor(32, 33, 42, 246));
    g.setColorAt(1.0, QColor(21, 22, 29, 248));
    p.setPen(QPen(QColor(232, 158, 176, 70), 1));
    p.setBrush(g);
    p.drawPath(path);

    // 左侧竖条
    p.setPen(Qt::NoPen);
    p.setBrush(Theme::Accent);
    p.drawRoundedRect(QRectF(8, 16, 3, height() - 32), 1.5, 1.5);

    // 发送按钮
    const QRectF btn(width() - 44, height() / 2.0 - 14, 28, 28);
    p.setBrush(QColor(232, 158, 176, 210));
    p.setPen(Qt::NoPen);
    p.drawEllipse(btn);
    p.setPen(QPen(QColor(26, 18, 22), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawLine(QPointF(btn.center().x() - 4, btn.center().y()), QPointF(btn.center().x() + 4, btn.center().y()));
    p.drawLine(QPointF(btn.center().x() + 1, btn.center().y() - 3), QPointF(btn.center().x() + 4, btn.center().y()));
    p.drawLine(QPointF(btn.center().x() + 1, btn.center().y() + 3), QPointF(btn.center().x() + 4, btn.center().y()));
}

void ChatInput::keyPressEvent(QKeyEvent* e)
{
    if (e->key() == Qt::Key_Escape) {
        hide();
        return;
    }
    QWidget::keyPressEvent(e);
}

void ChatInput::hideEvent(QHideEvent* e)
{
    QWidget::hideEvent(e);
}
