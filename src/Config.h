#pragma once

#include <QJsonObject>
#include <QPoint>
#include <QString>
#include <QVector>

struct LlmConfig {
    QString backend = QStringLiteral("llamacpp"); // llamacpp | ollama
    QString baseUrl = QStringLiteral("http://127.0.0.1:8080");
    QString ollamaUrl = QStringLiteral("http://127.0.0.1:11434");
    QString ollamaModel = QStringLiteral("sora-v51");
    QString serverExe;                                   // llama-server.exe
    QString ggufPath = QStringLiteral("runtime/models/sora-v51-q5_k_m.gguf");
    bool autoStart = true;                               // 自动拉起 llama-server
    QString extraArgs;
    QString systemPrompt;
    QString userPrefix = QStringLiteral("悠：");
    double temperature = 0.7;
    double topP = 0.9;
    int topK = 40;
    double repeatPenalty = 1.1;
    int numCtx = 4096;
    int maxTokens = 224;
    int historyTurns = 8;
    // ollama 默认只把部分层放上 GPU（8 GB 卡上实测 21 tok/s）；
    // 显式给满能到 60+ tok/s。只有当显存真不够（和 TTS 抢）时才需要调小。
    int numGpu = 99;
};

struct AsrConfig {
    QString baseUrl = QStringLiteral("http://127.0.0.1:8081");
    QString serverExe;                                   // whisper-server.exe
    QString modelPath = QStringLiteral("runtime/models/ggml-small.bin");
    bool autoStart = true;
    QString language = QStringLiteral("zh");
    QString extraArgs;
    double vadThreshold = 0.018;
    int silenceMs = 650;
    // 450ms：桌面环境里 300ms 级的脉冲噪声（关门、碰桌子）太容易混进来，
    // 280ms 时实测会被误判成一句话
    int minSpeechMs = 450;
    int maxUtteranceMs = 15000;
    bool alwaysListen = true;
};

// SpeexDSP 回声消除
struct AecConfig {
    bool enabled = true;
    int filterMs = 480;      // 自适应滤波器长度（覆盖扬声器→麦克风的往返延迟）
    int delayMs = 120;       // 参考信号补偿延迟（播放缓冲 + 设备延迟）
    bool denoise = true;     // 附带做 speex 噪声抑制
    bool bargeInWhileSpeaking = true; // 说话时仍允许打断（靠 AEC 压住自激）
};

struct TtsConfig {
    bool enabled = true;
    QString protocol = QStringLiteral("gptsovits"); // gptsovits | gsv-lite
    QString baseUrl = QStringLiteral("http://127.0.0.1:9880");
    QString endpoint;                                // 空则按协议默认
    // GPT-SoVITS（sora v2Pro）
    QString refAudio = QStringLiteral("runtime/tts/ref/sora_ref.wav");
    QString promptText = QStringLiteral("終わりにする、この関係を");
    QString promptLang = QStringLiteral("ja");
    QString textLang = QStringLiteral("zh");
    int sampleRate = 32000;
    QString pcmFormat = QStringLiteral("s16le");     // s16le | f32le
    int streamingMode = 3;                           // 0 关 / 1 分段 / 2 流式 / 3 定长流式
    int minChunkLength = 16;
    int topK = 15;
    double topP = 1.0;
    // GSV-TTS-Lite（保留兼容）
    QString speakerAudio;
    QString promptAudio;
    double speed = 1.0;
    double temperature = 1.0;
    int streamChunk = 25;
    int overlapLen = 2;
    bool autoStart = true;
    QString pythonExe = QStringLiteral("python");
    QString apiDir;                                  // GPT-SoVITS 根目录
    QString apiScript = QStringLiteral("api_v2.py");
    QString configYaml;                              // tts_infer_sora.yaml
    // cuda | cpu。8 GB 显存上 TTS 常驻要吃掉 2.2 GB，会把 ollama 挤到分页
    // （实测 62 tok/s → 4.7 tok/s）；TTS 走 CPU 只慢 1 秒左右，LLM 却能满速。
    QString device = QStringLiteral("cpu");
    QString extraEnv;
};

// 长期记忆
struct MemoryConfig {
    bool enabled = true;
    QString path = QStringLiteral("memory/store.json");
    int maxItems = 500;        // 超过后淘汰最久没被用到的
    int indexItems = 12;       // 注入 system prompt 的记忆索引条数（0 = 不给索引，只靠检索）
    int searchLimit = 4;       // 每次检索返回条数
    bool autoSaveExplicit = true; // 用户说「记住 …」时客户端直接落库，不等模型
    bool autoRecall = true;       // 用户提到「上次 / 之前」时客户端先检索一轮
    int toolRounds = 2;           // 一次对话里最多允许几轮工具往返
};

struct UiConfig {
    QString avatar = QStringLiteral("assets/sora_placeholder.png");
    int petHeight = 480;
    int petMinHeight = 220;   // 尺寸滑杆下限
    int petMaxHeight = 1000;  // 尺寸滑杆上限
    double opacity = 1.0;
    double volume = 0.9;
    bool alwaysOnTop = true;
    bool clickThroughTransparent = true;
    bool idleAnimation = false; // 已移除伪 Live2D 动画，保留开关位但默认关
    bool muteWhileSpeaking = true;
    QPoint pos{-1, -1};
    QString hotkeyTalk = QStringLiteral("Ctrl+Alt+M");
    QString hotkeyToggle = QStringLiteral("Ctrl+Alt+H");
    QString hotkeyDashboard = QStringLiteral("Ctrl+Alt+D");
    int bubbleMs = 7000;
};

struct MetricsConfig {
    int intervalMs = 1200;
    QString nvidiaSmi = QStringLiteral("nvidia-smi");
};

class Config {
public:
    LlmConfig llm;
    AsrConfig asr;
    AecConfig aec;
    MemoryConfig memory;
    TtsConfig tts;
    UiConfig ui;
    MetricsConfig metrics;

    static QString defaultSystemPrompt();

    QString filePath() const { return m_path; }
    void setFilePath(const QString& p) { m_path = p; }

    bool load(const QString& path);
    bool save() const;
    void resetToDefaults();

private:
    QString m_path;
};
