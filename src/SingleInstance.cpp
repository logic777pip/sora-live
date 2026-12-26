#include "SingleInstance.h"

#include <QLocalServer>
#include <QLocalSocket>
#include <QTimer>

namespace {
QLocalServer* g_server = nullptr;
std::function<void()> g_cb;
} // namespace

bool SingleInstance::claim(const QString& key)
{
    // 先试着连一下：连上了说明主实例已经在监听
    {
        QLocalSocket probe;
        probe.connectToServer(key);
        if (probe.waitForConnected(400)) {
            probe.write("raise");
            probe.flush();
            probe.waitForBytesWritten(300);
            probe.disconnectFromServer();
            return false;
        }
    }

    // 连不上：可能是上次崩溃留下的僵尸管道，先清掉再监听
    QLocalServer::removeServer(key);
    g_server = new QLocalServer();
    g_server->setSocketOptions(QLocalServer::UserAccessOption);
    if (!g_server->listen(key)) {
        // 极少数情况下 listen 失败但确实没人在跑（权限/管道名被占），
        // 这时放行比直接退出更合理——宁可多开一个，也不要打不开。
        delete g_server;
        g_server = nullptr;
        return true;
    }

    QObject::connect(g_server, &QLocalServer::newConnection, g_server, []() {
        while (QLocalSocket* s = g_server->nextPendingConnection()) {
            QObject::connect(s, &QLocalSocket::disconnected, s, &QLocalSocket::deleteLater);
            // 不给客户端回包，读完就断，避免它等待
            s->waitForReadyRead(200);
            s->readAll();
            s->disconnectFromServer();
            if (g_cb)
                QTimer::singleShot(0, g_server, [cb = g_cb]() { cb(); });
        }
    });

    return true;
}

void SingleInstance::onActivate(std::function<void()> cb)
{
    g_cb = std::move(cb);
}
