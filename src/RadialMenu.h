#pragma once

#include <QWidget>

class QVariantAnimation;

// 右键环形菜单
class RadialMenu : public QWidget {
    Q_OBJECT
public:
    enum Action { Talk = 0, Type, Avatar, Dashboard, Mute, Settings, Quit };

    explicit RadialMenu(QWidget* parent = nullptr);

    // avoidRect：立绘占用的全局矩形。菜单会尽量挪到它旁边，不压在身上。
    void popupAt(const QPoint& globalPos, const QRect& avoidRect = QRect());
    void setRuntimeState(const QString& stateText, bool listening, bool muted);
    // 把菜单自身提到最前层。以 Qt::Popup 建的窗口不带 WS_EX_TOPMOST，
    // 桌宠一旦置顶就会把菜单压在下面（点不到），所以每次弹出和看门狗都要调一次。
    void raiseToTop();

signals:
    void triggered(int action);
    void closed();

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    struct Item {
        int action;
        QString label;
        QString hint;
    };
    QPointF itemCenter(int index, qreal radius) const;
    int hitTest(const QPointF& p) const;
    void drawGlyph(QPainter* p, int action, const QRectF& r, const QColor& color);
    QRect placeNear(const QPoint& base, const QRect& avoid, const QRect& avail) const;

    QVector<Item> m_items;
    int m_hover = -1;
    qreal m_anim = 0.0;
    QVariantAnimation* m_animObj = nullptr;
    QString m_stateText = QStringLiteral("待机");
    bool m_listening = false;
    bool m_muted = false;
    bool m_closing = false;
};
