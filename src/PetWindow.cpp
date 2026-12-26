#include "PetWindow.h"

#include "Live2DView.h"

#include <QCursor>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QScreen>
#include <QTimer>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
constexpr int kMinHeight = 220;
constexpr int kMaxHeight = 1000;
}

PetWindow::PetWindow(QWidget* parent) : QWidget(parent)
{
    setWindowFlags(Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint);
    if (!qEnvironmentVariableIsSet("SORALIVE_OPAQUE_BG"))
        setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setWindowTitle(QStringLiteral("SoraLive"));
    setCursor(Qt::OpenHandCursor);
    setMouseTracking(true);
    setToolTip(QStringLiteral("左键拖拽 · 单击摸摸 · 双击说话 · 右键菜单 · 滚轮缩放"));

    // Live2D 的 GPU 后端。设 SORALIVE_NO_GL=1 可强制走 CPU 光栅（排查驱动问题时用）
    m_glWanted = qEnvironmentVariableIsEmpty("SORALIVE_NO_GL");
    if (m_glWanted) {
        m_gl = new Live2DView(this);
        m_gl->hide();
    }

    m_animTimer = new QTimer(this);
    m_animTimer->setTimerType(Qt::PreciseTimer);
    m_animTimer->setInterval(33);  // ~30fps
    connect(m_animTimer, &QTimer::timeout, this, &PetWindow::onAnimTick);
}

PetWindow::~PetWindow() = default;

bool PetWindow::usingGL() const
{
    return m_gl && m_gl->isVisible() && m_gl->isReady();
}

QImage PetWindow::grabPet()
{
    if (usingGL() && m_gl)
        return m_gl->grabFrame();
    return grab().toImage();
}

void PetWindow::syncGLGeometry()
{
    if (m_gl)
        m_gl->setGeometry(rect());
}

void PetWindow::resizeEvent(QResizeEvent* e)
{
    QWidget::resizeEvent(e);
    syncGLGeometry();
}

void PetWindow::startAnimation()
{
    m_frameClock.start();
    if (m_animTimer && !m_animTimer->isActive())
        m_animTimer->start();
}

void PetWindow::onAnimTick()
{
    if (!m_renderer.isLive2D())
        return;
    double dt = m_frameClock.isValid() ? m_frameClock.restart() / 1000.0 : 0.033;
    dt = std::clamp(dt, 0.0, 0.1);

    // 视线跟随鼠标：以窗口中心为原点，半宽/半高内映射到 -1..1
    const QPoint center = mapToGlobal(rect().center());
    const QPoint cur = QCursor::pos();
    const double hw = std::max(1.0, width() * 0.75);
    const double hh = std::max(1.0, height() * 0.75);
    double tx = std::clamp((cur.x() - center.x()) / hw, -1.0, 1.0);
    double ty = std::clamp((cur.y() - center.y()) / hh, -1.0, 1.0);
    // 一阶低通，避免视线瞬移
    const double k = std::min(1.0, dt * 6.0);
    m_gazeX += (tx - m_gazeX) * k;
    m_gazeY += (ty - m_gazeY) * k;
    m_renderer.setGaze(QPointF(m_gazeX, m_gazeY));

    m_renderer.tick(dt);
    // 交互动作播完自动回到待机循环
    if (!m_renderer.isPlayingMotion())
        m_renderer.playMotion(QStringLiteral("idle"), true);

    if (usingGL())
        m_gl->update();   // GL 自己在子控件里画，父窗口不用重绘
    else
        update();
}

bool PetWindow::setAvatar(const QString& path, int petHeight)
{
    if (!m_renderer.load(path))
        return false;
    m_petHeight = std::clamp(petHeight, kMinHeight, kMaxHeight);
    const QImage img = m_renderer.scaledFor(m_petHeight);
    const QPoint center = geometry().center();
    resize(img.size());
    if (!center.isNull())
        move(center - QPoint(width() / 2, height() / 2));
    rebuildMask();
    update();
    if (m_renderer.isLive2D()) {
        m_renderer.playMotion(QStringLiteral("idle"), true);
        startAnimation();
        if (m_gl) {
            m_gl->setModel(m_renderer.live2DModel());
            syncGLGeometry();
            m_gl->show();
            m_gl->raise();
            // 驱动不支持 / 着色器编译失败时自动退回 CPU 光栅
            QTimer::singleShot(700, this, [this]() {
                if (m_gl && m_gl->isVisible() && !m_gl->isReady()) {
                    qWarning("Live2D GL: 初始化失败，回退 CPU 光栅");
                    m_gl->hide();
                    rebuildMask();
                    update();
                } else if (usingGL()) {
                    rebuildMask();   // GL 生效：撤掉窗口遮罩，改用命中区穿透
                }
            });
        }
    } else if (m_gl) {
        m_gl->hide();
        m_gl->setModel(nullptr);
    }
    return true;
}

void PetWindow::setPetHeight(int h)
{
    const int nh = std::clamp(h, kMinHeight, kMaxHeight);
    if (nh == m_petHeight)
        return;
    m_petHeight = nh;
    const QImage img = m_renderer.scaledFor(m_petHeight);
    if (img.isNull())
        return;
    const QPoint oldCenter = geometry().center();
    resize(img.size());
    move(oldCenter - QPoint(width() / 2, height() / 2));
    scheduleMaskRebuild();
    clampToScreen();
    update();
    emit scaleChanged(m_petHeight);
}

void PetWindow::setClickThroughTransparent(bool on)
{
    m_clickThrough = on;
    rebuildMask();
}

void PetWindow::setWindowOpacityValue(double v)
{
    setWindowOpacity(std::clamp(v, 0.2, 1.0));
}

void PetWindow::rebuildMask()
{
    if (!m_renderer.isLoaded() || size().isEmpty())
        return;
    if (!m_clickThrough) {
        clearMask();
        m_hitRegion = QRegion(rect());
        return;
    }
    if (usingGL()) {
        // GPU 后端下不能用 setMask：窗口带 region 时每帧 flush 都要按区域合成
        // layered window，实测把 30fps 拖到 6.7fps。改为保留矩形窗口（逐像素 alpha
        // 本来就能让空白处视觉透明），点击穿透靠 WM_NCHITTEST 返回 HTTRANSPARENT。
        clearMask();
        updateHitRegion();
        return;
    }
    const QRegion r = m_renderer.alphaMask(size());
    setMask(r);
    m_hitRegion = r;
}

void PetWindow::scheduleMaskRebuild()
{
    // 遮罩 / 命中区都要 CPU 渲染一帧再算 QRegion，滚轮连续缩放时别每格都算
    if (!m_maskTimer) {
        m_maskTimer = new QTimer(this);
        m_maskTimer->setSingleShot(true);
        m_maskTimer->setInterval(260);
        connect(m_maskTimer, &QTimer::timeout, this, &PetWindow::rebuildMask);
    }
    m_maskTimer->start();
}

void PetWindow::updateHitRegion()
{
    if (!m_renderer.isLoaded() || size().isEmpty()) {
        m_hitRegion = QRegion();
        return;
    }
    m_hitRegion = m_renderer.alphaMask(size());
}

bool PetWindow::nativeEvent(const QByteArray& eventType, void* message, qintptr* result)
{
#ifdef Q_OS_WIN
    if (m_clickThrough && usingGL() && !m_hitRegion.isEmpty()
        && (eventType == QByteArrayLiteral("windows_generic_MSG")
            || eventType == QByteArrayLiteral("windows_dispatcher_MSG"))) {
        MSG* msg = static_cast<MSG*>(message);
        if (msg->message == WM_NCHITTEST) {
            const int px = int(static_cast<short>(LOWORD(msg->lParam)));
            const int py = int(static_cast<short>(HIWORD(msg->lParam)));
            RECT wr{};
            GetWindowRect(reinterpret_cast<HWND>(winId()), &wr);
            const qreal dpr = devicePixelRatioF();
            const QPoint lp(int(std::lround((px - wr.left) / dpr)),
                            int(std::lround((py - wr.top) / dpr)));
            if (!m_hitRegion.contains(lp)) {
                if (qEnvironmentVariableIsSet("SORALIVE_HIT_TRACE")) {
                    static int n = 0;
                    if (n++ % 40 == 0) {
                        const QRect br = m_hitRegion.boundingRect();
                        qInfo("[HIT] lp=(%d,%d) scr=(%d,%d) wr=(%ld,%ld) dpr=%.2f "
                              "regionBounds=(%d,%d %dx%d) contains=0",
                              lp.x(), lp.y(), px, py, (long)wr.left, (long)wr.top, dpr, br.x(),
                              br.y(), br.width(), br.height());
                    }
                }
                *result = HTTRANSPARENT;   // 交给下层窗口，等同遮罩的点击穿透
                return true;
            }
        }
    }
#endif
    return QWidget::nativeEvent(eventType, message, result);
}

void PetWindow::clampToScreen()
{
    QScreen* scr = QGuiApplication::screenAt(geometry().center());
    if (!scr)
        scr = QGuiApplication::primaryScreen();
    if (!scr)
        return;
    const QRect a = scr->availableGeometry();
    int x = std::clamp(pos().x(), a.left() - width() / 3, a.right() - width() * 2 / 3);
    int y = std::clamp(pos().y(), a.top() - 40, a.bottom() - height() / 3);
    if (QPoint(x, y) != pos())
        move(x, y);
}

void PetWindow::paintEvent(QPaintEvent*)
{
    if (usingGL()) {
        // 模型由 Live2DView 合成到窗口，这里只把 backing store 清成透明，
        // 否则切过静态立绘时会留下残影
        QPainter p(this);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(rect(), Qt::transparent);
        return;
    }
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    m_renderer.paint(&p, rect(), 1.0);
}

void PetWindow::mousePressEvent(QMouseEvent* e)
{
    if (e->button() == Qt::RightButton) {
        emit rightClicked(e->globalPosition().toPoint());
        e->accept();
        return;
    }
    if (e->button() == Qt::LeftButton) {
        m_dragging = true;
        m_dragMoved = false;
        m_pressGlobal = e->globalPosition().toPoint();
        m_dragOffset = m_pressGlobal - pos();
        setCursor(Qt::ClosedHandCursor);
        e->accept();
    }
}

void PetWindow::mouseMoveEvent(QMouseEvent* e)
{
    if (!m_dragging)
        return;
    const QPoint g = e->globalPosition().toPoint();
    if (!m_dragMoved && (g - m_pressGlobal).manhattanLength() > 4)
        m_dragMoved = true;
    if (m_dragMoved)
        move(g - m_dragOffset);
}

void PetWindow::mouseReleaseEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    if (!m_dragging)
        return; // 弹出菜单等场景可能带来游离的 release，不当作点击
    const bool moved = m_dragMoved;
    m_dragging = false;
    m_dragMoved = false;
    setCursor(Qt::OpenHandCursor);
    if (moved) {
        clampToScreen();
        emit movedByUser(pos());
    } else {
        const QPoint local = mapFromGlobal(m_pressGlobal);
        const QString area = m_renderer.hitAreaAt(local, size());
        if (!area.isEmpty())
            emit tapped(area);
        emit clicked();
    }
}

void PetWindow::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (e->button() == Qt::LeftButton) {
        m_dragging = false;
        emit doubleClicked();
    }
}

void PetWindow::wheelEvent(QWheelEvent* e)
{
    // 每格 4% 高度，滚起来更细；有界面滑杆负责精确设定
    const int step = std::max(8, m_petHeight / 25);
    setPetHeight(m_petHeight + (e->angleDelta().y() > 0 ? step : -step));
    e->accept();
}

void PetWindow::enterEvent(QEnterEvent*)
{
    setCursor(Qt::OpenHandCursor);
}

void PetWindow::leaveEvent(QEvent*)
{
    if (!m_dragging)
        setCursor(Qt::ArrowCursor);
}
