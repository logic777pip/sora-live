#include "HotkeyManager.h"

#include <QCoreApplication>
#include <QDebug>
#include <QStringList>
#include <QWidget>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

HotkeyManager::HotkeyManager(QObject* parent) : QObject(parent)
{
    m_sink = new QWidget();
    m_sink->setWindowTitle(QStringLiteral("SoraLiveHotkeySink"));
    m_sink->setAttribute(Qt::WA_DontShowOnScreen);
    m_sink->resize(1, 1);
    m_sink->winId(); // 强制创建原生窗口
    QCoreApplication::instance()->installNativeEventFilter(this);
}

HotkeyManager::~HotkeyManager()
{
    QCoreApplication::instance()->removeNativeEventFilter(this);
    unbindAll();
    delete m_sink;
}

bool HotkeyManager::bind(int id, const QString& sequence)
{
#ifdef Q_OS_WIN
    if (sequence.trimmed().isEmpty())
        return false;

    UINT mods = 0;
    UINT vk = 0;
    const QStringList parts = sequence.split('+', Qt::SkipEmptyParts);
    for (const QString& raw : parts) {
        const QString p = raw.trimmed();
        const QString low = p.toLower();
        if (low == QStringLiteral("ctrl") || low == QStringLiteral("control"))
            mods |= MOD_CONTROL;
        else if (low == QStringLiteral("alt"))
            mods |= MOD_ALT;
        else if (low == QStringLiteral("shift"))
            mods |= MOD_SHIFT;
        else if (low == QStringLiteral("win") || low == QStringLiteral("meta"))
            mods |= MOD_WIN;
        else if (p.size() == 1) {
            const QChar c = p.toUpper().at(0);
            if (c.isLetterOrNumber())
                vk = static_cast<UINT>(c.unicode());
        } else if (low.startsWith(QStringLiteral("f")) && p.mid(1).toInt() >= 1 && p.mid(1).toInt() <= 24) {
            vk = VK_F1 + static_cast<UINT>(p.mid(1).toInt() - 1);
        } else if (low == QStringLiteral("space")) {
            vk = VK_SPACE;
        } else if (low == QStringLiteral("enter")) {
            vk = VK_RETURN;
        } else if (low == QStringLiteral("tab")) {
            vk = VK_TAB;
        } else if (low == QStringLiteral("esc") || low == QStringLiteral("escape")) {
            vk = VK_ESCAPE;
        }
    }
    if (vk == 0)
        return false;

    const quint32 native = m_nextNative++;
    if (!RegisterHotKey(reinterpret_cast<HWND>(m_sink->winId()), native, mods | MOD_NOREPEAT, vk)) {
        qWarning() << "[Hotkey] register failed:" << sequence;
        return false;
    }
    m_registered.insert(id, native);
    m_native.insert(native, id);
    return true;
#else
    Q_UNUSED(id)
    Q_UNUSED(sequence)
    return false;
#endif
}

void HotkeyManager::unbindAll()
{
#ifdef Q_OS_WIN
    for (auto it = m_registered.begin(); it != m_registered.end(); ++it)
        UnregisterHotKey(reinterpret_cast<HWND>(m_sink->winId()), it.value());
#endif
    m_registered.clear();
    m_native.clear();
}

bool HotkeyManager::nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result)
{
    Q_UNUSED(result)
#ifdef Q_OS_WIN
    if (eventType == "windows_generic_MSG" || eventType == "windows_dispatcher_MSG") {
        MSG* msg = static_cast<MSG*>(message);
        if (msg && msg->message == WM_HOTKEY) {
            const quint32 native = static_cast<quint32>(msg->wParam);
            if (m_native.contains(native)) {
                emit activated(m_native.value(native));
                return true;
            }
        }
    }
#else
    Q_UNUSED(eventType)
    Q_UNUSED(message)
#endif
    return false;
}
