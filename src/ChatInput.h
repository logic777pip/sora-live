#pragma once

#include <QWidget>

class QLineEdit;

// 打字对话输入框（贴在桌宠下方）
class ChatInput : public QWidget {
    Q_OBJECT
public:
    explicit ChatInput(QWidget* parent = nullptr);

    void popupNear(const QRect& petRect);
    void closeInput();
    void setBusy(bool busy);

signals:
    void submitted(const QString& text);

protected:
    void paintEvent(QPaintEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void hideEvent(QHideEvent* e) override;

private:
    QLineEdit* m_edit = nullptr;
    bool m_busy = false;
};
