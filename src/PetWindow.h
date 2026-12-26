#pragma once

#include "PetRenderer.h"

#include <QElapsedTimer>
#include <QRegion>
#include <QPointF>
#include <QWidget>

class QTimer;
class Live2DView;

class PetWindow : public QWidget {
    Q_OBJECT
public:
    explicit PetWindow(QWidget* parent = nullptr);
    ~PetWindow() override;

    bool setAvatar(const QString& path, int petHeight);
    void setPetHeight(int h);
    int petHeight() const { return m_petHeight; }
    void setClickThroughTransparent(bool on);
    void setWindowOpacityValue(double v);

    QRect petRect() const { return geometry(); }

    // Live2D 模型（静态图片时为 nullptr）
    PetRenderer* renderer() { return &m_renderer; }

    // GPU 后端是否生效（false 表示走 CPU 光栅）
    bool usingGL() const;

    // 抓当前画面：GL 模式取 GL 帧缓冲，静态图 / CPU 模式走 backing store
    QImage grabPet();

signals:
    void clicked();
    void doubleClicked();
    void rightClicked(QPoint globalPos);
    void movedByUser(QPoint topLeft);
    void scaleChanged(int petHeight);
    void tapped(QString area);  // Live2D 命中区域：head / body / skirt …

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void enterEvent(QEnterEvent* e) override;
    void leaveEvent(QEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;

private:
    void rebuildMask();
    void scheduleMaskRebuild();
    void updateHitRegion();
    void clampToScreen();
    void startAnimation();
    void onAnimTick();
    void syncGLGeometry();

    PetRenderer m_renderer;
    Live2DView* m_gl = nullptr;
    bool m_glWanted = true;
    int m_petHeight = 480;
    bool m_clickThrough = true;
    bool m_dragging = false;
    bool m_dragMoved = false;
    QPoint m_pressGlobal;
    QPoint m_dragOffset;

    QTimer* m_animTimer = nullptr;
    QElapsedTimer m_frameClock;
    double m_gazeX = 0.0, m_gazeY = 0.0;

    // GPU 后端下不做窗口遮罩（会拖垮帧率），改用命中区 + WM_NCHITTEST 穿透
    QRegion m_hitRegion;
    QTimer* m_maskTimer = nullptr;
};
