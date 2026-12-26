#pragma once

#include <QAbstractNativeEventFilter>
#include <QObject>
#include <QHash>

class QWidget;

class HotkeyManager : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
public:
    explicit HotkeyManager(QObject* parent = nullptr);
    ~HotkeyManager() override;

    bool bind(int id, const QString& sequence);
    void unbindAll();

signals:
    void activated(int id);

protected:
    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override;

private:
    QWidget* m_sink = nullptr;
    QHash<int, quint32> m_registered; // id -> native id
    QHash<int, quint32> m_native;     // native id -> id
    quint32 m_nextNative = 0xA100;
};
