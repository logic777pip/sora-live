#include "Live2DView.h"

#include <QDebug>
#include <QImage>
#include <QSurfaceFormat>
#include <QVector2D>

#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif

namespace {

// canvas 坐标（y 向下）→ NDC；uScale/uOffset 由 canvas 尺寸算出
const char* kVertexShader = R"(#version 150
in vec2 aPos;
in vec2 aUv;
uniform vec2 uScale;
uniform vec2 uOffset;
out vec2 vUv;
void main()
{
    gl_Position = vec4(aPos * uScale + uOffset, 0.0, 1.0);
    vUv = aUv;
}
)";

// 纹理是预乘 alpha：乘 uOpacity 之后仍是预乘，可直接用 GL_ONE / ONE_MINUS_SRC_ALPHA
// QImage 第 0 行先上传（对应 t=0，即图片顶部），而 Cubism 的 uv.v 向上 → 采样时翻转
const char* kFragmentShader = R"(#version 150
in vec2 vUv;
uniform sampler2D uTex;
uniform float uOpacity;
out vec4 fragColor;
void main()
{
    vec4 c = texture(uTex, vec2(vUv.x, 1.0 - vUv.y));
    fragColor = c * uOpacity;
}
)";

}  // namespace

Live2DView::Live2DView(QWidget* parent)
    : QOpenGLWidget(parent), m_vbo(QOpenGLBuffer::VertexBuffer), m_ibo(QOpenGLBuffer::IndexBuffer)
{
    QSurfaceFormat fmt = format();
    fmt.setAlphaBufferSize(8);
    fmt.setDepthBufferSize(0);
    fmt.setStencilBufferSize(8);  // 给将来的 clipping mask 留
    fmt.setSamples(0);
    fmt.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    setFormat(fmt);

    // 鼠标 / 右键 / 滚轮都交给 PetWindow，本控件只负责画
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setUpdateBehavior(QOpenGLWidget::NoPartialUpdate);
    m_fpsClock.start();
}

Live2DView::~Live2DView()
{
    if (!context())
        return;
    makeCurrent();
    for (unsigned int t : m_tex) {
        if (t)
            glDeleteTextures(1, &t);
    }
    m_tex.clear();
    m_vbo.destroy();
    m_ibo.destroy();
    m_vao.destroy();
    doneCurrent();
}

void Live2DView::initializeGL()
{
    initializeOpenGLFunctions();

    m_ready = m_prog.addShaderFromSourceCode(QOpenGLShader::Vertex, kVertexShader);
    if (m_ready)
        m_ready = m_prog.addShaderFromSourceCode(QOpenGLShader::Fragment, kFragmentShader);
    if (m_ready) {
        m_prog.bindAttributeLocation("aPos", 0);
        m_prog.bindAttributeLocation("aUv", 1);
        m_ready = m_prog.link();
    }
    if (!m_ready) {
        m_error = m_prog.log();
        qWarning("Live2D GL: 着色器编译失败 — %s", qPrintable(m_error));
        return;
    }

    m_vao.create();
    m_vbo.create();
    m_ibo.create();

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);

    qInfo("Live2D GL: %s | %s",
          qPrintable(QString::fromLatin1(reinterpret_cast<const char*>(glGetString(GL_VERSION)))),
          qPrintable(QString::fromLatin1(reinterpret_cast<const char*>(glGetString(GL_RENDERER)))));

    uploadTextures();
}

void Live2DView::uploadTextures()
{
    for (unsigned int t : m_tex) {
        if (t)
            glDeleteTextures(1, &t);
    }
    m_tex.clear();
    if (!m_model)
        return;

    const QVector<QImage>& imgs = m_model->textures();
    for (const QImage& src : imgs) {
        if (src.isNull()) {
            m_tex.append(0);
            continue;
        }
        QImage img = src;
        if (img.format() != QImage::Format_ARGB32_Premultiplied)
            img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);

        unsigned int id = 0;
        glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, int(img.bytesPerLine() / 4));
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, img.width(), img.height(), 0, GL_BGRA,
                     GL_UNSIGNED_BYTE, img.constBits());
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        m_tex.append(id);
    }
    qInfo("Live2D GL: 上传纹理 %d 张", int(m_tex.size()));
}

void Live2DView::setModel(Live2DModel* model)
{
    m_model = model;
    if (context()) {
        makeCurrent();
        uploadTextures();
        doneCurrent();
    }
    update();
}

void Live2DView::paintGL()
{
    QElapsedTimer pt;
    pt.start();
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!m_ready || !m_model || !m_model->isLoaded())
        return;

    QElapsedTimer t;
    t.start();
    m_model->buildDrawData(m_verts, m_indices, m_ranges);
    m_buildMs = double(t.nsecsElapsed()) / 1e6;

    const QSizeF cs = m_model->canvasSize();
    if (cs.isEmpty() || m_indices.isEmpty() || m_tex.isEmpty())
        return;

    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    m_prog.bind();
    m_prog.setUniformValue("uScale",
                           QVector2D(2.0f / float(cs.width()), -2.0f / float(cs.height())));
    m_prog.setUniformValue("uOffset", QVector2D(-1.0f, 1.0f));
    m_prog.setUniformValue("uTex", 0);

    m_vao.bind();
    m_vbo.bind();
    m_vbo.allocate(m_verts.constData(), int(m_verts.size() * sizeof(float)));
    m_ibo.bind();
    m_ibo.allocate(m_indices.constData(), int(m_indices.size() * sizeof(quint32)));

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                          reinterpret_cast<const void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                          reinterpret_cast<const void*>(2 * sizeof(float)));

    glActiveTexture(GL_TEXTURE0);
    for (const Live2DModel::DrawRange& r : m_ranges) {
        if (r.texture < 0 || r.texture >= m_tex.size() || m_tex.at(r.texture) == 0)
            continue;
        glBindTexture(GL_TEXTURE_2D, m_tex.at(r.texture));
        m_prog.setUniformValue("uOpacity", r.opacity);
        glDrawElements(GL_TRIANGLES, r.indexCount, GL_UNSIGNED_INT,
                       reinterpret_cast<const void*>(size_t(r.firstIndex) * sizeof(quint32)));
    }

    m_vao.release();
    m_prog.release();

    if (qEnvironmentVariableIsSet("SORALIVE_GL_TIMING")) {
        glFinish();
        m_gpuMs = double(pt.nsecsElapsed()) / 1e6;
    }

    ++m_frames;
    const qint64 ns = m_fpsClock.nsecsElapsed();
    if (ns > 500'000'000) {
        m_fps = m_frames * 1e9 / double(ns);
        m_frames = 0;
        m_fpsClock.restart();
        qInfo("[L2D-GL] fps=%.1f build=%.3fms gpu=%.2fms tris=%d", m_fps, m_buildMs, m_gpuMs,
              int(m_indices.size() / 3));
    }
}

QImage Live2DView::grabFrame()
{
    return grabFramebuffer();
}
