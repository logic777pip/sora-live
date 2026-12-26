#include "PetRenderer.h"

#include "Live2DModel.h"

#include <QBitmap>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QRectF>
#include <algorithm>
#include <cmath>

PetRenderer::PetRenderer() = default;

PetRenderer::~PetRenderer() = default;

namespace {

bool looksLikeLive2D(const QString& path)
{
    const QFileInfo fi(path);
    if (fi.isDir())
        return true;
    const QString name = fi.fileName().toLower();
    return name.endsWith(".model3.json") || name.endsWith(".model.json") || name.endsWith(".json");
}

}  // namespace

bool PetRenderer::load(const QString& path)
{
    m_l2d.reset();
    m_img = QImage();
    m_path = path;
    m_cache = QImage();
    m_cacheSize = QSize();
    m_l2dFrame = QImage();
    m_l2dFrameSize = QSize();

    if (looksLikeLive2D(path)) {
        auto model = std::make_unique<Live2DModel>();
        if (!model->load(path)) {
            qWarning("Live2D load failed: %s (%s)", qPrintable(path),
                     qPrintable(model->lastError()));
            return false;
        }
        m_l2d = std::move(model);
        // 先渲染一帧，让窗口拿到真实尺寸 / 遮罩
        m_l2d->update(0.0, 0.0);
        return true;
    }

    QImageReader reader(path);
    reader.setAutoTransform(true);
    QImage img = reader.read();
    if (img.isNull())
        return false;
    if (img.format() != QImage::Format_ARGB32_Premultiplied)
        img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    m_img = img;
    return true;
}

bool PetRenderer::isLoaded() const
{
    return m_l2d != nullptr || !m_img.isNull();
}

bool PetRenderer::isLive2D() const { return m_l2d != nullptr; }

QSize PetRenderer::naturalSize() const
{
    if (m_l2d) {
        const QSizeF cs = m_l2d->canvasSize();
        return cs.toSize();
    }
    return m_img.size();
}

QImage PetRenderer::scaledFor(int height) const
{
    const QSize nat = naturalSize();
    if (nat.isEmpty())
        return QImage();
    const int h = std::max(32, height);
    const int w = std::max(32, int(std::lround(nat.width() * (double(h) / nat.height()))));
    if (m_l2d) {
        QImage probe(w, h, QImage::Format_ARGB32_Premultiplied);
        probe.fill(Qt::transparent);
        return probe;
    }
    return m_img.scaled(w, h, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

const QImage& PetRenderer::cached(const QSize& target) const
{
    if (m_cache.isNull() || m_cacheSize != target) {
        m_cache = m_img.scaled(target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        m_cacheSize = target;
    }
    return m_cache;
}

void PetRenderer::renderLive2DFrame(const QSize& target) const
{
    if (!m_l2d || target.isEmpty())
        return;
    if (m_l2dFrameSize != target || m_l2dFrame.isNull()) {
        m_l2dFrame = QImage(target, QImage::Format_ARGB32_Premultiplied);
        m_l2dFrameSize = target;
    }
    m_l2dFrame.fill(Qt::transparent);
    QPainter p(&m_l2dFrame);
    m_l2d->paint(&p, QRectF(QPointF(0, 0), QSizeF(target)), 1.0);
    p.end();
}

void PetRenderer::paint(QPainter* p, const QRect& area, double opacity)
{
    if (area.isEmpty() || !isLoaded())
        return;

    p->save();
    p->setOpacity(opacity);

    if (m_l2d) {
        const QSize target = area.size();
        renderLive2DFrame(target);
        if (!m_l2dFrame.isNull())
            p->drawImage(area, m_l2dFrame);
    } else {
        const QRectF target(area);
        const QImage& img = cached(target.size().toSize());
        if (!img.isNull())
            p->drawImage(target, img);
    }
    p->restore();
}

QRegion PetRenderer::alphaMask(const QSize& target) const
{
    if (target.isEmpty() || !isLoaded())
        return QRegion();

    const QImage* src = nullptr;
    if (m_l2d) {
        if (m_l2dFrame.isNull() || m_l2dFrameSize != target)
            renderLive2DFrame(target);
        src = &m_l2dFrame;
    } else {
        src = &cached(target);
    }
    if (!src || src->isNull())
        return QRegion();

    QImage alpha = src->createAlphaMask();
    if (alpha.isNull())
        return QRegion();
    return QRegion(QBitmap::fromImage(alpha));
}

void PetRenderer::tick(double dt)
{
    if (!m_l2d)
        return;
    m_lastNowSec += dt;
    m_l2d->update(dt, m_lastNowSec);
}

void PetRenderer::setGaze(const QPointF& norm)
{
    if (m_l2d)
        m_l2d->setGaze(norm);
}

void PetRenderer::setMouthOpen(double v)
{
    if (m_l2d)
        m_l2d->setMouthOpen(v);
}

bool PetRenderer::playMotion(const QString& group, bool loop)
{
    return m_l2d ? m_l2d->playMotion(group, loop) : false;
}

bool PetRenderer::isPlayingMotion() const
{
    return m_l2d ? m_l2d->isPlayingMotion() : false;
}

QString PetRenderer::hitAreaAt(const QPoint& widgetPos, const QSize& widgetSize) const
{
    if (!m_l2d || widgetSize.isEmpty())
        return QString();
    const QSizeF cs = m_l2d->canvasSize();
    if (cs.isEmpty())
        return QString();
    const QPointF canvas(widgetPos.x() * cs.width() / widgetSize.width(),
                         widgetPos.y() * cs.height() / widgetSize.height());
    return m_l2d->hitTest(canvas);
}
