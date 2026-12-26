#pragma once

#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>

class QPainter;

// Cubism 2.1 运行时（纯 CPU 软件渲染）。
// 直接吃 Live2DViewerEX 的 model3.json 配置：该配置的 "model" 字段指向 .moc 本体，
// 纹理 / 动作 / 物理并列在同一个 JSON 里，所以「一个 JSON 目录即完整模型」，
// 不需要 moc3。也兼容 Cubism 2.1 原生 model.json。
class Live2DModel {
public:
    Live2DModel();
    ~Live2DModel();

    // configPath 可以是 *.model3.json / *.model.json，也可以直接给模型目录
    bool load(const QString& configPath);
    bool isLoaded() const;
    QString lastError() const;

    QSizeF canvasSize() const;
    QStringList motionGroups() const;

    // 每帧推进动画状态（呼吸 / 眨眼 / 视线 / 口型 / 动作）
    void update(double dt, double nowSec);

    // 视线：-1..1 归一化（左上为 -1,-1）
    void setGaze(const QPointF& norm);
    // 口型开合：0..1
    void setMouthOpen(double v);

    bool playMotion(const QString& group, bool loop = false);
    void stopMotion();
    bool isPlayingMotion() const;

    // area 为目标绘制矩形，模型按 canvas 等比铺满
    void paint(QPainter* p, const QRectF& area, double opacity = 1.0);

    // 模型坐标（canvas 域，y 向下）处的部件命中测试，返回 ViewerEX 的区域名
    // （head / body / skirt …），未命中返回空串
    QString hitTest(const QPointF& canvasPos);

    // ---- 给 OpenGL 后端的数据（每帧构建，供 VBO 上传）----
    struct DrawRange {
        int texture = -1;      // 纹理槽号
        float opacity = 0.0f;  // 0..1
        int firstIndex = 0;    // 以索引个数计
        int indexCount = 0;
    };
    // verts: 每顶点 4 个 float —— x, y（canvas 坐标，y 向下）, u, v（v 向上）
    // indices: 全局顶点号
    void buildDrawData(QVector<float>& verts, QVector<quint32>& indices,
                       QVector<DrawRange>& ranges) const;

    // 纹理（ARGB32 预乘）。索引与 DrawRange::texture 对应
    const QVector<QImage>& textures() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
