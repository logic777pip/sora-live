#pragma once

#include "Metrics.h"

#include <QVector>
#include <QWidget>

class Dashboard : public QWidget {
    Q_OBJECT
public:
    explicit Dashboard(QWidget* parent = nullptr);

    void setSnapshot(const MetricsSnapshot& s);
    void showNear(const QRect& petRect);

signals:
    void closeRequested();

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;

private:
    void drawRing(QPainter* p, const QPointF& c, qreal r, double pct, const QString& label,
                  const QString& sub, const QColor& color);
    void drawStatusRow(QPainter* p, int y, const QString& name, const QString& state,
                       const QString& detail, const QColor& dot);

    MetricsSnapshot m_s;
    QVector<double> m_hist;
    QRect m_closeRect;
    bool m_dragging = false;
    QPoint m_dragOffset;
};
