#pragma once

#include "Live2DModel.h"

#include <QElapsedTimer>
#include <QOpenGLBuffer>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QOpenGLWidget>
#include <QSize>
#include <QString>
#include <QVector>

// Live2D 的 GPU 渲染后端。
//
// 顶点变形仍在 CPU 上算（Cubism 2.1 的 deformer 链无法搬到 GPU，模型只要求
// 参数 → 顶点，逻辑耦合在 Moc 里），但绘制从「每个三角形一次 setClipPath +
// drawImage」变成「每帧一次 VBO 上传 + 按 drawable 分批 glDrawElements」，
// 三角形数再多也不会有 CPU 光栅的开销。
//
// 顶层窗口仍是 WA_TranslucentBackground 的普通 QWidget（气泡 / 菜单 / 仪表盘
// 都是独立顶层窗口，不受影响），本控件只负责把模型画成带 alpha 的画面。
class Live2DView : public QOpenGLWidget, protected QOpenGLFunctions {
    Q_OBJECT
public:
    explicit Live2DView(QWidget* parent = nullptr);
    ~Live2DView() override;

    // 不接管所有权；传 nullptr 表示卸载
    void setModel(Live2DModel* model);
    bool isReady() const { return m_ready; }
    QString lastError() const { return m_error; }

    double fps() const { return m_fps; }
    double buildMs() const { return m_buildMs; }  // 每帧数据构建耗时

    // 预览截图用：取当前一帧（含 alpha）
    QImage grabFrame();

protected:
    void initializeGL() override;
    void paintGL() override;

private:
    void uploadTextures();

    Live2DModel* m_model = nullptr;
    bool m_ready = false;
    QString m_error;

    QOpenGLShaderProgram m_prog;
    QOpenGLBuffer m_vbo;
    QOpenGLBuffer m_ibo;
    QOpenGLVertexArrayObject m_vao;
    QVector<unsigned int> m_tex;

    QVector<float> m_verts;
    QVector<quint32> m_indices;
    QVector<Live2DModel::DrawRange> m_ranges;

    double m_fps = 0.0;
    double m_buildMs = 0.0;
    double m_gpuMs = 0.0;
    int m_frames = 0;
    QElapsedTimer m_fpsClock;
};
