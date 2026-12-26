#include "AppController.h"
#include "AppLog.h"
#include "Config.h"
#include "CrashGuard.h"
#include "EchoCancel.h"
#include "LlmClient.h"
#include "MemoryStore.h"
#include "MemoryTools.h"
#include "SingleInstance.h"
#include "TtsClient.h"
#include "WavUtils.h"
#include "Theme.h"

#include <QApplication>
#include <QDir>
#include <QEventLoop>
#include <QFont>
#include <QFile>
#include <QIcon>
#include <QJsonDocument>
#include <QScreen>
#include <QTemporaryDir>
#include <QTextStream>
#include <QTimer>

#include <cmath>
#include <random>

extern "C" {
#include "speex/speex_resampler.h"
}

namespace {

// AEC 离线自检：拿真实合成音当"扬声器信号"，人为构造一路延迟 + 衰减 + 噪声的"麦克风信号"，
// 跑完整链路（32k→16k 重采样 → 延迟对齐 → 自适应滤波），统计 ERLE。
int runAecSelfTest(const QString& appDir, const QString& outPath)
{
    const QString refPath = qEnvironmentVariable("SORALIVE_AEC_REF",
                                                 QDir(appDir).absoluteFilePath(QStringLiteral("docs/selftest_tts.wav")));
    QFile f(refPath);
    if (!f.open(QIODevice::ReadOnly)) {
        QFile out(outPath);
        if (out.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QTextStream ts(&out);
            ts.setEncoding(QStringConverter::Utf8);
            ts << "FAIL\n参考音频读不到: " << refPath << "\n";
        }
        return 1;
    }
    const QByteArray wav = f.readAll();
    f.close();
    int rate = 32000, ch = 1, bits = 16, off = 44;
    if (!Wav::parse(wav, &rate, &ch, &bits, &off) || ch != 1 || bits != 16) {
        QFile out(outPath);
        if (out.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QTextStream ts(&out);
            ts.setEncoding(QStringConverter::Utf8);
            ts << "FAIL\n参考音频格式不支持（需 16bit 单声道）\n";
        }
        return 1;
    }
    QByteArray ref = wav.mid(off);
    ref.truncate(ref.size() & ~1);

    // 16k 参考：必须用与 EchoCancel 同一套 Speex 重采样器，
    // 否则"回声"和"参考"来自两条不同的重采样路径，等于人为制造失配
    auto to16k = [&](const QByteArray& src) {
        const int n = src.size() / 2;
        if (rate == 16000)
            return src;
        int err = 0;
        SpeexResamplerState* rs = speex_resampler_init(1, static_cast<spx_uint32_t>(rate), 16000, 4, &err);
        if (!rs)
            return QByteArray();
        QByteArray dst((int(qint64(n) * 16000 / rate) + 64) * 2, '\0');
        spx_uint32_t inLen = static_cast<spx_uint32_t>(n);
        spx_uint32_t outLen = static_cast<spx_uint32_t>(dst.size() / 2);
        speex_resampler_process_int(rs, 0, reinterpret_cast<const spx_int16_t*>(src.constData()), &inLen,
                                    reinterpret_cast<spx_int16_t*>(dst.data()), &outLen);
        dst.resize(int(outLen) * 2);
        speex_resampler_destroy(rs);
        return dst;
    };

    const int delayMs = qEnvironmentVariableIsSet("SORALIVE_AEC_DELAY")
                            ? qEnvironmentVariableIntValue("SORALIVE_AEC_DELAY")
                            : 120;
    const int noiseAmp = qEnvironmentVariableIsSet("SORALIVE_AEC_NOISE")
                             ? qEnvironmentVariableIntValue("SORALIVE_AEC_NOISE")
                             : 120; // 幅度（≈-49 dBFS）
    const double echoGain = qEnvironmentVariableIsSet("SORALIVE_AEC_GAIN")
                                ? qEnvironmentVariable("SORALIVE_AEC_GAIN").toDouble()
                                : 0.3;
    const int delaySamples = 16000 * delayMs / 1000;

    QByteArray ref16 = to16k(ref);
    QByteArray mic16(ref16.size() + delaySamples * 2 + 2, '\0');
    {
        auto* mp = reinterpret_cast<qint16*>(mic16.data());
        const auto* rp = reinterpret_cast<const qint16*>(ref16.constData());
        std::mt19937 rng(12345);
        std::uniform_real_distribution<double> nd(-1.0, 1.0);
        const int total = mic16.size() / 2;
        for (int i = 0; i < total; ++i) {
            const double echo = (i >= delaySamples) ? rp[i - delaySamples] * echoGain : 0.0;
            const double noise = nd(rng) * double(noiseAmp);
            const double v = echo + noise;
            mp[i] = static_cast<qint16>(std::clamp(v, -32768.0, 32767.0));
        }
    }

    EchoCancel aec;
    const bool denoise = qEnvironmentVariableIsSet("SORALIVE_AEC_DENOISE")
                             ? qEnvironmentVariableIntValue("SORALIVE_AEC_DENOISE") != 0
                             : true;
    if (!aec.init(16000, 20, 480, delayMs, denoise)) {
        QFile out(outPath);
        if (out.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QTextStream ts(&out);
            ts.setEncoding(QStringConverter::Utf8);
            ts << "FAIL\nAEC 初始化失败\n";
        }
        return 1;
    }

    const int blockMs = 100;
    const int refBlockBytes = rate * 2 * blockMs / 1000;   // 32k 每块
    const int micBlockBytes = 16000 * 2 * blockMs / 1000;  // 16k 每块

    QByteArray echoOut;
    double inSum = 0, outSum = 0;
    int blocks = 0;
    for (int pos = 0; pos + refBlockBytes <= ref.size(); pos += refBlockBytes) {
        aec.feedReference(ref.mid(pos, refBlockBytes), rate);
        const int micPos = pos / 2; // 16k 每块字节数正好是 32k 的一半
        if (micPos + micBlockBytes > mic16.size())
            break;
        const QByteArray o = aec.process(mic16.mid(micPos, micBlockBytes));
        if (o.isEmpty())
            continue;
        echoOut.append(o);
        // 前 1 s 是自适应收敛期，之后才计入
        if (blocks >= 10) {
            inSum += Wav::rms16(mic16.mid(micPos, micBlockBytes));
            outSum += Wav::rms16(o);
        }
        ++blocks;
    }

    const double erle = (inSum > 1e-9 && outSum > 1e-9) ? 20.0 * std::log10(inSum / outSum) : 0.0;

    QFile out(outPath);
    if (out.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QTextStream ts(&out);
        ts.setEncoding(QStringConverter::Utf8);
        ts << "OK\n"
           << "ref=" << refPath << "\n"
           << "ref_rate=" << rate << "\n"
           << "blocks=" << blocks << "\n"
           << "erle_db=" << QString::number(erle, 'f', 1) << "\n"
           << "aec_erle_db=" << QString::number(aec.erleDb(), 'f', 1) << "\n"
           << "filter_ms=480\ndelay_ms=" << delayMs << "\n"
           << "noise_amp=" << noiseAmp << "\n"
           << "echo_gain=" << echoGain << "\n";
    }
    return 0;
}

// 记忆模块离线自检：不依赖任何服务，验证存储 / 检索 / 遗忘 / 文本协议解析
int runMemorySelfTest(const QString& outPath)
{
    QTemporaryDir tmp;
    if (!tmp.isValid())
        return 1;

    MemoryConfig mc;
    mc.path = tmp.filePath(QStringLiteral("store.json"));
    MemoryStore store;
    store.configure(mc, tmp.path());
    store.load();

    QVector<QPair<QString, QString>> seeds = {
        {QStringLiteral("悠答应周末陪穹去买布丁"), QStringLiteral("约定 布丁")},
        {QStringLiteral("悠下周三要去医院复查牙齿"), QStringLiteral("身体 医院")},
        {QStringLiteral("穹讨厌下雨天，打雷会睡不着"), QStringLiteral("天气 睡眠")},
        {QStringLiteral("悠把客厅的空调调到了二十六度"), QStringLiteral("家务 空调")},
        {QStringLiteral("穹最近在玩一个叫《幻想星界》的游戏"), QStringLiteral("游戏")},
        {QStringLiteral("悠说这个月的房租已经交过了"), QStringLiteral("钱 房租")},
    };
    for (const auto& s : seeds)
        store.add(s.first, s.second.split(QChar(' '), Qt::SkipEmptyParts));

    // 重复写入同一条应该被去重合并（不同 id，但检索都会命中，用来观察是否互相挤占）
    store.add(QStringLiteral("悠答应周末陪穹去买布丁"), QStringList{QStringLiteral("约定")});

    QFile out(outPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text))
        return 1;
    QTextStream ts(&out);
    ts.setEncoding(QStringConverter::Utf8);
    ts << "OK\ncount=" << store.count() << "\n\n";

    const QStringList queries = {
        QStringLiteral("周末布丁的事你还记得吗"),
        QStringLiteral("我牙疼要去医院"),
        QStringLiteral("上次说的那个游戏叫什么"),
        QStringLiteral("房租交了吗"),
        QStringLiteral("完全无关的一句话——今天天气不错"), // 期望无命中
    };
    for (const QString& q : queries) {
        const QVector<MemoryItem> hits = store.search(q, 3);
        ts << "Q: " << q << "\n";
        if (hits.isEmpty())
            ts << "   (无命中)\n";
        for (const MemoryItem& it : hits)
            ts << "   - [" << it.id << "] " << it.text << "\n";
        ts << "\n";
    }

    // 文本协议解析
    const QStringList protos = {
        QStringLiteral("[[记住: 穹不喜欢吃青椒]]"),
        QStringLiteral("（她顿了一下）[[回忆: 布丁]]"),
        QStringLiteral("[[忘记：布丁]]"),
        QStringLiteral("……没有标记的普通回复。"),
    };
    for (const QString& p : protos) {
        const QVector<MemToolCall> calls = MemoryTools::parseTextProtocol(p);
        ts << "P: " << p << "\n";
        if (calls.isEmpty())
            ts << "   (不是协议)\n";
        for (const MemToolCall& c : calls) {
            ts << "   -> " << c.name << " "
               << QString::fromUtf8(QJsonDocument(c.args).toJson(QJsonDocument::Compact)) << "\n";
            ts << "      执行: " << MemoryTools::execute(&store, c, 3).replace(QChar('\n'), QStringLiteral(" / "))
               << "\n";
        }
        ts << "      剥离后: " << MemoryTools::stripProtocol(p) << "\n\n";
    }

    // 规则层
    struct RuleCase {
        QString text;
        bool expectSave;
        bool expectRecall;
    };
    const QVector<RuleCase> rules = {
        {QStringLiteral("记住，下周三我要去复查"), true, false},
        {QStringLiteral("帮我记一下：猫粮快没了"), true, false},
        {QStringLiteral("记住了，我对花粉过敏"), true, false},
        {QStringLiteral("你上次说的那个布丁呢"), false, true},
        {QStringLiteral("今天好累"), false, false},
        {QStringLiteral("(咳嗽)"), false, false},
    };
    for (const RuleCase& rc : rules) {
        QString payload;
        const bool isSave = MemoryTools::matchExplicitSave(rc.text, &payload);
        const bool isRecall = MemoryTools::looksLikeRecall(rc.text);
        const bool pass = (isSave == rc.expectSave) && (isRecall == rc.expectRecall);
        ts << (pass ? "PASS " : "FAIL ") << rc.text << "  save=" << isSave
           << (isSave ? "(" + payload + ")" : QString()) << " recall=" << isRecall << "\n";
    }

    ts << "\nplainList:\n" << store.toPlainList(20);
    return 0;
}

} // namespace

int main(int argc, char* argv[])

{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("SoraLive"));
    app.setApplicationDisplayName(QStringLiteral("SoraLive"));
    app.setOrganizationName(QStringLiteral("SoraLive"));
    app.setQuitOnLastWindowClosed(false);
    app.setFont(Theme::uiFont(13));

    const QString appDir = QCoreApplication::applicationDirPath();
    AppLog::install(appDir); // 先装日志，崩溃前的最后一行才有记录
    CrashGuard::install(appDir);

    QIcon icon(QDir(appDir).absoluteFilePath(QStringLiteral("assets/icon.png")));
    if (!icon.isNull())
        app.setWindowIcon(icon);

    // AEC 自检（离线，不需要声卡）
    if (qEnvironmentVariableIsSet("SORALIVE_AEC_TEST")) {
        const QString out = qEnvironmentVariable("SORALIVE_AEC_OUT",
                                                 QDir(appDir).absoluteFilePath(QStringLiteral("docs/aec_test.txt")));
        return runAecSelfTest(appDir, out);
    }

    // 记忆模块离线自检：不需要任何服务
    if (qEnvironmentVariableIsSet("SORALIVE_MEM_TEST")) {
        const QString out = qEnvironmentVariable("SORALIVE_MEM_OUT",
                                                 QDir(appDir).absoluteFilePath(QStringLiteral("docs/mem_test.txt")));
        return runMemorySelfTest(out);
    }

    // 自检模式：跑 LLM 链路（支持多轮、可选挂记忆），结果写文件，便于无人值守验证
    const QString say = qEnvironmentVariable("SORALIVE_SELFTEST");
    if (!say.isEmpty()) {
        Config cfg;
        const QString cfgPath = QDir(appDir).absoluteFilePath(QStringLiteral("config.json"));
        cfg.load(cfgPath);
        const QString backend = qEnvironmentVariable("SORALIVE_BACKEND");
        if (!backend.isEmpty())
            cfg.llm.backend = backend;

        auto* llm = new LlmClient(&app);
        llm->configure(cfg.llm);

        // 勾上记忆：可以指定独立库文件，避免把测试记忆写进正式库
        MemoryStore* mem = nullptr;
        if (qEnvironmentVariableIsSet("SORALIVE_SELFTEST_MEM")) {
            MemoryConfig mc = cfg.memory;
            const QString p = qEnvironmentVariable("SORALIVE_MEM_PATH");
            if (!p.isEmpty())
                mc.path = p;
            mem = new MemoryStore(&app);
            mem->configure(mc, appDir);
            mem->load();
            for (const QString& seed : qEnvironmentVariable("SORALIVE_MEM_SEED").split('|', Qt::SkipEmptyParts))
                mem->add(seed);
            llm->setMemory(mem, mc);
        }

        const QStringList turns = say.split(QChar(';'), Qt::SkipEmptyParts);
        const QString outPath = qEnvironmentVariable("SORALIVE_SELFTEST_OUT");
        QString report;
        QTextStream ts(&report);
        ts.setEncoding(QStringConverter::Utf8);

        bool anyFail = false;
        for (const QString& turn : turns) {
            QEventLoop loop;
            QString got;
            double tps = 0.0;
            QString toolLog;
            const int turnStartToolCount = 0;
            Q_UNUSED(turnStartToolCount)

            auto c1 = QObject::connect(llm, &LlmClient::finished, &app,
                                       [&got, &tps, &loop](const QString& full, double t) {
                                           got = full;
                                           tps = t;
                                           loop.quit();
                                       });
            auto c2 = QObject::connect(llm, &LlmClient::failed, &app, [&got, &loop](const QString& why) {
                got = QStringLiteral("<FAIL> ") + why;
                loop.quit();
            });
            auto c3 = QObject::connect(llm, &LlmClient::toolCalled, &app,
                                       [&toolLog](const QString& n, const QString& a, const QString& r,
                                                  const QString& src) {
                                           toolLog += QStringLiteral("   TOOL %1 %2 [%3] -> %4\n")
                                                          .arg(n, a, src,
                                                               r.left(120).replace(QChar('\n'),
                                                                                   QStringLiteral(" / ")));
                                       });
            auto c4 = QObject::connect(llm, &LlmClient::retracted, &app, [&toolLog]() {
                toolLog += QStringLiteral("   (上一轮输出已撤回)\n");
            });

            QTimer::singleShot(0, llm, [llm, turn]() { llm->send(turn); });
            QTimer::singleShot(120000, &loop, [&loop]() { loop.quit(); });
            loop.exec();

            QObject::disconnect(c1);
            QObject::disconnect(c2);
            QObject::disconnect(c3);
            QObject::disconnect(c4);

            if (got.isEmpty())
                got = QStringLiteral("<TIMEOUT>");
            if (got.startsWith(QStringLiteral("<FAIL>")) || got.startsWith(QStringLiteral("<TIMEOUT>")))
                anyFail = true;

            ts << "Q: " << turn << "\n";
            if (!toolLog.isEmpty())
                ts << toolLog;
            ts << "A: " << got << "\n";
            ts << "   tok/s=" << QString::number(tps, 'f', 1) << "\n\n";
        }

        ts << "---\nmem_count=" << (mem ? mem->count() : -1) << "\n";
        if (mem)
            ts << mem->toPlainList(20);

        QFile f(outPath);
        if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
            QTextStream o(&f);
            o.setEncoding(QStringConverter::Utf8);
            o << (anyFail ? "FAIL\n" : "OK\n") << report;
        }
        Q_UNUSED(cfgPath)
        app.quit();
        return 0;
    }

    // TTS 自检：把流式音频拼成 wav 落盘，验证解码 / 采样率 / 时长
    const QString ttsTest = qEnvironmentVariable("SORALIVE_TTS_TEST");
    if (!ttsTest.isEmpty()) {
        Config cfg;
        cfg.load(QDir(appDir).absoluteFilePath(QStringLiteral("config.json")));
        auto* tts = new TtsClient(&app);
        tts->configure(cfg.tts);
        auto* acc = new QByteArray();
        auto* rate = new int(32000);
        auto* chunks = new int(0);
        auto* done = new bool(false);
        const QString out = qEnvironmentVariable("SORALIVE_TTS_OUT");
        QObject::connect(tts, &TtsClient::audioChunk, &app, [acc, rate, chunks](const QByteArray& pcm, int r) {
            acc->append(pcm);
            *rate = r > 0 ? r : 32000;
            ++(*chunks);
        });
        QObject::connect(tts, &TtsClient::allDone, &app, [acc, rate, chunks, done, out, &app, tts]() {
            if (*done)
                return;
            *done = true;
            Wav::writeFile(out, *acc, *rate);
            QFile f(out + QStringLiteral(".txt"));
            if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
                QTextStream ts(&f);
                ts << "chunks=" << *chunks << "\nrate=" << *rate << "\nbytes=" << acc->size()
                   << "\nseconds=" << (acc->size() / 2.0 / *rate) << "\n";
            }
            tts->cancel();
            app.quit();
        });
        QObject::connect(tts, &TtsClient::failed, &app, [out, done, &app](const QString& why) {
            if (*done)
                return;
            *done = true;
            QFile f(out + QStringLiteral(".txt"));
            if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
                QTextStream ts(&f);
                ts << "FAIL\n" << why << "\n";
            }
            app.quit();
        });
        QTimer::singleShot(0, tts, [tts, ttsTest]() {
            tts->speak(ttsTest);
            tts->endOfUtterance();
        });
        QTimer::singleShot(60000, &app, [&app]() { app.quit(); });
        return app.exec();
    }

    // 单实例：必须在 AppController 构造之前判断。
    // 晚了的话第二个实例已经把 whisper / GPT-SoVITS 拉起来了（端口冲突、双份显存）。
    if (!SingleInstance::claim(QStringLiteral("SoraLive.DesktopPet"))) {
        // 已有实例在跑：已经通知它前置，这里安静退出
        return 0;
    }

    AppController controller;
    controller.initialize();

    // 主实例：收到第二个实例的唤醒请求时，把窗口提到最前
    SingleInstance::onActivate([&controller]() { controller.bringToFront(); });

    // 端到端联调：把一段 wav 当作"刚说完的一句话"喂进链路（必须 16k 单声道）
    const QString e2e = qEnvironmentVariable("SORALIVE_E2E");
    if (!e2e.isEmpty()) {
        // 服务冷启动（whisper 要加载 487MB 模型）时可以把注入推迟
        const int delayMs = qEnvironmentVariableIsSet("SORALIVE_E2E_DELAY")
                                ? qEnvironmentVariableIntValue("SORALIVE_E2E_DELAY")
                                : 2500;
        QTimer::singleShot(delayMs, &controller, [&controller, e2e]() {
            QFile f(e2e);
            if (!f.open(QIODevice::ReadOnly))
                return;
            const QByteArray wav = f.readAll();
            int rate = 16000, ch = 1, bits = 16, off = 44;
            if (!Wav::parse(wav, &rate, &ch, &bits, &off))
                return;
            QByteArray pcm = wav.mid(off);
            if (rate != 16000) {
                const int n = pcm.size() / 2;
                const auto* in = reinterpret_cast<const qint16*>(pcm.constData());
                const int outN = int(qint64(n) * 16000 / rate);
                QByteArray dst(outN * 2, '\0');
                auto* op = reinterpret_cast<qint16*>(dst.data());
                const double step = double(rate) / 16000.0;
                for (int i = 0; i < outN; ++i) {
                    const double pos = i * step;
                    const int i0 = int(pos);
                    const int i1 = std::min(n - 1, i0 + 1);
                    const double frac = pos - i0;
                    op[i] = static_cast<qint16>(in[i0] * (1 - frac) + in[i1] * frac);
                }
                pcm = dst;
            }
            controller.injectUtterance(pcm);
        });
        QTimer::singleShot(70000, &controller, []() { QApplication::quit(); });
    }

    // 文本注入：等价于打字说一句，可多句（分号分隔），用来测记忆这类跨轮行为
    const QString sayList = qEnvironmentVariable("SORALIVE_SAY");
    if (!sayList.isEmpty()) {
        const QStringList lines = sayList.split(QChar(';'), Qt::SkipEmptyParts);
        const int first = qEnvironmentVariableIsSet("SORALIVE_SAY_DELAY")
                              ? qEnvironmentVariableIntValue("SORALIVE_SAY_DELAY")
                              : 4000;
        const int gap = qEnvironmentVariableIsSet("SORALIVE_SAY_GAP")
                            ? qEnvironmentVariableIntValue("SORALIVE_SAY_GAP")
                            : 14000;
        for (int i = 0; i < lines.size(); ++i) {
            QTimer::singleShot(first + i * gap, &controller,
                               [&controller, line = lines.at(i)]() { controller.say(line); });
        }
        QTimer::singleShot(first + lines.size() * gap + 12000, &controller,
                           []() { QApplication::quit(); });
    }

    const QString preview = qEnvironmentVariable("SORALIVE_PREVIEW");
    if (!preview.isEmpty())
        QTimer::singleShot(900, &controller, [&controller, preview]() { controller.savePreview(preview); });

    // 联调：延迟打开环形菜单，用来核对层序（菜单不能被置顶的立绘盖住）。
    // 应用不在前台时 Qt::Popup 会立刻失焦关闭，所以用周期触发，方便外部采样。
    if (qEnvironmentVariableIsSet("SORALIVE_MENU_TEST")) {
        const int at = qMax(200, qEnvironmentVariableIntValue("SORALIVE_MENU_TEST"));
        auto* repeat = new QTimer(&controller);
        repeat->setInterval(at);
        QObject::connect(repeat, &QTimer::timeout, &controller, [&controller]() {
            controller.openMenuAtPet();
        });
        QTimer::singleShot(at, &controller, [repeat]() { repeat->start(); });
    }

    // 抓真实桌面（含窗口合成结果）：用来验证透明窗口 + GPU 后端的最终成像
    if (qEnvironmentVariableIsSet("SORALIVE_SCREEN_DUMP")) {
        const int delay = qEnvironmentVariableIntValue("SORALIVE_SCREEN_DUMP_DELAY");
        QTimer::singleShot(delay > 0 ? delay : 2500, &controller, []() {
            QScreen* scr = QGuiApplication::primaryScreen();
            if (!scr)
                return;
            const QImage shot = scr->grabWindow(0).toImage();
            const QString path = qEnvironmentVariable("SORALIVE_SCREEN_DUMP");
            shot.save(path);
            qInfo("SCREEN-DUMP: %dx%d -> %s (dpr=%.2f)", shot.width(), shot.height(),
                  qPrintable(path), shot.devicePixelRatio());
        });
    }

    // 无人值守稳定性测试：跑满指定秒数后自动退出
    if (qEnvironmentVariableIsSet("SORALIVE_AUTOQUIT")) {
        const int secs = qMax(5, qEnvironmentVariableIntValue("SORALIVE_AUTOQUIT"));
        QTimer::singleShot(secs * 1000, &controller, []() { QCoreApplication::quit(); });
    }

    return app.exec();
}
