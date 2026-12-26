#include "AppController.h"

#include "AsrClient.h"
#include "AudioCapture.h"
#include "AudioPlayer.h"
#include "AvatarPicker.h"
#include "ChatInput.h"
#include "Dashboard.h"
#include "EchoCancel.h"
#include "EngineManager.h"
#include "HotkeyManager.h"
#include "LlmClient.h"
#include "MemoryStore.h"
#include "MemoryTools.h"
#include "Metrics.h"
#include "PetWindow.h"
#include "RadialMenu.h"
#include "SettingsDialog.h"
#include "SpeechBubble.h"
#include "TextUtils.h"
#include "WavUtils.h"
#include "Theme.h"
#include "TtsClient.h"

#include <algorithm>
#include <cmath>

#include <QApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QPainter>
#include <QLinearGradient>
#include <QRadialGradient>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QScreen>
#include <QStandardPaths>
#include <QStyle>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QUrl>
#include <QDebug>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

AppController::AppController(QObject* parent) : QObject(parent)
{
    m_appDir = QCoreApplication::applicationDirPath();
    m_configPath = QDir(m_appDir).absoluteFilePath(QStringLiteral("config.json"));
    m_memory = new MemoryStore(this);
}

AppController::~AppController()
{
    if (m_capture) {
        m_capture->stopCapture();
        m_capture->wait(500);
    }
    if (m_player) {
        m_player->shutdown();
        m_player->wait(500);
    }
    // 两个线程都停了才能安全销毁 AEC（它们都可能正在用它）
    delete m_aec;
    m_aec = nullptr;
}

QString AppController::resolveAsset(const QString& p) const
{
    if (p.isEmpty())
        return p;
    QFileInfo fi(p);
    if (fi.isAbsolute())
        return p;
    const QStringList candidates = {
        QDir(m_appDir).absoluteFilePath(p),
        QDir(m_appDir).absoluteFilePath(QStringLiteral("../") + p),
        QDir(m_appDir).absoluteFilePath(QStringLiteral("../../") + p)
    };
    for (const QString& c : candidates) {
        if (QFileInfo::exists(c))
            return QDir::cleanPath(c);
    }
    return QDir(m_appDir).absoluteFilePath(p);
}

void AppController::log(const QString& line)
{
    // 统一由 AppLog 的消息处理器落盘（见 AppLog.h），此处不要再自己写文件
    qInfo().noquote() << line;
}

void AppController::buildUi()
{
    m_pet = new PetWindow();
    const QString avatar = resolveAsset(m_cfg.ui.avatar);
    if (!m_pet->setAvatar(avatar, m_cfg.ui.petHeight)) {
        log(QStringLiteral("立绘加载失败: %1，回退占位图").arg(avatar));
        m_pet->setAvatar(resolveAsset(QStringLiteral("assets/sora_placeholder.png")), m_cfg.ui.petHeight);
    }
    m_pet->setClickThroughTransparent(m_cfg.ui.clickThroughTransparent);
    m_pet->setWindowOpacityValue(m_cfg.ui.opacity);

    QScreen* scr = QGuiApplication::primaryScreen();
    const QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);
    if (m_cfg.ui.pos.x() < 0 || m_cfg.ui.pos.y() < 0) {
        m_pet->move(avail.right() - m_pet->width() - 90, avail.bottom() - m_pet->height() + 16);
    } else {
        m_pet->move(m_cfg.ui.pos);
    }

    m_bubble = new SpeechBubble();
    m_input = new ChatInput();
    m_menu = new RadialMenu();
    m_dash = new Dashboard();

    m_engines = new EngineManager(this);
    m_metrics = new Metrics(this);
    m_hotkeys = new HotkeyManager(this);

    // 置顶看门狗：2 s 压一次，太频会干扰别的置顶程序，太慢又会被顶下去
    m_topmost = new QTimer(this);
    m_topmost->setInterval(2000);
    connect(m_topmost, &QTimer::timeout, this, &AppController::enforceTopMost);

    m_capture = new AudioCapture(this);
    m_player = new AudioPlayer(this);
    m_llm = new LlmClient(this);
    m_asr = new AsrClient(this);
    m_tts = new TtsClient(this);

    m_llm->configure(m_cfg.llm);
    m_llm->setMemory(m_memory, m_cfg.memory);
    m_asr->configure(m_cfg.asr);
    m_tts->configure(m_cfg.tts);
}

void AppController::initialize()
{
    m_cfg.setFilePath(m_configPath);
    if (!m_cfg.load(m_configPath)) {
        log(QStringLiteral("未找到配置，写入默认 config.json"));
        m_cfg.llm.systemPrompt = Config::defaultSystemPrompt();
        m_cfg.save();
    }
    if (m_cfg.llm.systemPrompt.trimmed().isEmpty())
        m_cfg.llm.systemPrompt = Config::defaultSystemPrompt();

    // TTS 参考音频自检：refAudio 指向不存在的文件时，api_v2 会对**每一句**返回
    // 400/500（"tts failed"），表现出来的就是一直「嗓子哑了」而服务面板还写着就绪。
    // 这里直接回退到 promptAudio / speakerAudio（那两个通常都还在）。
    if (m_cfg.tts.enabled && m_cfg.tts.protocol.compare(QStringLiteral("gsv-lite"), Qt::CaseInsensitive) != 0) {
        const auto usable = [this](const QString& p) {
            return !p.trimmed().isEmpty() && QFileInfo::exists(resolveAsset(p));
        };
        if (!usable(m_cfg.tts.refAudio)) {
            const QString fallback = usable(m_cfg.tts.promptAudio) ? m_cfg.tts.promptAudio
                                    : usable(m_cfg.tts.speakerAudio) ? m_cfg.tts.speakerAudio
                                                                    : QString();
            log(QStringLiteral("[TTS] 参考音频缺失：%1").arg(m_cfg.tts.refAudio));
            if (!fallback.isEmpty()) {
                m_cfg.tts.refAudio = fallback;
                log(QStringLiteral("[TTS] 已回退到 %1").arg(fallback));
            } else {
                log(QStringLiteral("[TTS] 没有可用的参考音频，合成会失败，请检查 tts.refAudio"));
            }
        }
    }

    // 长期记忆：本地 JSON，跨会话保留。要先于 wire()，因为 wire 里会把它挂给 LlmClient
    // （联调时可以用 SORALIVE_MEM_PATH 指到测试库，不污染正式记忆）
    const QString memOverride = qEnvironmentVariable("SORALIVE_MEM_PATH");
    if (!memOverride.isEmpty())
        m_cfg.memory.path = memOverride;
    m_memory->configure(m_cfg.memory, m_appDir);
    if (!m_memory->load())
        log(QStringLiteral("[MEM] 记忆库解析失败，从空库开始 · %1").arg(m_memory->filePath()));
    else
        log(QStringLiteral("[MEM] 记忆 %1 条 · %2")
                .arg(m_memory->count())
                .arg(m_memory->filePath()));

    buildUi();
    wire();

    // 退出时按「停采集 → 停放音 → 停子服务」的顺序收尾，
    // 避免 whisper-server / GPT-SoVITS 变成孤儿进程占着端口
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this]() {
        if (m_capture)
            m_capture->stopCapture();
        if (m_player)
            m_player->shutdown();
        if (m_memory)
            m_memory->flush();   // 命中计数是节流写的，退出补一次
        if (m_engines)
            m_engines->stopAll();
    });

    m_pet->show();
    m_bubble->setAnchor(m_pet->petRect());

    m_engines->configure(m_cfg, m_appDir);
    m_engines->startAll();

    m_metrics->configure(m_cfg.metrics);
    m_metrics->setBackend(m_cfg.llm.backend == QStringLiteral("ollama") ? QStringLiteral("Ollama")
                                                                       : QStringLiteral("llama.cpp"));
    m_metrics->start();

    // SpeexDSP AEC：采集链与播放链在同一个会话里对齐
    m_aec = new EchoCancel();
    if (!m_aec->init(16000, 20, m_cfg.aec.filterMs, m_cfg.aec.delayMs, m_cfg.aec.denoise))
        log(QStringLiteral("AEC 初始化失败，退回「说话时暂停拾音」"));
    m_aec->setEnabled(m_cfg.aec.enabled);
    m_capture->setEchoCancel(m_aec);
    m_capture->setBargeIn(m_cfg.aec.bargeInWhileSpeaking);

    m_capture->configure(m_cfg.asr.vadThreshold, m_cfg.asr.silenceMs, m_cfg.asr.minSpeechMs,
                         m_cfg.asr.maxUtteranceMs);
    m_capture->start();

    m_player->setVolume(m_cfg.ui.volume);
    m_player->setMuted(m_muted);
    m_player->start();

    buildTray();

    m_listening = m_cfg.asr.alwaysListen;
    m_capture->setCaptureEnabled(m_listening);
    m_hotkeys->bind(1, m_cfg.ui.hotkeyTalk);
    m_hotkeys->bind(2, m_cfg.ui.hotkeyToggle);
    m_hotkeys->bind(3, m_cfg.ui.hotkeyDashboard);

    m_watchdog = new QTimer(this);
    m_watchdog->setInterval(4000);
    connect(m_watchdog, &QTimer::timeout, this, [this]() {
        if (m_state == State::Thinking && !m_llm->busy() && !m_asr->busy()
            && m_turnClock.isValid() && m_turnClock.elapsed() > 3000) {
            setState(State::Idle);
        }
        if (m_state == State::Thinking && m_turnClock.isValid() && m_turnClock.elapsed() > 90000) {
            m_llm->cancel();
            m_asr->cancel();
            setState(State::Idle);
            showBubbleMessage(QStringLiteral("穹"), QStringLiteral("……算了。"), false, 4000);
        }
        static int tick = 0;
        if (++tick % 2 == 0)
            refreshTray();
    });
    m_watchdog->start();

    m_menu->setRuntimeState(stateText(), m_listening, m_muted);
    log(QStringLiteral("SoraLive 启动完成 · 后端 %1 · 立绘 %2").arg(m_cfg.llm.backend, m_cfg.ui.avatar));

    if (!m_capture->deviceReady()) {
        QTimer::singleShot(1200, this, [this]() {
            if (!m_capture->deviceReady())
                showBubbleMessage(QStringLiteral("穹"), QStringLiteral("……麦克风打不开。"), false, 6000);
        });
    }

    // llama.cpp 起不来时自动回退到 Ollama，保证还能说话
    QTimer::singleShot(25000, this, [this]() {
        if (m_fallbackChecked || m_cfg.llm.backend != QStringLiteral("llamacpp") || m_engines->llmReady())
            return;
        auto* nam = new QNetworkAccessManager(this);
        QNetworkRequest req(QUrl(m_cfg.llm.ollamaUrl + QStringLiteral("/api/tags")));
        req.setTransferTimeout(2500);
        auto* r = nam->get(req);
        connect(r, &QNetworkReply::finished, this, [this, r, nam]() {
            const bool ok = r->error() == QNetworkReply::NoError;
            r->deleteLater();
            nam->deleteLater();
            if (!ok)
                return;
            m_fallbackChecked = true;
            m_cfg.llm.backend = QStringLiteral("ollama");
            m_llm->configure(m_cfg.llm);
    m_llm->setMemory(m_memory, m_cfg.memory);
            m_metrics->setBackend(QStringLiteral("Ollama"));
            log(QStringLiteral("llama-server 未就绪，自动回退 Ollama:%1").arg(m_cfg.llm.ollamaModel));
            showBubbleMessage(QStringLiteral("穹"),
                              QStringLiteral("……llama.cpp 还没起来，先拿 Ollama 顶着。"), false, 6000);
        });
    });
}

void AppController::wire()
{
    // 桌宠交互
    connect(m_pet, &PetWindow::rightClicked, this, &AppController::openMenu);
    connect(m_pet, &PetWindow::clicked, this, [this]() {
        if (m_state == State::Speaking)
            return;
        showBubbleMessage(QStringLiteral("穹"), TextUtils::randomPatLine(), false, 3500);
    });
    connect(m_pet, &PetWindow::doubleClicked, this, &AppController::openInput);
    // Live2D：点中 head / body / skirt 就播对应动作（动作组名 = tap_<区域>）
    connect(m_pet, &PetWindow::tapped, this, [this](QString area) {
        if (!m_pet || !m_pet->renderer())
            return;
        m_pet->renderer()->playMotion(QStringLiteral("tap_") + area, false);
    });
    // 口型同步：播放线程每交出一块 PCM 就算一次能量，直接驱动 PARAM_MOUTH_OPEN_Y
    connect(m_player, &AudioPlayer::chunkWritten, this,
            [this](QByteArray pcm, int) {
                if (!m_pet || !m_pet->renderer() || pcm.size() < 2)
                    return;
                const auto* s = reinterpret_cast<const qint16*>(pcm.constData());
                const int n = pcm.size() / 2;
                double sum = 0.0;
                for (int i = 0; i < n; ++i) {
                    const double v = s[i] / 32768.0;
                    sum += v * v;
                }
                const double rms = std::sqrt(sum / std::max(1, n));
                // 语音 RMS 通常在 0.02~0.2，放大后映射到 0..1
                const double open = std::clamp(rms * 6.5, 0.0, 1.0);
                m_pet->renderer()->setMouthOpen(open);
            },
            Qt::QueuedConnection);
    connect(m_player, &AudioPlayer::playingChanged, this, [this](bool playing) {
        if (!playing && m_pet && m_pet->renderer())
            m_pet->renderer()->setMouthOpen(0.0);
    });
    connect(m_pet, &PetWindow::movedByUser, this, [this](QPoint p) {
        m_cfg.ui.pos = p;
        m_cfg.save();
        updateBubbleAnchor();
    });
    connect(m_pet, &PetWindow::scaleChanged, this, [this](int h) {
        m_cfg.ui.petHeight = h;
        m_cfg.save();
        updateBubbleAnchor();
    });

    connect(m_menu, &RadialMenu::triggered, this, &AppController::menuAction);
    connect(m_menu, &RadialMenu::closed, this, [this]() { updateBubbleAnchor(); });

    connect(m_input, &ChatInput::submitted, this, [this](const QString& text) {
        m_input->closeInput();
        submitText(text);
    });

    // 音频
    connect(m_capture, &AudioCapture::speechStarted, this, &AppController::onSpeechStarted);
    connect(m_capture, &AudioCapture::utteranceReady, this, &AppController::onUtterance);
    connect(m_capture, &AudioCapture::failed, this, [this](const QString& why) {
        log(QStringLiteral("采集失败: %1").arg(why));
        showBubbleMessage(QStringLiteral("穹"), QStringLiteral("……麦克风出问题了。"), false, 5000);
    });
    connect(m_capture, &AudioCapture::deviceState, this, [this](bool ready) {
        log(QStringLiteral("麦克风 %1 · 16kHz/mono · AEC %2")
                .arg(ready ? QStringLiteral("已就绪") : QStringLiteral("未就绪"),
                     m_aec && m_aec->enabled()
                         ? QStringLiteral("%1 ms 滤波 / %2 ms 延迟")
                               .arg(m_cfg.aec.filterMs)
                               .arg(m_cfg.aec.delayMs)
                         : QStringLiteral("关闭")));
    });

    connect(m_player, &AudioPlayer::playingChanged, this, [this](bool playing) {
        // 放音状态影响 VAD 门限（AEC 之后残留还要再抬一档）
        m_capture->setPlaybackActive(playing);
        if (!playing && m_state == State::Speaking) {
            setState(State::Idle);
            m_bubble->finish(m_cfg.ui.bubbleMs);
        }
    });
    // 参考信号：必须直连（音频线程里同步喂给 AEC），不能排队
    connect(m_player, &AudioPlayer::chunkWritten, this,
            [this](const QByteArray& pcm, int rate) {
                if (m_aec)
                    m_aec->feedReference(pcm, rate);
            },
            Qt::DirectConnection);

    // ASR
    connect(m_asr, &AsrClient::recognized, this, &AppController::onAsrText);
    connect(m_asr, &AsrClient::failed, this, [this](const QString& why) {
        log(QStringLiteral("ASR 失败: %1").arg(why));
        showBubbleMessage(QStringLiteral("穹"), QStringLiteral("……听不清。"), false, 4000);
        setState(State::Idle);
    });

    // LLM
    connect(m_llm, &LlmClient::delta, this, &AppController::onLlmDelta);
    connect(m_llm, &LlmClient::finished, this, &AppController::onLlmFinished);
    // 模型这一轮发的是记忆工具调用而不是回复：把已经吐出的内容作废，
    // 气泡显示一句等待语，等工具结果回来重新生成
    connect(m_llm, &LlmClient::retracted, this, [this]() {
        m_lastReply.clear();
        m_sentenceBuf.clear();
        m_bubble->setText(QString());
        m_bubble->appendDelta(QStringLiteral("……"));
    });
    connect(m_llm, &LlmClient::toolCalled, this,
            [this](const QString& name, const QString& args, const QString& result,
                   const QString& source) {
                log(QStringLiteral("[MEM] %1(%2) ← %3 · %4")
                        .arg(name, args, source,
                             result.left(80).replace(QChar('\n'), QStringLiteral(" / "))));
                if (name == QStringLiteral("memory_save") || name == QStringLiteral("memory_forget"))
                    refreshTray();
            });
    connect(m_llm, &LlmClient::failed, this, [this](const QString& why) {
        log(QStringLiteral("LLM 失败: %1").arg(why));
        showBubbleMessage(QStringLiteral("穹"), QStringLiteral("……脑子卡住了。"), false, 5000);
        setState(State::Idle);
    });
    connect(m_llm, &LlmClient::aborted, this, [this]() { setState(State::Idle); });

    // TTS
    connect(m_tts, &TtsClient::audioChunk, this, &AppController::onTtsChunk);
    connect(m_tts, &TtsClient::firstAudio, this, [this](int ms) {
        // 每句话都会报一次首包，只认本轮第一句——否则最后一小句的 200 ms
        // 会把总首包延迟盖成一个好看但假的数
        if (m_ttsFirstMs > 0)
            return;
        m_ttsFirstMs = ms;
        m_metrics->setTtsStats(ms, 0.0);
        log(QStringLiteral("[TTS] 首包 %1 ms").arg(ms));
    });
    connect(m_tts, &TtsClient::allDone, this, [this]() {
        log(QStringLiteral("[TTS] 本轮 %1 句 · %2 秒音频 · 首包 %3 ms")
                .arg(m_ttsQueued)
                .arg(QString::number(m_ttsBytes / 2.0 / qMax(1, m_cfg.tts.sampleRate), 'f', 2))
                .arg(m_ttsFirstMs));
        if (!m_player->isPlaying()) {
            setState(State::Idle);
            m_bubble->finish(m_cfg.ui.bubbleMs);
        }
        const double secs = m_player->playedSeconds();
        const double wall = m_turnClock.isValid() ? m_turnClock.elapsed() / 1000.0 : 1.0;
        m_metrics->setTtsStats(m_ttsFirstMs, wall > 0.1 ? secs / wall : 0.0);
    });
    connect(m_tts, &TtsClient::failed, this, [this](const QString& why) {
        log(QStringLiteral("TTS 失败: %1").arg(why));
        // 把失败抛给 EngineManager：连续硬失败会触发服务自愈，
        // 仪表盘上的 TTS 状态也会从「就绪」变成「异常 · 具体原因」。
        m_engines->noteTtsFailure(why);
        showBubbleMessage(QStringLiteral("穹"), QStringLiteral("……嗓子哑了。"), false, 4000);
        m_bubble->finish(m_cfg.ui.bubbleMs);
        setState(State::Idle);
    });

    // 引擎 & 指标
    connect(m_engines, &EngineManager::statusChanged, this, [this]() {
        m_metrics->setEngineStates(m_engines->llmState(), m_engines->asrState(), m_engines->ttsState());
        refreshTray();
    });
    connect(m_engines, &EngineManager::logLine, this, [this](const QString& id, const QString& line) {
        if (line.contains(QStringLiteral("error"), Qt::CaseInsensitive))
            log(QStringLiteral("[%1] %2").arg(id, line));
    });
    connect(m_metrics, &Metrics::updated, this, [this](const MetricsSnapshot& s) {
        m_dash->setSnapshot(s);
        if (m_tray)
            m_tray->setToolTip(QStringLiteral("SoraLive · %1\nLLM %2 / ASR %3 / TTS %4\nCPU %5% · GPU %6%")
                                   .arg(stateText())
                                   .arg(s.llmState, s.asrState, s.ttsState)
                                   .arg(int(s.cpuPct))
                                   .arg(int(s.gpuPct)));
    });

    // 热键
    connect(m_hotkeys, &HotkeyManager::activated, this, [this](int id) {
        if (id == 1)
            toggleListening();
        else if (id == 2)
            m_pet->setVisible(!m_pet->isVisible());
        else if (id == 3)
            toggleDashboard();
    });
}

void AppController::buildTray()
{
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return;

    QIcon icon(resolveAsset(QStringLiteral("assets/icon.png")));
    if (icon.isNull())
        icon = QApplication::style()->standardIcon(QStyle::SP_ComputerIcon);

    m_tray = new QSystemTrayIcon(icon, this);
    m_trayMenu = new QMenu();
    m_trayMenu->setStyleSheet(Theme::menuStyle());

    m_trayMenu->addAction(QStringLiteral("显示 / 隐藏"), this, [this]() {
        m_pet->setVisible(!m_pet->isVisible());
    });
    m_trayMenu->addAction(QStringLiteral("打字对话"), this, &AppController::openInput);
    m_trayMenu->addAction(QStringLiteral("语音开关"), this, &AppController::toggleListening);
    m_trayMenu->addAction(QStringLiteral("资源仪表盘"), this, &AppController::toggleDashboard);
    m_trayMenu->addSeparator();
    m_trayMenu->addAction(QStringLiteral("记忆笔记…"), this, &AppController::openMemoryFile);
    m_trayMenu->addAction(QStringLiteral("清空对话上下文"), this, [this]() {
        m_llm->resetHistory();
        showBubbleMessage(QStringLiteral("穹"), QStringLiteral("……刚才说到哪了。"), false, 2600);
    });
    m_trayMenu->addSeparator();
    m_trayMenu->addAction(QStringLiteral("重新拉起引擎"), this, [this]() { m_engines->restartFailed(); });
    m_trayMenu->addAction(QStringLiteral("设置…"), this, &AppController::openSettings);
    m_trayMenu->addSeparator();
    m_trayMenu->addAction(QStringLiteral("退出"), qApp, &QApplication::quit);

    m_tray->setContextMenu(m_trayMenu);
    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger)
            m_pet->setVisible(!m_pet->isVisible());
        else if (reason == QSystemTrayIcon::DoubleClick)
            openInput();
    });
    m_tray->setToolTip(QStringLiteral("SoraLive · 待机"));
    m_tray->show();
}

void AppController::refreshTray()
{
    if (!m_tray)
        return;
    m_tray->setToolTip(QStringLiteral("SoraLive · %1\nLLM %2 / ASR %3 / TTS %4")
                           .arg(stateText(), m_engines->llmState(), m_engines->asrState(), m_engines->ttsState()));
}

QString AppController::stateText() const
{
    switch (m_state) {
    case State::Idle:
        return m_listening ? QStringLiteral("待机") : QStringLiteral("静听关闭");
    case State::Listening:
        return QStringLiteral("聆听");
    case State::Thinking:
        return QStringLiteral("思考");
    case State::Speaking:
        return QStringLiteral("说话");
    }
    return QStringLiteral("待机");
}

void AppController::setState(State s)
{
    m_state = s;
    // 有 AEC 且允许打断时，说话期间照常收音（否则永远听见自己的声音）
    const bool aecBarge = m_cfg.aec.enabled && m_cfg.aec.bargeInWhileSpeaking && m_aec && m_aec->ready();
    const bool suppress =
        !aecBarge && ((s == State::Speaking) || (m_cfg.ui.muteWhileSpeaking && m_player->isPlaying()));
    m_capture->setSuppressed(suppress);
    if (m_menu)
        m_menu->setRuntimeState(stateText(), m_listening, m_muted);
}

void AppController::updateBubbleAnchor()
{
    if (m_bubble && m_pet)
        m_bubble->setAnchor(m_pet->petRect());
}

void AppController::applyAlwaysOnTop(bool on)
{
    m_cfg.ui.alwaysOnTop = on;

    QWidget* wins[] = {m_pet, m_bubble, m_dash, m_input, m_settings};
    for (QWidget* w : wins) {
        if (!w)
            continue;
        const bool wasVisible = w->isVisible();
        if (w->windowFlags().testFlag(Qt::WindowStaysOnTopHint) != on) {
            // setWindowFlag 会让窗口重建（隐藏），所以要先记住可见性再恢复
            w->setWindowFlag(Qt::WindowStaysOnTopHint, on);
            if (wasVisible)
                w->show();
        }
        if (on && wasVisible)
            w->raise();
    }
    // 菜单是 Qt::Popup，不走 WindowStaysOnTopHint（会破坏弹出语义），
    // 层序完全由 raiseToTop() 负责，这里只在它可见时重新压一次
    if (on && m_menu && m_menu->isVisible())
        m_menu->raiseToTop();

    if (m_topmost) {
        if (on)
            m_topmost->start();
        else
            m_topmost->stop();
    }
}

void AppController::enforceTopMost()
{
    if (!m_cfg.ui.alwaysOnTop)
        return;

    // 顺序即层序：SetWindowPos(HWND_TOPMOST) 会把窗口移到 TopMost 组最前面，
    // 所以后处理的一定在上面。菜单必须排最后，否则会被桌宠盖住、点都点不到。
    QWidget* wins[] = {m_pet, m_bubble, m_dash, m_input, m_settings, m_menu};
    for (QWidget* w : wins) {
        if (!w || !w->isVisible())
            continue;
        if (w == m_menu) {
            m_menu->raiseToTop();
            continue;
        }
#ifdef Q_OS_WIN
        // WindowStaysOnTopHint 只是"TopMost 组"，同组窗口仍会互相压叠；
        // 别的程序调 SetForegroundWindow 也可能把自己顶上去。
        // 定时用 SetWindowPos 重新压一次，代价很低（毫秒级，2s 一次），
        // 保证桌宠和设置窗口永远压在最前层。
        SetWindowPos(reinterpret_cast<HWND>(w->winId()), HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
#else
        w->raise();
#endif
    }
}

void AppController::bringToFront()
{
    if (m_pet && !m_pet->isVisible())
        m_pet->show();
    if (m_pet)
        m_pet->raise();
    applyAlwaysOnTop(m_cfg.ui.alwaysOnTop);
    log(QStringLiteral("收到第二个实例的唤醒请求，已前置"));
    showBubbleMessage(QStringLiteral("穹"), QStringLiteral("……已经开着了，别开两个。"), false, 3200);
}

void AppController::showBubbleMessage(const QString& who, const QString& text, bool dim, int hideMs)
{
    updateBubbleAnchor();
    m_bubble->showMessage(who, text, false, dim);
    m_bubble->finish(hideMs);
}

void AppController::openMenu(const QPoint& globalPos)
{
    m_menu->setRuntimeState(stateText(), m_listening, m_muted);
    // 把立绘矩形传进去：菜单优先落在旁边，实在放不下才叠上去（靠层序可点）
    m_menu->popupAt(globalPos, m_pet ? m_pet->petRect() : QRect());
}

void AppController::openMenuAtPet()
{
    if (!m_pet)
        return;
    openMenu(m_pet->petRect().center());
}

void AppController::menuAction(int action)
{
    switch (action) {
    case RadialMenu::Talk:
        toggleListening();
        break;
    case RadialMenu::Type:
        openInput();
        break;
    case RadialMenu::Avatar:
        openAvatarPicker();
        break;
    case RadialMenu::Dashboard:
        toggleDashboard();
        break;
    case RadialMenu::Mute:
        m_muted = !m_muted;
        m_player->setMuted(m_muted);
        showBubbleMessage(QStringLiteral("穹"), m_muted ? QStringLiteral("……不说了。") : QStringLiteral("……嗯。"),
                          false, 2500);
        break;
    case RadialMenu::Settings:
        openSettings();
        break;
    case RadialMenu::Quit:
        QApplication::quit();
        break;
    default:
        break;
    }
}

void AppController::toggleListening()
{
    m_listening = !m_listening;
    m_capture->setCaptureEnabled(m_listening);
    if (!m_listening) {
        if (m_state == State::Speaking)
            bargeIn();
        setState(State::Idle);
    }
    showBubbleMessage(QStringLiteral("穹"), m_listening ? QStringLiteral("……在听。") : QStringLiteral("……不听了。"),
                      false, 2500);
    m_menu->setRuntimeState(stateText(), m_listening, m_muted);
}

void AppController::toggleDashboard()
{
    if (m_dash->isVisible()) {
        m_dash->hide();
        return;
    }
    updateBubbleAnchor();
    m_dash->showNear(m_pet->petRect());
}

// 设置里拖动尺寸滑杆时实时预览（不落盘，保存时统一写入）
void AppController::applyPetHeight(int h)
{
    if (!m_pet)
        return;
    if (m_pet->petHeight() == h)
        return;
    m_pet->setPetHeight(h);
    m_cfg.ui.petHeight = m_pet->petHeight();
    updateBubbleAnchor();
}

void AppController::openInput()
{
    updateBubbleAnchor();
    m_input->popupNear(m_pet->petRect());
}

void AppController::openAvatarPicker()
{
    const QString cur = resolveAsset(m_cfg.ui.avatar);
    const QString dir = QFileInfo(cur).absolutePath();
    auto* dlg = new AvatarPicker(dir, cur, nullptr);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    connect(dlg, &QDialog::accepted, this, [this, dlg]() {
        const QString p = dlg->selected();
        if (p.isEmpty())
            return;
        if (!m_pet->setAvatar(p, m_cfg.ui.petHeight)) {
            showBubbleMessage(QStringLiteral("穹"), QStringLiteral("……这个打不开。"), false, 3500);
            return;
        }
        m_cfg.ui.avatar = p;
        m_cfg.save();
        updateBubbleAnchor();
        log(QStringLiteral("切换立绘: %1").arg(p));
    });
    dlg->show();
    dlg->raise();
}

void AppController::openSettings()
{
    if (m_settings) {
        m_settings->raise();
        m_settings->activateWindow();
        return;
    }
    m_settings = new SettingsDialog(m_cfg, nullptr);
    m_settings->setAttribute(Qt::WA_DeleteOnClose);
    // 设置窗口也要在最前层——否则改配置时会被别的窗口盖住
    m_settings->setWindowFlag(Qt::WindowStaysOnTopHint, m_cfg.ui.alwaysOnTop);
    connect(m_settings, &SettingsDialog::applied, this, [this](const Config& cfg) {
        m_cfg = cfg;
        applyConfig(true);
    });
    connect(m_settings, &SettingsDialog::avatarPickRequested, this, &AppController::openAvatarPicker);
    connect(m_settings, &SettingsDialog::sizePreview, this, &AppController::applyPetHeight);
    connect(m_settings, &SettingsDialog::openMemoryRequested, this, &AppController::openMemoryFile);
    connect(m_settings, &QObject::destroyed, this, [this]() { m_settings = nullptr; });
    m_settings->show();
    m_settings->raise();
}

void AppController::applyConfig(bool restartEngines)
{
    m_llm->configure(m_cfg.llm);
    m_llm->setMemory(m_memory, m_cfg.memory);
    m_memory->configure(m_cfg.memory, m_appDir);
    m_asr->configure(m_cfg.asr);
    m_tts->configure(m_cfg.tts);
    m_capture->configure(m_cfg.asr.vadThreshold, m_cfg.asr.silenceMs, m_cfg.asr.minSpeechMs,
                         m_cfg.asr.maxUtteranceMs);
    m_player->setVolume(m_cfg.ui.volume);
    m_player->setMuted(m_muted);

    m_pet->setAvatar(resolveAsset(m_cfg.ui.avatar), m_cfg.ui.petHeight);
    m_pet->setClickThroughTransparent(m_cfg.ui.clickThroughTransparent);
    m_pet->setWindowOpacityValue(m_cfg.ui.opacity);
    m_pet->show();
    applyAlwaysOnTop(m_cfg.ui.alwaysOnTop);

    m_hotkeys->unbindAll();
    m_hotkeys->bind(1, m_cfg.ui.hotkeyTalk);
    m_hotkeys->bind(2, m_cfg.ui.hotkeyToggle);
    m_hotkeys->bind(3, m_cfg.ui.hotkeyDashboard);

    m_cfg.setFilePath(m_configPath);
    m_cfg.save();
    updateBubbleAnchor();

    if (restartEngines) {
        m_engines->configure(m_cfg, m_appDir);
        m_engines->restartFailed();
        m_metrics->setBackend(m_cfg.llm.backend == QStringLiteral("ollama") ? QStringLiteral("Ollama")
                                                                           : QStringLiteral("llama.cpp"));
    }
    log(QStringLiteral("配置已应用"));
}

void AppController::onUtterance(const QByteArray& wav)
{
    if (m_state == State::Thinking || m_state == State::Speaking)
        return;
    log(QStringLiteral("拾到一句话，%1 字节").arg(wav.size()));
    m_curAsrBytes = wav.size();
    setState(State::Thinking);
    m_turnClock.start();
    m_asr->transcribe(wav);
}

void AppController::injectUtterance(const QByteArray& pcm16k)
{
    if (pcm16k.isEmpty())
        return;
    log(QStringLiteral("[E2E] 注入语音 %1 ms").arg(pcm16k.size() / 32));
    onUtterance(Wav::wrap(pcm16k, 16000));
}

void AppController::onSpeechStarted()
{
    if (m_state == State::Speaking) {
        bargeIn();
        return;
    }
    if (m_state == State::Idle)
        setState(State::Listening);
}

void AppController::onAsrText(const QString& text, int ms)
{
    m_metrics->setAsrMs(ms);
    log(QStringLiteral("[ASR] %1 ms · %2").arg(ms).arg(text));
    // 单句识别超过 9 s 说明 whisper-server 退化了（大小核调度/线程池），
    // 连续两句就走重启，比让用户干等 20 秒划算。
    m_engines->noteAsrLatency(ms);
    if (text.trimmed().isEmpty()) {
        setState(m_listening ? State::Listening : State::Idle);
        showBubbleMessage(QStringLiteral("穹"), QStringLiteral("……没听清。"), false, 2600);
        return;
    }

    // 复读抑制：短音频（<2 s）却吐出和上一次一字不差、且本身不短的结果，
    // 基本可以判定是 whisper 把上一段当成 context 又吐了一遍，不是用户真的重复说话。
    const QString norm = text.trimmed();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (norm == m_prevAsrText && norm.size() >= 6 && m_curAsrBytes < 16000 * 2 * 2
        && m_curAsrBytes * 2 < m_prevAsrBytes && now - m_prevAsrAt < 20000) {
        log(QStringLiteral("[ASR] 丢弃：%1 ms 的短音频复读了上一句").arg(m_curAsrBytes / 32));
        setState(m_listening ? State::Listening : State::Idle);
        return;
    }
    m_prevAsrText = norm;
    m_prevAsrBytes = m_curAsrBytes;
    m_prevAsrAt = now;

    if (m_state == State::Listening)
        setState(State::Thinking);
    submitText(text);
}

void AppController::submitText(const QString& text)
{
    const QString t = text.trimmed();
    if (t.isEmpty())
        return;

    // 插话：先把上一轮没说完的收掉。
    // 不收的话两次生成会叠在一起——首字时间、句数统计互相覆盖（实测出现过「首字 0 ms」），
    // 气泡里也会出现上一轮的尾巴。
    if (m_llm->busy() || m_tts->busy() || m_player->isPlaying()) {
        log(QStringLiteral("插话，打断上一轮"));
        m_player->stopAll();
        m_tts->cancel();
        if (m_llm->busy())
            m_llm->cancel();
    }

    m_pendingUser = t;
    m_ttsActive = m_cfg.tts.enabled && m_engines->ttsReady();
    resetTurnStats();
    m_sentenceBuf.clear();
    m_lastReply.clear();
    m_firstTokenMs = 0;
    m_ttsFirstMs = 0;
    m_turnClock.start();

    // 记忆的规则层要在请求发出前跑完：显式「记住」当场落库，
    // 像在翻旧账的问法先检索，把结果塞进本轮 system
    bool allowTools = true;
    const QString hint = prepareMemoryHint(t, &allowTools);

    updateBubbleAnchor();
    m_bubble->showMessage(QStringLiteral("你"), t, false, true);
    QTimer::singleShot(420, this, [this, t, hint, allowTools]() {
        updateBubbleAnchor();
        m_bubble->showMessage(QStringLiteral("穹"), QString(), true, false);
        setState(State::Thinking);
        m_llm->send(t, hint, allowTools);
    });
}

void AppController::say(const QString& text)
{
    submitText(text);
}

QString AppController::prepareMemoryHint(const QString& userText, bool* allowTools)
{
    if (allowTools)
        *allowTools = true;
    if (!m_cfg.memory.enabled || !m_memory || !m_memory->enabled())
        return QString();

    // ① 用户明确要求记住：直接落库，不等模型（模型调工具是「可能」，这是「一定」）
    if (m_cfg.memory.autoSaveExplicit) {
        QString payload;
        if (MemoryTools::matchExplicitSave(userText, &payload)) {
            const MemoryItem it = m_memory->add(payload);
            log(QStringLiteral("[MEM] 直接记下 #%1 · %2").arg(it.id, it.text));
            // 这一轮关掉记忆操作：实测模型看到「你刚记过了」还会自己再存一遍，
            // 存成一条措辞不同的重复项。客户端既然已经确定性地做完了，就别给它机会。
            if (allowTools)
                *allowTools = false;
            return QStringLiteral("你刚刚已经把「%1」写进记忆笔记了（编号 %2）。"
                                  "这件事已经办完，这一轮不要再输出任何 [[ ]] 标记，"
                                  "直接自然地应一声就好——不要复述内容，也不要说「已记录」。")
                .arg(it.text, it.id);
        }
    }

    // ② 每轮都检索。
    // 不能指望一个角色微调模型自己判断「现在该不该翻记忆」——实测它一句都不翻，
    // 问起旧事就顺口编。所以客户端先查一遍：命中就摆到它面前，没命中才让它诚实地说记不清。
    // 阈值在 MemoryStore 里，无关的话是查不出东西的（自检里「今天天气不错」为空）。
    const bool explicitRecall = m_cfg.memory.autoRecall && MemoryTools::looksLikeRecall(userText);
    const QVector<MemoryItem> hits = m_memory->search(userText, m_cfg.memory.searchLimit);
    if (hits.isEmpty()) {
        if (!explicitRecall)
            return QString();
        log(QStringLiteral("[MEM] 检索无命中 · %1").arg(userText));
        return QStringLiteral("你翻了翻记忆笔记，没有相关记录。"
                              "不要编造以前发生过的事，就说记不清／想不起来了。");
    }

    QString s = QStringLiteral("你翻了翻记忆笔记，找到这些：\n");
    for (const MemoryItem& it : hits) {
        const QDateTime dt = QDateTime::fromMSecsSinceEpoch(it.createdAt);
        s += QStringLiteral("- %1（%2）\n").arg(it.text, dt.toString(QStringLiteral("M月d日")));
    }
    s += QStringLiteral("用你自己的话把它说出来。不要报编号，不要说「笔记 / 记录 / 翻到」这类字眼，"
                        "也不要提你查过什么——就像你本来就记得一样。"
                        "这一轮不用再调用检索。");
    log(QStringLiteral("[MEM] 预检索命中 %1 条 · %2").arg(hits.size()).arg(userText));
    return s;
}

void AppController::openMemoryFile()
{
    if (!m_memory)
        return;
    if (!QFileInfo::exists(m_memory->filePath()))
        m_memory->save();
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_memory->filePath()));
}

void AppController::onLlmDelta(const QString& delta)
{
    if (m_lastReply.isEmpty())
        m_firstTokenMs = static_cast<int>(m_turnClock.elapsed());
    m_lastReply += delta;
    m_bubble->appendDelta(delta);

    m_sentenceBuf += delta;
    for (;;) {
        int cut = -1;
        for (int i = 0; i < m_sentenceBuf.size(); ++i) {
            const QChar c = m_sentenceBuf.at(i);
            if (c == QChar(0x3002) || c == QChar(0xFF01) || c == QChar(0xFF1F) || c == QChar('!')
                || c == QChar('?') || c == QChar('\n')) {
                if (i + 1 >= 5) {
                    cut = i + 1;
                    break;
                }
            }
        }
        if (cut < 0 && m_sentenceBuf.size() > 34) {
            const int p = m_sentenceBuf.lastIndexOf(QRegularExpression(QStringLiteral("[，,、；;]")), 28);
            cut = p > 0 ? p + 1 : 34;
        }
        if (cut < 0)
            break;
        const QString s = m_sentenceBuf.left(cut).trimmed();
        m_sentenceBuf.remove(0, cut);
        if (!s.isEmpty() && m_ttsActive) {
            m_tts->speak(s);
            ++m_ttsQueued;
        }
    }
}

void AppController::onLlmFinished(const QString& full, double tps)
{
    m_metrics->setLlmStats(tps, m_firstTokenMs);
    m_lastReply = full;
    m_bubble->setText(full);
    m_turns++;
    m_metrics->setTurns(m_turns);

    if (!m_sentenceBuf.trimmed().isEmpty() && m_ttsActive) {
        m_tts->speak(m_sentenceBuf);
        m_sentenceBuf.clear();
        ++m_ttsQueued;
    }
    if (m_ttsActive) {
        m_tts->endOfUtterance();
        if (!m_tts->busy() && m_tts->pendingSentences() == 0)
            setState(State::Idle);
    } else {
        setState(State::Idle);
        m_bubble->finish(m_cfg.ui.bubbleMs);
    }

    saveChatLog(m_pendingUser, full);
    log(QStringLiteral("回复(%1 tok/s, 首字 %2ms): %3").arg(tps, 0, 'f', 1).arg(m_firstTokenMs).arg(full));
}

void AppController::onTtsChunk(const QByteArray& pcm, int rate)
{
    if (m_state == State::Idle)
        setState(State::Speaking);
    m_ttsBytes += pcm.size();
    m_player->enqueue(pcm, rate > 0 ? rate : m_cfg.tts.sampleRate);
}

// 统计用：每轮开始时清零
void AppController::resetTurnStats()
{
    m_ttsBytes = 0;
    m_ttsQueued = 0;
}

void AppController::bargeIn()
{
    log(QStringLiteral("打断"));
    m_player->stopAll();
    m_tts->cancel();
    if (m_llm->busy())
        m_llm->cancel();
    if (m_asr->busy())
        m_asr->cancel();
    setState(State::Listening);
    m_bubble->finish(800);
}

void AppController::saveChatLog(const QString& user, const QString& assistant)
{
    QDir().mkpath(QDir(m_appDir).absoluteFilePath(QStringLiteral("logs")));
    const QString path = QDir(m_appDir).absoluteFilePath(
        QStringLiteral("logs/chat-%1.jsonl").arg(QDate::currentDate().toString(QStringLiteral("yyyyMMdd"))));
    QFile f(path);
    if (!f.open(QIODevice::Append | QIODevice::Text))
        return;
    QJsonObject o;
    o["t"] = QDateTime::currentDateTime().toString(Qt::ISODate);
    o["user"] = user;
    o["assistant"] = assistant;
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact) + "\n");
}

// 仅用于生成预览图：合成 桌面背景 + 桌宠 + 气泡 + 仪表盘 + 环形菜单
void AppController::savePreview(const QString& path)
{
    m_metrics->stop();
    m_pet->move(760, 318);
    m_pet->show();

    QTimer::singleShot(350, this, [this, path]() {
        updateBubbleAnchor();
        m_bubble->showMessage(QStringLiteral("穹"),
                              QStringLiteral("……嗯。坐下吧。今天回来得早，快把鞋放这儿。"), false, false);
        m_bubble->setWindowOpacity(1.0);

        MetricsSnapshot s;
        s.cpuPct = 34;
        s.gpuPct = 61;
        s.ramUsedMB = 13.4 * 1024;
        s.ramTotalMB = 31.8 * 1024;
        s.vramUsedMB = 6.2 * 1024;
        s.vramTotalMB = 8.0 * 1024;
        s.gpuTemp = 63;
        s.gpuPower = 82;
        s.gpuValid = true;
        s.procMemMB = 186;
        // 预览图上的数字用实测值，不要写好看但跑不出来的
        s.tokPerSec = 4.4;
        s.llmLatencyMs = 1188;
        s.asrMs = 2057;
        s.ttsFirstMs = 1018;
        s.ttsRtf = 0.36;
        s.turns = 12;
        s.llmState = QStringLiteral("就绪");
        s.asrState = QStringLiteral("就绪");
        s.ttsState = QStringLiteral("就绪");
        m_dash->setSnapshot(s);
        m_dash->showNear(m_pet->petRect());
        m_dash->setWindowOpacity(1.0);

        QTimer::singleShot(450, this, [this, path]() {
            const QRect pr = m_pet->petRect();
            // 预览里也让菜单落在立绘旁边，和实机行为一致
            m_menu->popupAt(pr.center(), pr);
            QTimer::singleShot(450, this, [this, path, pr]() {
                QImage canvas(1600, 900, QImage::Format_ARGB32_Premultiplied);
                canvas.fill(QColor(10, 12, 18));
                QPainter p(&canvas);
                p.setRenderHint(QPainter::Antialiasing, true);

                QLinearGradient bg(0, 0, 1600, 900);
                bg.setColorAt(0.0, QColor(22, 26, 42));
                bg.setColorAt(0.45, QColor(14, 16, 26));
                bg.setColorAt(1.0, QColor(26, 18, 26));
                p.fillRect(canvas.rect(), bg);

                QRadialGradient g1(QPointF(1240, 180), 520);
                g1.setColorAt(0.0, QColor(232, 158, 176, 46));
                g1.setColorAt(1.0, QColor(232, 158, 176, 0));
                p.fillRect(canvas.rect(), g1);

                QRadialGradient g2(QPointF(300, 760), 460);
                g2.setColorAt(0.0, QColor(120, 168, 220, 34));
                g2.setColorAt(1.0, QColor(120, 168, 220, 0));
                p.fillRect(canvas.rect(), g2);

                // 桌面光斑
                for (int i = 0; i < 14; ++i) {
                    const qreal x = 60 + (i * 137) % 1480;
                    const qreal y = 80 + (i * 211) % 720;
                    const qreal r = 26 + (i * 37) % 90;
                    QRadialGradient b(QPointF(x, y), r);
                    b.setColorAt(0.0, QColor(255, 255, 255, 10));
                    b.setColorAt(1.0, QColor(255, 255, 255, 0));
                    p.setBrush(b);
                    p.setPen(Qt::NoPen);
                    p.drawEllipse(QPointF(x, y), r, r);
                }

                // 暗角
                QRadialGradient vig(QPointF(800, 450), 900);
                vig.setColorAt(0.55, QColor(0, 0, 0, 0));
                vig.setColorAt(1.0, QColor(0, 0, 0, 120));
                p.setPen(Qt::NoPen);
                p.setBrush(vig);
                p.drawRect(canvas.rect());

                // 先全部抓图再绘制：抓别的窗口可能让 Popup 失活而自动关闭
                // grab() 返回的是设备像素图（本机 DPR 1.5），必须按控件逻辑尺寸绘制，
                // 否则图会被放大 DPR 倍、超出窗口边界被裁掉。
                struct Layer { QImage img; QPoint pos; QSize size; };
                QVector<Layer> layers;
                auto push = [&layers](QWidget* w) {
                    if (!w || !w->isVisible())
                        return;
                    // 桌宠可能是 GPU 后端，内容不在 backing store 里
                    if (auto* pw = qobject_cast<PetWindow*>(w))
                        layers.push_back({pw->grabPet(), w->mapToGlobal(QPoint(0, 0)), w->size()});
                    else
                        layers.push_back({w->grab().toImage(), w->mapToGlobal(QPoint(0, 0)),
                                          w->size()});
                };
                push(m_menu);   // 菜单最先抓，抓到就关掉也无所谓
                push(m_bubble);
                push(m_dash);
                push(m_pet);
                for (int i = layers.size() - 1; i >= 0; --i)
                    p.drawImage(QRect(layers[i].pos, layers[i].size), layers[i].img);

                // 角标
                p.setFont(Theme::uiFont(11, true));
                p.setPen(QColor(255, 255, 255, 60));
                p.drawText(QRect(30, 856, 320, 24), Qt::AlignLeft | Qt::AlignVCenter,
                           QStringLiteral("SoraLive · llama.cpp/Ollama + whisper.cpp + GPT-SoVITS v2Pro"));

                canvas.save(path);
                qInfo().noquote() << "preview saved:" << path;
                QApplication::quit();
            });
        });
    });
}
