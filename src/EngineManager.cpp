#include "EngineManager.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcessEnvironment>
#include <QThread>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>
#include <QDebug>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
// 子进程日志超过 4 MB 就滚动一次，避免长期运行写爆磁盘
void rotateIfLarge(const QString& path, qint64 limit = 4 * 1024 * 1024)
{
    QFile f(path);
    if (!f.exists() || f.size() <= limit)
        return;
    const QString old = path + QStringLiteral(".1");
    QFile::remove(old);
    f.rename(old);
}
} // namespace

EngineManager::EngineManager(QObject* parent) : QObject(parent)
{
    m_health.setInterval(4000);
    connect(&m_health, &QTimer::timeout, this, &EngineManager::tickHealth);
    m_health.start();
}EngineManager::~EngineManager()
{
    stopAll();
}

QString EngineManager::resolve(const QString& p) const
{
    if (p.isEmpty())
        return p;
    QFileInfo fi(p);
    if (fi.isAbsolute())
        return QDir::toNativeSeparators(p);
    // 相对路径依次在 exe 目录、项目根、再上一层里找（兼容 bin/ 与 runtime/ 分离）
    const QStringList bases = {
        m_appDir,
        QDir(m_appDir).absoluteFilePath(QStringLiteral("..")),
        QDir(m_appDir).absoluteFilePath(QStringLiteral("../.."))
    };
    for (const QString& b : bases) {
        const QString cand = QDir(b).absoluteFilePath(p);
        if (QFileInfo::exists(cand))
            return QDir::toNativeSeparators(QDir::cleanPath(cand));
    }
    return QDir::toNativeSeparators(QDir(m_appDir).absoluteFilePath(p));
}

QString EngineManager::portOf(const QString& url)
{
    const QUrl u(url);
    if (u.port() > 0)
        return QString::number(u.port());
    return u.scheme() == QStringLiteral("https") ? QStringLiteral("443") : QStringLiteral("80");
}

void EngineManager::configure(const Config& cfg, const QString& appDir)
{
    m_cfg = cfg;
    m_appDir = appDir;
    setupLlama();
    setupAsr();
    setupTts();
    emit statusChanged();
}

void EngineManager::setupLlama()
{
    m_llm.id = QStringLiteral("LLM");
    m_llm.baseUrl = m_cfg.llm.baseUrl;
    m_llm.healthPath = QStringLiteral("/health");
    m_llm.wantRun = m_cfg.llm.autoStart && m_cfg.llm.backend == QStringLiteral("llamacpp");
    m_llm.exe = resolve(m_cfg.llm.serverExe.isEmpty() ? QStringLiteral("runtime/llama-server.exe") : m_cfg.llm.serverExe);
    m_llm.workDir = QFileInfo(m_llm.exe).absolutePath();
    m_llm.logFile = QDir(m_appDir).absoluteFilePath(QStringLiteral("logs/llama-server.log"));
    m_llm.args.clear();
    if (m_llm.wantRun && QFileInfo::exists(m_llm.exe) && QFileInfo::exists(resolve(m_cfg.llm.ggufPath))) {
        m_llm.args << QStringLiteral("-m") << resolve(m_cfg.llm.ggufPath) << QStringLiteral("--host")
                   << QStringLiteral("127.0.0.1") << QStringLiteral("--port") << portOf(m_cfg.llm.baseUrl)
                   << QStringLiteral("-c") << QString::number(m_cfg.llm.numCtx) << QStringLiteral("-ngl")
                   << QStringLiteral("99") << QStringLiteral("-np") << QStringLiteral("1");
        if (!m_cfg.llm.extraArgs.trimmed().isEmpty())
            m_llm.args << m_cfg.llm.extraArgs.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    }
}

void EngineManager::setupAsr()
{
    m_asr.id = QStringLiteral("ASR");
    m_asr.baseUrl = m_cfg.asr.baseUrl;
    m_asr.healthPath = QStringLiteral("/");
    m_asr.wantRun = m_cfg.asr.autoStart;
    m_asr.exe = resolve(m_cfg.asr.serverExe.isEmpty() ? QStringLiteral("runtime/whisper-server.exe")
                                                     : m_cfg.asr.serverExe);
    m_asr.workDir = QFileInfo(m_asr.exe).absolutePath();
    m_asr.logFile = QDir(m_appDir).absoluteFilePath(QStringLiteral("logs/whisper-server.log"));
    m_asr.args.clear();
    if (m_asr.wantRun && QFileInfo::exists(m_asr.exe) && QFileInfo::exists(resolve(m_cfg.asr.modelPath))) {
        m_asr.args << QStringLiteral("-m") << resolve(m_cfg.asr.modelPath) << QStringLiteral("--host")
                   << QStringLiteral("127.0.0.1") << QStringLiteral("--port") << portOf(m_cfg.asr.baseUrl)
                   << QStringLiteral("-t") << QString::number(qMax(2, QThread::idealThreadCount() / 2))
                   // 关键：没有它，服务端会把上一段的识别结果当作 context 喂进下一段。
                   // 桌面场景里 VAD 经常会送进 1 s 的噪声块，此时模型会"复读"上一句，
                   // 造成凭空冒出一句话（实测必现）。
                   << QStringLiteral("--no-context");
        if (!m_cfg.asr.extraArgs.trimmed().isEmpty())
            m_asr.args << m_cfg.asr.extraArgs.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
    }
}

void EngineManager::setupTts()
{
    m_tts.id = QStringLiteral("TTS");
    m_tts.baseUrl = m_cfg.tts.baseUrl;
    m_tts.healthPath = QStringLiteral("/docs");
    m_tts.wantRun = m_cfg.tts.enabled && m_cfg.tts.autoStart && m_cfg.tts.apiDir.size() > 0;
    m_tts.exe = resolve(m_cfg.tts.pythonExe);
    m_tts.workDir = m_cfg.tts.apiDir; // GPT-SoVITS 根目录（相对路径都在它下面）
    m_tts.logFile = QDir(m_appDir).absoluteFilePath(QStringLiteral("logs/tts-api.log"));
    m_tts.args.clear();
    if (!m_tts.wantRun)
        return;

    const bool gptSovits = m_cfg.tts.protocol.compare(QStringLiteral("gsv-lite"), Qt::CaseInsensitive) != 0;
    if (gptSovits) {
        // python -s api_v2.py -c <yaml> -a 127.0.0.1 -p <port>
        if (!QFileInfo::exists(m_tts.exe))
            return;
        if (!QFileInfo(m_cfg.tts.apiDir).isDir())
            return;
        const QString script = QDir(m_cfg.tts.apiDir).absoluteFilePath(
            m_cfg.tts.apiScript.isEmpty() ? QStringLiteral("api_v2.py") : m_cfg.tts.apiScript);
        if (!QFileInfo::exists(script))
            return;
        m_tts.args << QStringLiteral("-s") << script;
        QString yaml = resolve(m_cfg.tts.configYaml);
        // device=cpu 时用同名 _cpu 变体（cuda:0 → cpu）。TTS 在显存里常驻要占
        // 2.2 GB，8 GB 卡上会把 ollama 挤到显存分页：62 tok/s 直接掉到 4.7，
        // 而 TTS 挪到 CPU 只多花 1 秒左右。
        if (m_cfg.tts.device.compare(QStringLiteral("cpu"), Qt::CaseInsensitive) == 0) {
            const QFileInfo fi(yaml);
            const QString cpuYaml = fi.absolutePath() + QLatin1Char('/') + fi.completeBaseName()
                                    + QStringLiteral("_cpu.") + fi.suffix();
            if (QFileInfo::exists(cpuYaml))
                yaml = cpuYaml;
        }
        if (!yaml.isEmpty() && QFileInfo::exists(yaml))
            m_tts.args << QStringLiteral("-c") << yaml;
        m_tts.args << QStringLiteral("-a") << QStringLiteral("127.0.0.1") << QStringLiteral("-p")
                   << portOf(m_cfg.tts.baseUrl);
    } else {
        m_tts.args << QStringLiteral("personal_api.py");
    }
}

void EngineManager::setState(Engine& e, const QString& st, const QString& detail)
{
    if (e.state == st && e.detail == detail)
        return;
    e.state = st;
    e.detail = detail;
    emit statusChanged();
}

void EngineManager::startEngine(Engine& e)
{
    if (e.proc)
        return;
    if (e.args.isEmpty()) {
        if (e.wantRun)
            setState(e, QStringLiteral("未配置"), QStringLiteral("缺少可执行文件 / 模型 / 目录"));
        return;
    }
    const bool needFile = e.id != QStringLiteral("TTS");
    if (needFile && !QFileInfo::exists(e.exe)) {
        setState(e, QStringLiteral("未配置"), QStringLiteral("找不到 %1").arg(e.exe));
        return;
    }

    auto* p = new QProcess(this);
    p->setProgram(e.exe);
    p->setArguments(e.args);
    if (!e.workDir.isEmpty() && QFileInfo(e.workDir).isDir())
        p->setWorkingDirectory(e.workDir);
    p->setProcessChannelMode(QProcess::MergedChannels);
    if (e.id == QStringLiteral("TTS")) {
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("PYTHONUNBUFFERED"), QStringLiteral("1"));
        for (const QString& kv : m_cfg.tts.extraEnv.split(QChar(';'), Qt::SkipEmptyParts)) {
            const int idx = kv.indexOf('=');
            if (idx > 0)
                env.insert(kv.left(idx).trimmed(), kv.mid(idx + 1).trimmed());
        }
        p->setProcessEnvironment(env);
    }

    if (!e.logFile.isEmpty()) {
        // 输出落文件，不走管道：SoraLive 一旦退出/崩溃，子进程变孤儿时管道的
        // 读端就没了，下一次 print() 直接抛 OSError。api_v2.py 的 print 在 try
        // 之外，于是每一次 /tts 都返回 HTTP 500 —— 表现就是「嗓子哑了」。
        // 落文件后既不会被写断，又能事后看到完整 traceback。
        QDir().mkpath(QFileInfo(e.logFile).absolutePath());
        rotateIfLarge(e.logFile);
        p->setProcessChannelMode(QProcess::SeparateChannels);
        p->setStandardOutputFile(e.logFile, QProcess::Append);
        p->setStandardErrorFile(e.logFile, QProcess::Append);
    } else {
        connect(p, &QProcess::readyReadStandardOutput, this, [this, &e, p]() {
            const QString out = QString::fromLocal8Bit(p->readAllStandardOutput());
            for (const QString& line : out.split('\n', Qt::SkipEmptyParts))
                emit logLine(e.id, line.trimmed());
        });
    }
    connect(p, &QProcess::errorOccurred, this, [this, &e](QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart)
            setState(e, QStringLiteral("启动失败"), QStringLiteral("无法启动进程"));
    });
    connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, &e, p](int code, QProcess::ExitStatus) {
                p->deleteLater();
                e.proc = nullptr;
                setState(e, QStringLiteral("已退出"), QStringLiteral("退出码 %1").arg(code));
                if (e.wantRun && e.restarts < 2) {
                    e.restarts++;
                    QTimer::singleShot(3000, this, [this, &e]() { startEngine(e); });
                }
            });

    e.proc = p;
    e.lastStart = QDateTime::currentMSecsSinceEpoch();
    setState(e, QStringLiteral("启动中"), QStringLiteral("%1").arg(QFileInfo(e.exe).fileName()));
    p->start();
    boostProcessPriority(p);
}

void EngineManager::boostProcessPriority(QProcess* p)
{
#ifdef Q_OS_WIN
    if (!p)
        return;
    // 推理服务是延迟敏感型的短任务：默认 NORMAL 在 12/13 代大小核上很容易被
    // 调度到 E-core（ASR 实测能从 2.4 s 退化到 21 s），抬到 HIGH 能显著缓解。
    QTimer::singleShot(1200, p, [p]() {
        if (p->state() != QProcess::Running)
            return;
        HANDLE h = OpenProcess(PROCESS_SET_INFORMATION, FALSE, static_cast<DWORD>(p->processId()));
        if (h) {
            SetPriorityClass(h, HIGH_PRIORITY_CLASS);
            CloseHandle(h);
        }
    });
#else
    Q_UNUSED(p)
#endif
}

void EngineManager::stopEngine(Engine& e)
{
    e.wantRun = false;
    if (!e.proc)
        return;
    QProcess* p = e.proc;
    e.proc = nullptr;
    p->disconnect(this);
    p->terminate();
    if (!p->waitForFinished(2500)) {
        p->kill();
        // kill 之后必须再等一次回收：否则 QProcess 析构时进程仍被视作运行中，
        // 退出时会刷 "Destroyed while process is still running"，子进程也可能变孤儿。
        p->waitForFinished(1500);
    }
    p->deleteLater();
    setState(e, QStringLiteral("已停止"), QString());
}

void EngineManager::startAll()
{
    // 先探活：服务已经在跑（手动起的、或上次没关掉的）就别再拉第二个，
    // 否则会出现「端口被占用 → 进程退出 → 自动重启」的死循环。
    probeAndStart(m_llm);
    probeAndStart(m_asr);
    probeAndStart(m_tts);
    tickHealth();
}

void EngineManager::probeAndStart(Engine& e)
{
    if (e.proc || e.baseUrl.isEmpty() || e.args.isEmpty()) {
        if (e.args.isEmpty())
            startEngine(e); // 没配置就交给 startEngine 去报「未配置」
        return;
    }
    QString base = e.baseUrl;
    while (base.endsWith('/'))
        base.chop(1);
    QNetworkRequest req(QUrl(base + e.healthPath));
    req.setTransferTimeout(1500);
    QNetworkReply* r = m_nam.get(req);
    connect(r, &QNetworkReply::finished, this, [this, &e, r]() {
        const int code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        r->deleteLater();
        if (code >= 200 && code < 500) {
            setState(e, QStringLiteral("就绪"), QStringLiteral("外部服务 · %1").arg(e.baseUrl));
            return;
        }
        startEngine(e);
    });
}

void EngineManager::stopAll()
{
    stopEngine(m_llm);
    stopEngine(m_asr);
    stopEngine(m_tts);
}

void EngineManager::restartFailed()
{
    m_llm.restarts = 0;
    m_asr.restarts = 0;
    m_tts.restarts = 0;
    startAll();
}

void EngineManager::tickHealth()
{
    if (m_busyProbe)
        return;
    m_busyProbe = true;
    probe(m_llm);
    probe(m_asr);
    probe(m_tts);
    QTimer::singleShot(1500, this, [this]() { m_busyProbe = false; });
}

void EngineManager::probe(Engine& e)
{
    if (e.baseUrl.isEmpty())
        return;
    QString base = e.baseUrl;
    while (base.endsWith('/'))
        base.chop(1);
    QNetworkRequest req(QUrl(base + e.healthPath));
    req.setTransferTimeout(1500);
    QNetworkReply* r = m_nam.get(req);
    connect(r, &QNetworkReply::finished, this, [this, &e, r]() {
        const int code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = r->error();
        const QString errStr = r->errorString();
        r->deleteLater();

        const bool alive = (code >= 200 && code < 500);
        if (alive) {
            e.restarts = 0;
            if (&e == &m_tts && !e.selfChecked) {
                // /docs 200 只说明 uvicorn 还活着，不代表能合成：孤儿进程的 stdout
                // 管道断掉、权重没加载、参考音频不存在，都会让 /tts 直接 500。
                // 所以第一次探到端口开，就真合成一句再报「就绪」。
                setState(e, QStringLiteral("校验中"), QStringLiteral("合成自检中…"));
                selfTestTts();
                return;
            }
            const QString who = e.proc ? QStringLiteral("本地进程") : QStringLiteral("外部服务");
            setState(e, QStringLiteral("就绪"), QStringLiteral("%1 · %2").arg(who, e.baseUrl));
        } else if (e.proc) {
            setState(e, QStringLiteral("启动中"), QStringLiteral("等待健康检查…"));
        } else if (err == QNetworkReply::ConnectionRefusedError) {
            if (e.state != QStringLiteral("未配置"))
                setState(e, QStringLiteral("未连接"), e.baseUrl);
        } else if (e.state == QStringLiteral("就绪")) {
            setState(e, QStringLiteral("未连接"), err == QNetworkReply::NoError ? e.baseUrl : errStr);
        }
    });
}

// ———————————————————————————————————————————————————————————————
// TTS 真实自检
// ———————————————————————————————————————————————————————————————
void EngineManager::selfTestTts()
{
    if (m_ttsTesting)
        return;
    if (m_tts.baseUrl.isEmpty() || m_tts.args.isEmpty())
        return;
    if (m_tts.selfTries >= 3 && m_tts.lastRecover > 0
        && QDateTime::currentMSecsSinceEpoch() - m_tts.lastRecover < 60000) {
        return; // 刚恢复过又失败，一分钟内别再打
    }
    m_ttsTesting = true;

    QString base = m_tts.baseUrl;
    while (base.endsWith('/'))
        base.chop(1);
    QString ep = m_cfg.tts.endpoint.isEmpty() ? QStringLiteral("/tts") : m_cfg.tts.endpoint;
    if (!ep.startsWith('/'))
        ep.prepend('/');

    // 参考音频缺失时退回 promptAudio——api_v2 找不到 ref 会 400/500，
    // 这一步相当于把配置错误提前暴露成一条可读的状态，而不是静音。
    QString ref = m_cfg.tts.refAudio.trimmed();
    if (ref.isEmpty() || !QFileInfo::exists(resolve(ref)))
        ref = m_cfg.tts.promptAudio;

    QJsonObject body;
    body["text"] = QStringLiteral("嗯。");
    body["text_lang"] = m_cfg.tts.textLang;
    body["ref_audio_path"] = resolve(ref);
    body["prompt_text"] = m_cfg.tts.promptText;
    body["prompt_lang"] = m_cfg.tts.promptLang;
    body["text_split_method"] = QStringLiteral("cut5");
    body["media_type"] = QStringLiteral("raw");
    body["streaming_mode"] = 0;
    body["speed_factor"] = m_cfg.tts.speed;

    QNetworkRequest req{QUrl(base + ep)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setTransferTimeout(30000);
    QNetworkReply* r = m_nam.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(r, &QNetworkReply::finished, this, [this, r]() { ttsSelfTestReply(r); });
}

void EngineManager::ttsSelfTestReply(QNetworkReply* r)
{
    m_ttsTesting = false;
    const int code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray body = r->readAll();
    const auto err = r->error();
    const QString errStr = r->errorString();
    r->deleteLater();

    if (code == 200 && body.size() > 512) { // 真有音频才算过
        m_tts.selfChecked = true;
        m_tts.failStreak = 0;
        m_tts.selfTries = 0;
        setState(m_tts, QStringLiteral("就绪"), QStringLiteral("合成自检通过 · %1").arg(m_tts.baseUrl));
        return;
    }

    m_tts.selfTries++;
    m_tts.failStreak++;
    QString why;
    if (code >= 400) {
        why = QStringLiteral("HTTP %1").arg(code);
        QJsonParseError pe{};
        const QJsonDocument d = QJsonDocument::fromJson(body, &pe);
        if (pe.error == QJsonParseError::NoError && d.isObject()) {
            const QJsonObject o = d.object();
            const QString m = o.value(QStringLiteral("message")).toString();
            const QString ex = o.value(QStringLiteral("Exception")).toString();
            if (!m.isEmpty())
                why += QStringLiteral(" · ") + (ex.isEmpty() ? m : m + QStringLiteral(": ") + ex);
        } else if (!body.isEmpty()) {
            why += QStringLiteral(" · ") + QString::fromUtf8(body.left(160)).trimmed();
        }
    } else {
        why = err == QNetworkReply::NoError ? QStringLiteral("自检没有返回音频") : errStr;
    }
    m_tts.lastError = why;
    setState(m_tts, QStringLiteral("异常"), why);
    emit logLine(QStringLiteral("TTS"), QStringLiteral("合成自检失败：%1").arg(why));

    if (m_tts.failStreak >= 2)
        recoverEngine(m_tts, why);
}

void EngineManager::noteTtsFailure(const QString& why)
{
    if (why.trimmed().isEmpty())
        return;
    m_tts.lastError = why;
    // 只有「服务端坏了 / 连不上 / 超时」才重启；400 这类参数错误重启也没用。
    const bool hard = why.contains(QStringLiteral("HTTP 5")) || why.contains(QStringLiteral("请求失败"))
                      || why.contains(QStringLiteral("超时")) || why.contains(QStringLiteral("无音频"));
    if (hard)
        m_tts.failStreak++;
    if (hard || !m_tts.state.startsWith(QStringLiteral("就绪")))
        setState(m_tts, QStringLiteral("异常"), why);
    if (hard && m_tts.failStreak >= 2)
        recoverEngine(m_tts, why);
}

void EngineManager::noteAsrLatency(int ms)
{
    if (ms <= 0)
        return;
    if (ms < 9000) { // 正常 2~3 s；>9 s 基本是服务退化（线程被挤到 E-core）
        m_asr.slowStreak = 0;
        return;
    }
    m_asr.slowStreak++;
    emit logLine(QStringLiteral("ASR"), QStringLiteral("单句识别 %1 ms，偏慢（正常 2~3 s）").arg(ms));
    if (m_asr.slowStreak >= 2)
        recoverEngine(m_asr, QStringLiteral("连续多句识别超过 9 s，疑似服务退化"));
}

void EngineManager::recoverEngine(Engine& e, const QString& why)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (e.lastRecover > 0 && now - e.lastRecover < 30000) {
        emit logLine(e.id, QStringLiteral("跳过自动重启（30 s 内已恢复过一次）：%1").arg(why));
        return;
    }
    e.lastRecover = now;
    e.failStreak = 0;
    e.slowStreak = 0;
    e.selfChecked = false;
    e.selfTries = 0;
    e.restarts = 0;
    e.wantRun = true;

    emit logLine(e.id, QStringLiteral("自动恢复：%1").arg(why));
    setState(e, QStringLiteral("重启中"), why);

    if (e.proc) {
        QProcess* p = e.proc;
        e.proc = nullptr;
        p->disconnect(this);
        p->kill();
        p->waitForFinished(2000);
        p->deleteLater();
    } else {
        // 端口上跑的是「孤儿」（上次 SoraLive 没关掉的那一个）：它可能已经
        // 跑了几天、线程被系统挪到小核，杀不掉就一直慢下去。
        killPortOccupant(e.baseUrl);
    }
    QTimer::singleShot(1200, this, [this, &e]() { startEngine(e); });
}

void EngineManager::killPortOccupant(const QString& url)
{
    const QString port = portOf(url);
    if (port.isEmpty())
        return;

    QProcess ps;
    ps.setProcessChannelMode(QProcess::MergedChannels);
    ps.start(QStringLiteral("netstat"), {QStringLiteral("-ano"), QStringLiteral("-p"), QStringLiteral("TCP")});
    if (!ps.waitForFinished(3000)) {
        ps.kill();
        return;
    }
    const QString out = QString::fromLocal8Bit(ps.readAllStandardOutput());
    const QRegularExpression re(
        QStringLiteral("^\\s*TCP\\s+\\S+:%1\\s+\\S+\\s+LISTENING\\s+(\\d+)\\s*$").arg(port),
        QRegularExpression::MultilineOption);
    auto it = re.globalMatch(out);
    QStringList pids;
    const qint64 self = QCoreApplication::applicationPid();
    while (it.hasNext()) {
        const QString pid = it.next().captured(1);
        if (pid.isEmpty() || pid.toLongLong() == self || pids.contains(pid))
            continue;
        pids << pid;
    }
    for (const QString& pid : pids) {
        emit logLine(QStringLiteral("ENG"), QStringLiteral("结束占用 :%1 的进程 pid=%2").arg(port, pid));
        QProcess::startDetached(QStringLiteral("taskkill"),
                                {QStringLiteral("/F"), QStringLiteral("/PID"), pid});
    }
}

