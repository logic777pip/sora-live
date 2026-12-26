#include "CrashGuard.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QTextStream>

#include <cstdlib>
#include <exception>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dbghelp.h>
#endif

namespace {
QString g_path;

void writeRaw(const QString& text)
{
    if (g_path.isEmpty())
        return;
    QDir().mkpath(QFileInfo(g_path).absolutePath());
    QFile f(g_path);
    if (!f.open(QIODevice::Append | QIODevice::Text))
        return;
    const QByteArray bytes = text.toUtf8();
    f.write(bytes);
    f.flush();
}

QString stamp()
{
    return QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
}

#ifdef Q_OS_WIN
QString moduleOf(void* addr)
{
    HMODULE mod = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(addr), &mod)
        && mod) {
        wchar_t buf[MAX_PATH] = {0};
        if (GetModuleFileNameW(mod, buf, MAX_PATH))
            return QString::fromWCharArray(buf);
    }
    return QStringLiteral("?");
}

void writeStackTrace(CONTEXT* ctx)
{
    const HANDLE proc = GetCurrentProcess();
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
    SymInitialize(proc, nullptr, TRUE);

    STACKFRAME64 frame{};
    frame.AddrPC.Offset = ctx->Rip;
    frame.AddrPC.Mode = AddrModeFlat;
    frame.AddrFrame.Offset = ctx->Rbp;
    frame.AddrFrame.Mode = AddrModeFlat;
    frame.AddrStack.Offset = ctx->Rsp;
    frame.AddrStack.Mode = AddrModeFlat;

    for (int i = 0; i < 40; ++i) {
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, proc, GetCurrentThread(), &frame, ctx, nullptr,
                         SymFunctionTableAccess64, SymGetModuleBase64, nullptr))
            break;
        if (!frame.AddrPC.Offset)
            break;

        QString line = QStringLiteral("    #%1 %2  (%3)")
                           .arg(i, 2)
                           .arg(QStringLiteral("0x%1").arg(frame.AddrPC.Offset, 16, 16, QChar('0')))
                           .arg(moduleOf(reinterpret_cast<void*>(frame.AddrPC.Offset)));

        alignas(SYMBOL_INFO) char symBuf[sizeof(SYMBOL_INFO) + 512] = {0};
        auto* sym = reinterpret_cast<SYMBOL_INFO*>(symBuf);
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 511;
        DWORD64 disp = 0;
        if (SymFromAddr(proc, frame.AddrPC.Offset, &disp, sym))
            line += QStringLiteral(" %1+0x%2").arg(QString::fromLatin1(sym->Name)).arg(disp, 0, 16);

        IMAGEHLP_LINE64 li{};
        li.SizeOfStruct = sizeof(li);
        DWORD ldisp = 0;
        if (SymGetLineFromAddr64(proc, frame.AddrPC.Offset, &ldisp, &li)) {
            line += QStringLiteral("  %1:%2")
                        .arg(QString::fromLocal8Bit(li.FileName))
                        .arg(li.LineNumber);
        }
        writeRaw(line + QLatin1Char('\n'));
    }
    SymCleanup(proc);
}

LONG WINAPI onFatal(EXCEPTION_POINTERS* info)
{
    const DWORD code = info && info->ExceptionRecord ? info->ExceptionRecord->ExceptionCode : 0;
    void* addr = info && info->ExceptionRecord ? info->ExceptionRecord->ExceptionAddress : nullptr;
    writeRaw(QStringLiteral("\n[%1] ==== 致命异常 ====\n").arg(stamp()));
    writeRaw(QStringLiteral("  异常码 0x%1   地址 0x%2  模块 %3\n")
                 .arg(code, 8, 16, QChar('0'))
                 .arg(reinterpret_cast<quintptr>(addr), 16, 16, QChar('0'))
                 .arg(moduleOf(addr)));
    if (info && info->ContextRecord) {
        writeRaw(QStringLiteral("  调用栈：\n"));
        writeStackTrace(info->ContextRecord);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

void onTerminate()
{
    writeRaw(QStringLiteral("\n[%1] ==== std::terminate ====\n").arg(stamp()));
    if (auto e = std::current_exception()) {
        try {
            std::rethrow_exception(e);
        } catch (const std::exception& ex) {
            writeRaw(QStringLiteral("  what(): %1\n").arg(QString::fromUtf8(ex.what())));
        } catch (...) {
            writeRaw(QStringLiteral("  未知异常类型\n"));
        }
    }
    std::abort();
}
} // namespace

namespace CrashGuard {

QString logPath()
{
    return g_path;
}

void install(const QString& appDir)
{
    g_path = QDir(appDir).absoluteFilePath(QStringLiteral("logs/crash.log"));
#ifdef Q_OS_WIN
    SetUnhandledExceptionFilter(onFatal);
#endif
    std::set_terminate(onTerminate);
    writeRaw(QStringLiteral("[%1] ---- 进程启动 pid=%2 ----\n")
                 .arg(stamp())
                 .arg(QCoreApplication::applicationPid()));
}

} // namespace CrashGuard
