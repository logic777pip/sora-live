#pragma once

#include <QImage>
#include <QPointF>
#include <QRegion>
#include <QSize>
#include <QString>

#include <memory>

class QPainter;
class Live2DModel;

// 立绘渲染器：既支持静态图片，也支持 Cubism 2.1 的 .moc 模型
// （直接加载 Live2DViewerEX 风格的 model3.json）。
// 上层窗口 / 遮罩 / 气泡 / 菜单接口保持不变。
class PetRenderer {
public:
    PetRenderer();
    ~PetRenderer();

    bool load(const QString& path);
    bool isLoaded() const;
    bool isLive2D() const;

    QSize naturalSize() const;
    QString sourcePath() const { return m_path; }
    Live2DModel* live2DModel() const { return m_l2d.get(); }

    QImage scaledFor(int height) const;

    // area 为窗口矩形。Live2D 模式下会先按当前动画状态重绘一帧再贴图。
    void paint(QPainter* p, const QRect& area, double opacity = 1.0);

    QRegion alphaMask(const QSize& target) const;

    // ---- Live2D 控制 ----
    void tick(double dt);                 // 推进动画
    void setGaze(const QPointF& norm);    // -1..1
    void setMouthOpen(double v);          // 0..1
    bool playMotion(const QString& group, bool loop = false);
    bool isPlayingMotion() const;
    QString hitAreaAt(const QPoint& widgetPos, const QSize& widgetSize) const;  // head / body / skirt

private:
    const QImage& cached(const QSize& target) const;
    void renderLive2DFrame(const QSize& target) const;

    QImage m_img;
    QString m_path;
    mutable QImage m_cache;
    mutable QSize m_cacheSize;

    std::unique_ptr<Live2DModel> m_l2d;
    mutable QImage m_l2dFrame;  // 最近一帧（同时供 alphaMask 使用）
    mutable QSize m_l2dFrameSize;
    double m_lastNowSec = 0.0;
};
