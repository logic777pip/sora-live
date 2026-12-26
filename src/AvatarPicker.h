#pragma once

#include <QDialog>
#include <QString>

class QListWidget;

class AvatarPicker : public QDialog {
    Q_OBJECT
public:
    explicit AvatarPicker(const QString& dir, const QString& current, QWidget* parent = nullptr);

    QString selected() const { return m_selected; }

private:
    QListWidget* m_list = nullptr;
    QString m_selected;
};
