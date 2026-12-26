#include "AppLog.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QMutexLocker>

namespace {

QMutex g_mutex;
QString g_path;

const char* levelTag(QtMsgType t)
{
    switch (t) {
    case QtDebugMsg:
        return "DBG";
    case QtInfoMsg:
        return nullptr; // info 不加前缀，保持与业务日志同形
    case QtWarningMsg:
        return "WARN";
    case QtCriticalMsg:
        return "CRIT";
    case QtFatalMsg:
        return "FATAL";
    }
    return nullptr;
}

void handler(QtMsgType type, const QMessageLogContext&, const QString& msg)
{
    // debug 级别太吵，只在显式打开时记录
    static const bool wantDebug = qEnvironmentVariableIsSet("SORALIVE_DEBUG");
    if (type == QtDebugMsg && !wantDebug)
        return;
    if (type == QtFatalMsg && wantDebug)
        return; // 交给崩溃处理器

    const char* tag = levelTag(type);
    const QString line = QStringLiteral("[%1] %2%3\n")
                             .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz")),
                                  tag ? QString::fromLatin1(tag) + QStringLiteral(" ") : QString(), msg);

    QMutexLocker lock(&g_mutex);
    QFile f(g_path);
    if (f.open(QIODevice::Append | QIODevice::Text))
        f.write(line.toUtf8());
}

} // namespace

void AppLog::install(const QString& appDir)
{
    const QString dir = QDir(appDir).absoluteFilePath(QStringLiteral("logs"));
    QDir().mkpath(dir);

    {
        QMutexLocker lock(&g_mutex);
        g_path = QDir(dir).absoluteFilePath(QStringLiteral("sora-live.log"));
    }
    qInstallMessageHandler(handler);
}

QString AppLog::filePath()
{
    QMutexLocker lock(&g_mutex);
    return g_path;
}
