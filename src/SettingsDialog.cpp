#include "SettingsDialog.h"

#include "Theme.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QUrl>

#include <cmath>

namespace {

QPushButton* browseButton(const QString& title, QLineEdit* target, bool dir)
{
    auto* b = new QPushButton(QStringLiteral("浏览…"));
    b->setFixedWidth(66);
    QObject::connect(b, &QPushButton::clicked, target, [target, title, dir]() {
        const QString cur = target->text();
        const QString p = dir ? QFileDialog::getExistingDirectory(target, title, cur)
                              : QFileDialog::getOpenFileName(target, title, cur);
        if (!p.isEmpty())
            target->setText(p);
    });
    return b;
}

QWidget* pathRow(QLineEdit* edit, const QString& title, bool dir)
{
    auto* w = new QWidget();
    auto* l = new QHBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(6);
    l->addWidget(edit, 1);
    l->addWidget(browseButton(title, edit, dir));
    return w;
}

QLabel* hint(const QString& text)
{
    auto* l = new QLabel(text);
    l->setObjectName(QStringLiteral("hint"));
    l->setWordWrap(true);
    QFont f = l->font();
    f.setPixelSize(11);
    l->setFont(f);
    return l;
}

} // namespace

SettingsDialog::SettingsDialog(const Config& cfg, QWidget* parent) : QDialog(parent), m_cfg(cfg)
{
    setWindowTitle(QStringLiteral("SoraLive · 设置"));
    setStyleSheet(Theme::dialogStyle());
    setMinimumSize(780, 660);
    resize(800, 690);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(18, 16, 18, 14);
    root->setSpacing(12);

    auto* title = new QLabel(QStringLiteral("连接与参数"));
    title->setFont(Theme::uiFont(17, true));
    root->addWidget(title);

    auto* tabs = new QTabWidget();
    tabs->addTab(buildModelTab(), QStringLiteral("模型"));
    tabs->addTab(buildVoiceTab(), QStringLiteral("语音"));
    tabs->addTab(buildUiTab(), QStringLiteral("形象与交互"));
    tabs->addTab(buildAboutTab(), QStringLiteral("关于"));
    root->addWidget(tabs, 1);

    auto* bottom = new QHBoxLayout();
    auto* reset = new QPushButton(QStringLiteral("恢复默认"));
    auto* cancel = new QPushButton(QStringLiteral("取消"));
    auto* save = new QPushButton(QStringLiteral("保存并应用"));
    save->setObjectName(QStringLiteral("primary"));
    bottom->addWidget(reset);
    bottom->addStretch(1);
    bottom->addWidget(cancel);
    bottom->addWidget(save);
    root->addLayout(bottom);

    connect(reset, &QPushButton::clicked, this, [this]() {
        m_cfg.resetToDefaults();
        loadFromConfig();
    });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(save, &QPushButton::clicked, this, &SettingsDialog::accept);

    loadFromConfig();
}

QWidget* SettingsDialog::buildModelTab()
{
    auto* scroll = new QScrollArea();
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* page = new QWidget();
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(14, 14, 14, 14);
    v->setSpacing(12);

    auto* g1 = new QGroupBox(QStringLiteral("推理后端"));
    auto* f1 = new QFormLayout(g1);
    f1->setLabelAlignment(Qt::AlignRight);
    f1->setSpacing(8);

    m_backend = new QComboBox();
    m_backend->addItem(QStringLiteral("llama.cpp（llama-server）"), QStringLiteral("llamacpp"));
    m_backend->addItem(QStringLiteral("Ollama（回退 / 对照）"), QStringLiteral("ollama"));
    f1->addRow(QStringLiteral("后端"), m_backend);

    m_llamaUrl = new QLineEdit();
    auto* test1 = new QPushButton(QStringLiteral("测试"));
    test1->setFixedWidth(56);
    auto* urlRow1 = new QWidget();
    auto* h1 = new QHBoxLayout(urlRow1);
    h1->setContentsMargins(0, 0, 0, 0);
    h1->addWidget(m_llamaUrl, 1);
    h1->addWidget(test1);
    f1->addRow(QStringLiteral("llama-server 地址"), urlRow1);

    m_ollamaUrl = new QLineEdit();
    f1->addRow(QStringLiteral("Ollama 地址"), m_ollamaUrl);
    m_ollamaModel = new QLineEdit();
    f1->addRow(QStringLiteral("Ollama 模型名"), m_ollamaModel);

    m_serverExe = new QLineEdit();
    f1->addRow(QStringLiteral("llama-server.exe"), pathRow(m_serverExe, QStringLiteral("选择 llama-server.exe"), false));
    m_ggufPath = new QLineEdit();
    f1->addRow(QStringLiteral("GGUF 模型"), pathRow(m_ggufPath, QStringLiteral("选择 GGUF"), false));
    m_llmAuto = new QCheckBox(QStringLiteral("启动时自动拉起 llama-server"));
    f1->addRow(QString(), m_llmAuto);

    auto* st1 = new QLabel(QStringLiteral("未测试"));
    st1->setObjectName(QStringLiteral("hint"));
    f1->addRow(QString(), st1);
    connect(test1, &QPushButton::clicked, this, [this, st1]() {
        m_cfg.llm.baseUrl = m_llamaUrl->text().trimmed();
        testUrl(m_cfg.llm.baseUrl + QStringLiteral("/health"), st1);
    });
    v->addWidget(g1);

    auto* g2 = new QGroupBox(QStringLiteral("采样参数（sora-v51 调优值）"));
    auto* f2 = new QFormLayout(g2);
    f2->setLabelAlignment(Qt::AlignRight);
    m_numCtx = new QSpinBox();
    m_numCtx->setRange(512, 32768);
    m_numCtx->setSingleStep(512);
    f2->addRow(QStringLiteral("上下文 num_ctx"), m_numCtx);
    m_maxTokens = new QSpinBox();
    m_maxTokens->setRange(32, 1024);
    f2->addRow(QStringLiteral("最大生成 num_predict"), m_maxTokens);
    m_temp = new QDoubleSpinBox();
    m_temp->setRange(0.0, 1.5);
    m_temp->setSingleStep(0.05);
    m_temp->setDecimals(2);
    f2->addRow(QStringLiteral("temperature"), m_temp);
    m_topP = new QDoubleSpinBox();
    m_topP->setRange(0.1, 1.0);
    m_topP->setSingleStep(0.05);
    m_topP->setDecimals(2);
    f2->addRow(QStringLiteral("top_p"), m_topP);
    m_topK = new QSpinBox();
    m_topK->setRange(1, 100);
    f2->addRow(QStringLiteral("top_k"), m_topK);
    m_history = new QSpinBox();
    m_history->setRange(0, 30);
    f2->addRow(QStringLiteral("保留对话轮数"), m_history);
    m_prefix = new QLineEdit();
    f2->addRow(QStringLiteral("用户消息前缀"), m_prefix);
    f2->addRow(QString(), hint(QStringLiteral(
                                  "微调时 human 轮全部带「悠：」前缀，不加模型会把悠当成第三人称。"
                                  "改前缀会显著影响人设稳定性。")));
    v->addWidget(g2);

    auto* g3 = new QGroupBox(QStringLiteral("System 人设（必须与训练时逐字一致）"));
    auto* f3 = new QVBoxLayout(g3);
    m_system = new QPlainTextEdit();
    m_system->setMinimumHeight(170);
    f3->addWidget(m_system);
    f3->addWidget(hint(QStringLiteral("留空会自动回填训练用的人设。Qwen2.5 模板在没有 system 时会注入 "
                                      "「You are Qwen…」，模型会立刻退回基座人格。")));
    v->addWidget(g3);
    v->addStretch(1);

    scroll->setWidget(page);
    return scroll;
}

QWidget* SettingsDialog::buildVoiceTab()
{
    auto* scroll = new QScrollArea();
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* page = new QWidget();
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(14, 14, 14, 14);
    v->setSpacing(12);

    // ---------------------------------------------------------------- ASR
    auto* g1 = new QGroupBox(QStringLiteral("语音识别（whisper.cpp）"));
    auto* f1 = new QFormLayout(g1);
    f1->setLabelAlignment(Qt::AlignRight);
    m_asrUrl = new QLineEdit();
    auto* testA = new QPushButton(QStringLiteral("测试"));
    testA->setFixedWidth(56);
    auto* r1 = new QWidget();
    auto* h1 = new QHBoxLayout(r1);
    h1->setContentsMargins(0, 0, 0, 0);
    h1->addWidget(m_asrUrl, 1);
    h1->addWidget(testA);
    f1->addRow(QStringLiteral("whisper-server 地址"), r1);
    auto* stA = new QLabel();
    stA->setObjectName(QStringLiteral("hint"));
    f1->addRow(QString(), stA);
    connect(testA, &QPushButton::clicked, this, [this, stA]() { testUrl(m_asrUrl->text().trimmed() + QStringLiteral("/"), stA); });

    m_whisperExe = new QLineEdit();
    f1->addRow(QStringLiteral("whisper-server.exe"), pathRow(m_whisperExe, QStringLiteral("选择 whisper-server.exe"), false));
    m_whisperModel = new QLineEdit();
    f1->addRow(QStringLiteral("ggml 模型"), pathRow(m_whisperModel, QStringLiteral("选择 ggml-*.bin"), false));
    m_asrLang = new QComboBox();
    m_asrLang->addItem(QStringLiteral("中文"), QStringLiteral("zh"));
    m_asrLang->addItem(QStringLiteral("自动"), QStringLiteral("auto"));
    m_asrLang->addItem(QStringLiteral("日语"), QStringLiteral("ja"));
    m_asrLang->addItem(QStringLiteral("英语"), QStringLiteral("en"));
    f1->addRow(QStringLiteral("语言"), m_asrLang);
    m_vad = new QDoubleSpinBox();
    m_vad->setRange(0.002, 0.2);
    m_vad->setSingleStep(0.002);
    m_vad->setDecimals(3);
    f1->addRow(QStringLiteral("VAD 阈值"), m_vad);
    m_silence = new QSpinBox();
    m_silence->setRange(200, 3000);
    m_silence->setSingleStep(50);
    f1->addRow(QStringLiteral("静音断句 (ms)"), m_silence);
    m_asrAuto = new QCheckBox(QStringLiteral("自动拉起 whisper-server"));
    f1->addRow(QString(), m_asrAuto);
    m_alwaysListen = new QCheckBox(QStringLiteral("默认常听（说话即触发）"));
    f1->addRow(QString(), m_alwaysListen);
    v->addWidget(g1);

    // ---------------------------------------------------------------- AEC
    auto* gA = new QGroupBox(QStringLiteral("回声消除（SpeexDSP）"));
    auto* fA = new QFormLayout(gA);
    fA->setLabelAlignment(Qt::AlignRight);
    m_aecEnabled = new QCheckBox(QStringLiteral("启用 AEC"));
    fA->addRow(QString(), m_aecEnabled);
    m_aecFilter = new QSpinBox();
    m_aecFilter->setRange(60, 1200);
    m_aecFilter->setSingleStep(20);
    m_aecFilter->setSuffix(QStringLiteral(" ms"));
    fA->addRow(QStringLiteral("自适应滤波器长度"), m_aecFilter);
    m_aecDelay = new QSpinBox();
    m_aecDelay->setRange(0, 600);
    m_aecDelay->setSingleStep(10);
    m_aecDelay->setSuffix(QStringLiteral(" ms"));
    fA->addRow(QStringLiteral("参考信号补偿延迟"), m_aecDelay);
    m_aecDenoise = new QCheckBox(QStringLiteral("附带噪声抑制"));
    fA->addRow(QString(), m_aecDenoise);
    m_aecBargeIn = new QCheckBox(QStringLiteral("自己说话时也允许被打断（靠 AEC 压住自激）"));
    fA->addRow(QString(), m_aecBargeIn);
    fA->addRow(QString(), hint(QStringLiteral(
                                  "滤波器长度要盖住「扬声器 → 空气 → 麦克风」的往返延迟，笔记本外放建议 400~600 ms；"
                                  "戴耳机可降到 200 ms。参考延迟跟着播放缓冲走，播放卡顿时调大。")));
    v->addWidget(gA);

    // ---------------------------------------------------------------- TTS
    auto* g2 = new QGroupBox(QStringLiteral("语音合成（GPT-SoVITS · 穹 sora v2Pro）"));
    auto* f2 = new QFormLayout(g2);
    f2->setLabelAlignment(Qt::AlignRight);
    m_ttsEnabled = new QCheckBox(QStringLiteral("启用语音合成"));
    f2->addRow(QString(), m_ttsEnabled);
    m_ttsProtocol = new QComboBox();
    m_ttsProtocol->addItem(QStringLiteral("GPT-SoVITS（api_v2 /tts）"), QStringLiteral("gptsovits"));
    m_ttsProtocol->addItem(QStringLiteral("GSV-TTS-Lite（/tts/stream）"), QStringLiteral("gsv-lite"));
    f2->addRow(QStringLiteral("协议"), m_ttsProtocol);
    m_ttsUrl = new QLineEdit();
    auto* testT = new QPushButton(QStringLiteral("测试"));
    testT->setFixedWidth(56);
    auto* r2 = new QWidget();
    auto* h2 = new QHBoxLayout(r2);
    h2->setContentsMargins(0, 0, 0, 0);
    h2->addWidget(m_ttsUrl, 1);
    h2->addWidget(testT);
    f2->addRow(QStringLiteral("TTS 地址"), r2);
    auto* stT = new QLabel();
    stT->setObjectName(QStringLiteral("hint"));
    f2->addRow(QString(), stT);
    connect(testT, &QPushButton::clicked, this, [this, stT]() { testUrl(m_ttsUrl->text().trimmed() + QStringLiteral("/docs"), stT); });

    m_refAudio = new QLineEdit();
    f2->addRow(QStringLiteral("参考音频"), pathRow(m_refAudio, QStringLiteral("选择参考音频"), false));
    m_promptText = new QLineEdit();
    m_promptText->setPlaceholderText(QStringLiteral("参考音频里说的那句原文"));
    f2->addRow(QStringLiteral("参考音频文本"), m_promptText);
    m_promptLang = new QComboBox();
    m_promptLang->addItem(QStringLiteral("日语"), QStringLiteral("ja"));
    m_promptLang->addItem(QStringLiteral("中文"), QStringLiteral("zh"));
    m_promptLang->addItem(QStringLiteral("英语"), QStringLiteral("en"));
    f2->addRow(QStringLiteral("参考音频语言"), m_promptLang);
    m_textLang = new QComboBox();
    m_textLang->addItem(QStringLiteral("中文"), QStringLiteral("zh"));
    m_textLang->addItem(QStringLiteral("日语"), QStringLiteral("ja"));
    m_textLang->addItem(QStringLiteral("中英混合"), QStringLiteral("auto"));
    f2->addRow(QStringLiteral("合成语言"), m_textLang);

    m_streamMode = new QSpinBox();
    m_streamMode->setRange(0, 3);
    f2->addRow(QStringLiteral("流式模式（0-3）"), m_streamMode);
    m_sampleRate = new QSpinBox();
    m_sampleRate->setRange(8000, 48000);
    m_sampleRate->setSingleStep(1000);
    f2->addRow(QStringLiteral("输出采样率"), m_sampleRate);
    m_pcmFormat = new QComboBox();
    m_pcmFormat->addItem(QStringLiteral("16bit 整数"), QStringLiteral("s16le"));
    m_pcmFormat->addItem(QStringLiteral("32bit 浮点"), QStringLiteral("f32le"));
    f2->addRow(QStringLiteral("PCM 格式"), m_pcmFormat);
    m_ttsTopK = new QSpinBox();
    m_ttsTopK->setRange(1, 100);
    f2->addRow(QStringLiteral("top_k"), m_ttsTopK);
    m_ttsTemp = new QDoubleSpinBox();
    m_ttsTemp->setRange(0.1, 1.5);
    m_ttsTemp->setSingleStep(0.05);
    m_ttsTemp->setDecimals(2);
    f2->addRow(QStringLiteral("temperature"), m_ttsTemp);
    m_ttsSpeed = new QDoubleSpinBox();
    m_ttsSpeed->setRange(0.6, 1.6);
    m_ttsSpeed->setSingleStep(0.05);
    m_ttsSpeed->setDecimals(2);
    f2->addRow(QStringLiteral("语速"), m_ttsSpeed);

    m_pythonExe = new QLineEdit();
    f2->addRow(QStringLiteral("Python 可执行"), pathRow(m_pythonExe, QStringLiteral("选择 python.exe"), false));
    m_apiDir = new QLineEdit();
    f2->addRow(QStringLiteral("GPT-SoVITS 目录"), pathRow(m_apiDir, QStringLiteral("选择 GPT-SoVITS 根目录"), true));
    m_configYaml = new QLineEdit();
    f2->addRow(QStringLiteral("推理配置 yaml"), pathRow(m_configYaml, QStringLiteral("选择 tts_infer_sora.yaml"), false));
    m_ttsAuto = new QCheckBox(QStringLiteral("自动拉起 TTS 服务"));
    f2->addRow(QString(), m_ttsAuto);
    f2->addRow(QString(), hint(QStringLiteral(
                                  "GPT-SoVITS 首次启动要加载 BERT/HuBERT 与 v2Pro 权重，约 15~30 s；"
                                  "期间桌宠会先不发声，就绪后自动接上。")));
    v->addWidget(g2);
    v->addStretch(1);

    scroll->setWidget(page);
    return scroll;
}

QWidget* SettingsDialog::buildUiTab()
{
    auto* page = new QWidget();
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(14, 14, 14, 14);
    v->setSpacing(12);

    auto* g1 = new QGroupBox(QStringLiteral("形象"));
    auto* f1 = new QFormLayout(g1);
    f1->setLabelAlignment(Qt::AlignRight);
    m_avatar = new QLineEdit();
    f1->addRow(QStringLiteral("立绘 / Live2D"), pathRow(m_avatar, QStringLiteral("选择立绘"), false));
    auto* pick = new QPushButton(QStringLiteral("打开形象选择器"));
    f1->addRow(QString(), pick);
    connect(pick, &QPushButton::clicked, this, &SettingsDialog::avatarPickRequested);

    // ---- 尺寸：滑杆 + 数字框 + 百分比，拖动即时预览
    m_petHeight = new QSlider(Qt::Horizontal);
    m_petHeight->setRange(m_cfg.ui.petMinHeight, m_cfg.ui.petMaxHeight);
    m_petHeight->setSingleStep(4);
    m_petHeight->setPageStep(40);
    m_petHeightSpin = new QSpinBox();
    m_petHeightSpin->setRange(m_cfg.ui.petMinHeight, m_cfg.ui.petMaxHeight);
    m_petHeightSpin->setSuffix(QStringLiteral(" px"));
    m_petHeightSpin->setFixedWidth(92);
    m_petHeightPct = new QLabel(QStringLiteral("100%"));
    m_petHeightPct->setObjectName(QStringLiteral("hint"));
    m_petHeightPct->setFixedWidth(52);

    auto* sizeRow = new QWidget();
    auto* hs = new QHBoxLayout(sizeRow);
    hs->setContentsMargins(0, 0, 0, 0);
    hs->setSpacing(8);
    hs->addWidget(m_petHeight, 1);
    hs->addWidget(m_petHeightSpin);
    hs->addWidget(m_petHeightPct);
    f1->addRow(QStringLiteral("桌宠大小"), sizeRow);

    auto* sizeBtns = new QWidget();
    auto* hb = new QHBoxLayout(sizeBtns);
    hb->setContentsMargins(0, 0, 0, 0);
    hb->setSpacing(6);
    for (int h : {320, 480, 640, 800}) {
        auto* b = new QPushButton(QStringLiteral("%1 px").arg(h));
        b->setProperty("h", h);
        connect(b, &QPushButton::clicked, this, [this, h]() {
            m_petHeight->setValue(h);
            m_petHeightSpin->setValue(h);
        });
        hb->addWidget(b);
    }
    hb->addStretch(1);
    f1->addRow(QString(), sizeBtns);
    f1->addRow(QString(), hint(QStringLiteral(
                                  "拖动即实时改变桌面上的桌宠大小，保存后写入 config.json；"
                                  "也可以直接在桌宠上滚轮缩放。")));

    m_opacity = new QSlider(Qt::Horizontal);
    m_opacity->setRange(30, 100);
    f1->addRow(QStringLiteral("不透明度 (%)"), m_opacity);
    m_volume = new QSlider(Qt::Horizontal);
    m_volume->setRange(0, 100);
    f1->addRow(QStringLiteral("音量 (%)"), m_volume);
    v->addWidget(g1);

    auto* g2 = new QGroupBox(QStringLiteral("行为"));
    auto* f2 = new QFormLayout(g2);
    f2->setLabelAlignment(Qt::AlignRight);
    m_alwaysOnTop = new QCheckBox(QStringLiteral("始终保持在最前层（所有窗口）"));
    m_alwaysOnTop->setToolTip(QStringLiteral("桌宠、气泡、仪表盘、设置窗口一起压到最前；\n"
                                            "关闭后按普通窗口参与层叠。"));
    f2->addRow(QString(), m_alwaysOnTop);
    m_clickThrough = new QCheckBox(QStringLiteral("透明区域点击穿透"));
    f2->addRow(QString(), m_clickThrough);
    m_muteSpeaking = new QCheckBox(QStringLiteral("说话时暂停拾音（未启用 AEC 时生效）"));
    f2->addRow(QString(), m_muteSpeaking);
    m_hotkeyTalk = new QLineEdit();
    f2->addRow(QStringLiteral("语音开关热键"), m_hotkeyTalk);
    m_hotkeyToggle = new QLineEdit();
    f2->addRow(QStringLiteral("显示/隐藏热键"), m_hotkeyToggle);
    m_hotkeyDash = new QLineEdit();
    f2->addRow(QStringLiteral("仪表盘热键"), m_hotkeyDash);
    f2->addRow(QString(), hint(QStringLiteral("格式示例：Ctrl+Alt+M；留空表示不注册。")));
    v->addWidget(g2);

    auto* g3 = new QGroupBox(QStringLiteral("记忆（长期）"));
    auto* f3 = new QFormLayout(g3);
    f3->setLabelAlignment(Qt::AlignRight);
    m_memEnabled = new QCheckBox(QStringLiteral("启用记忆笔记"));
    m_memEnabled->setToolTip(QStringLiteral("说着「记住 …」会自动写进本地 memory/store.json；\n"
                                            "提到以前的事会先检索再回话。模型不支持工具调用时走文本协议。"));
    f3->addRow(QString(), m_memEnabled);
    m_memIndex = new QSpinBox();
    m_memIndex->setRange(0, 30);
    m_memIndex->setToolTip(QStringLiteral("每轮把多少条记忆摘要塞进 system prompt。\n"
                                          "0 表示完全依赖检索；条数越多越慢也越容易跑题。"));
    f3->addRow(QStringLiteral("注入索引条数"), m_memIndex);
    m_memSearch = new QSpinBox();
    m_memSearch->setRange(1, 8);
    m_memSearch->setToolTip(QStringLiteral("每次检索最多返回几条。"));
    f3->addRow(QStringLiteral("检索返回条数"), m_memSearch);
    auto* openMem = new QPushButton(QStringLiteral("打开记忆笔记…"));
    connect(openMem, &QPushButton::clicked, this, [this]() { emit openMemoryRequested(); });
    f3->addRow(QString(), openMem);
    f3->addRow(QString(), hint(QStringLiteral("记忆存在程序目录的 memory/store.json，可以直接编辑或备份。")));
    v->addWidget(g3);
    v->addStretch(1);

    // 尺寸滑杆联动
    auto apply = [this](int h, bool fromSlider) {
        m_petHeightPct->setText(QStringLiteral("%1%").arg(int(std::lround(h * 100.0 / 480.0))));
        if (fromSlider) {
            QSignalBlocker b(m_petHeightSpin);
            m_petHeightSpin->setValue(h);
        } else {
            QSignalBlocker b(m_petHeight);
            m_petHeight->setValue(h);
        }
        emit sizePreview(h);
    };
    connect(m_petHeight, &QSlider::valueChanged, this, [apply](int h) { apply(h, true); });
    connect(m_petHeightSpin, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [apply](int h) { apply(h, false); });

    return page;
}

QWidget* SettingsDialog::buildAboutTab()
{
    auto* page = new QWidget();
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(18, 18, 18, 18);
    v->setSpacing(10);

    auto* t = new QLabel(QStringLiteral("SoraLive · 0.2.0"));
    t->setFont(Theme::uiFont(18, true));
    v->addWidget(t);
    v->addWidget(hint(QStringLiteral(
        "桌面实时语音对话：llama.cpp 部署 sora-v51 + whisper.cpp ASR + GPT-SoVITS（穹 sora v2Pro）流式合成，"
        "Qt6 悬浮桌宠界面，SpeexDSP 回声消除支持边说话边打断。")));
    v->addSpacing(8);
    v->addWidget(hint(QStringLiteral("模型：sora-v51 Q5_K_M  /  ChatML  /  温度 0.7  /  num_ctx 4096  /  stop <|im_end|>")));
    v->addWidget(hint(QStringLiteral("音色：GPT-SoVITS v2Pro e10（918 条 66.9 min 日语语料训练），参考音 4.0 s")));
    v->addWidget(hint(QStringLiteral("链路：16 kHz 采集 → SpeexDSP AEC → VAD → whisper → LLM → /tts → 32 kHz 播放")));
    v->addSpacing(8);
    v->addWidget(hint(QStringLiteral("配置文件：config.json（与 exe 同目录）\n日志：logs/sora-live.log\n崩溃记录：logs/crash.log")));
    v->addStretch(1);
    return page;
}

void SettingsDialog::loadFromConfig()
{
    m_backend->setCurrentIndex(std::max(0, m_backend->findData(m_cfg.llm.backend)));
    m_llamaUrl->setText(m_cfg.llm.baseUrl);
    m_ollamaUrl->setText(m_cfg.llm.ollamaUrl);
    m_ollamaModel->setText(m_cfg.llm.ollamaModel);
    m_serverExe->setText(m_cfg.llm.serverExe);
    m_ggufPath->setText(m_cfg.llm.ggufPath);
    m_llmAuto->setChecked(m_cfg.llm.autoStart);
    m_numCtx->setValue(m_cfg.llm.numCtx);
    m_maxTokens->setValue(m_cfg.llm.maxTokens);
    m_temp->setValue(m_cfg.llm.temperature);
    m_topP->setValue(m_cfg.llm.topP);
    m_topK->setValue(m_cfg.llm.topK);
    m_history->setValue(m_cfg.llm.historyTurns);
    m_prefix->setText(m_cfg.llm.userPrefix);
    m_system->setPlainText(m_cfg.llm.systemPrompt);

    m_asrUrl->setText(m_cfg.asr.baseUrl);
    m_whisperExe->setText(m_cfg.asr.serverExe);
    m_whisperModel->setText(m_cfg.asr.modelPath);
    m_asrLang->setCurrentIndex(std::max(0, m_asrLang->findData(m_cfg.asr.language)));
    m_vad->setValue(m_cfg.asr.vadThreshold);
    m_silence->setValue(m_cfg.asr.silenceMs);
    m_asrAuto->setChecked(m_cfg.asr.autoStart);
    m_alwaysListen->setChecked(m_cfg.asr.alwaysListen);

    m_aecEnabled->setChecked(m_cfg.aec.enabled);
    m_aecFilter->setValue(m_cfg.aec.filterMs);
    m_aecDelay->setValue(m_cfg.aec.delayMs);
    m_aecDenoise->setChecked(m_cfg.aec.denoise);
    m_aecBargeIn->setChecked(m_cfg.aec.bargeInWhileSpeaking);

    m_ttsEnabled->setChecked(m_cfg.tts.enabled);
    m_ttsProtocol->setCurrentIndex(std::max(0, m_ttsProtocol->findData(m_cfg.tts.protocol)));
    m_ttsUrl->setText(m_cfg.tts.baseUrl);
    m_refAudio->setText(m_cfg.tts.refAudio);
    m_promptText->setText(m_cfg.tts.promptText);
    m_promptLang->setCurrentIndex(std::max(0, m_promptLang->findData(m_cfg.tts.promptLang)));
    m_textLang->setCurrentIndex(std::max(0, m_textLang->findData(m_cfg.tts.textLang)));
    m_streamMode->setValue(m_cfg.tts.streamingMode);
    m_sampleRate->setValue(m_cfg.tts.sampleRate);
    m_pcmFormat->setCurrentIndex(std::max(0, m_pcmFormat->findData(m_cfg.tts.pcmFormat)));
    m_ttsTopK->setValue(m_cfg.tts.topK);
    m_ttsTemp->setValue(m_cfg.tts.temperature);
    m_ttsSpeed->setValue(m_cfg.tts.speed);
    m_pythonExe->setText(m_cfg.tts.pythonExe);
    m_apiDir->setText(m_cfg.tts.apiDir);
    m_configYaml->setText(m_cfg.tts.configYaml);
    m_ttsAuto->setChecked(m_cfg.tts.autoStart);

    m_avatar->setText(m_cfg.ui.avatar);
    m_petHeight->setRange(m_cfg.ui.petMinHeight, m_cfg.ui.petMaxHeight);
    m_petHeight->setValue(m_cfg.ui.petHeight);
    m_petHeightSpin->setRange(m_cfg.ui.petMinHeight, m_cfg.ui.petMaxHeight);
    m_petHeightSpin->setValue(m_cfg.ui.petHeight);
    m_petHeightPct->setText(QStringLiteral("%1%").arg(int(std::lround(m_cfg.ui.petHeight * 100.0 / 480.0))));
    m_opacity->setValue(int(m_cfg.ui.opacity * 100));
    m_volume->setValue(int(m_cfg.ui.volume * 100));
    m_hotkeyTalk->setText(m_cfg.ui.hotkeyTalk);
    m_hotkeyToggle->setText(m_cfg.ui.hotkeyToggle);
    m_hotkeyDash->setText(m_cfg.ui.hotkeyDashboard);
    m_alwaysOnTop->setChecked(m_cfg.ui.alwaysOnTop);
    m_clickThrough->setChecked(m_cfg.ui.clickThroughTransparent);
    m_muteSpeaking->setChecked(m_cfg.ui.muteWhileSpeaking);
    m_memEnabled->setChecked(m_cfg.memory.enabled);
    m_memIndex->setValue(m_cfg.memory.indexItems);
    m_memSearch->setValue(m_cfg.memory.searchLimit);
}

void SettingsDialog::collectIntoConfig()
{
    m_cfg.llm.backend = m_backend->currentData().toString();
    m_cfg.llm.baseUrl = m_llamaUrl->text().trimmed();
    m_cfg.llm.ollamaUrl = m_ollamaUrl->text().trimmed();
    m_cfg.llm.ollamaModel = m_ollamaModel->text().trimmed();
    m_cfg.llm.serverExe = m_serverExe->text().trimmed();
    m_cfg.llm.ggufPath = m_ggufPath->text().trimmed();
    m_cfg.llm.autoStart = m_llmAuto->isChecked();
    m_cfg.llm.numCtx = m_numCtx->value();
    m_cfg.llm.maxTokens = m_maxTokens->value();
    m_cfg.llm.temperature = m_temp->value();
    m_cfg.llm.topP = m_topP->value();
    m_cfg.llm.topK = m_topK->value();
    m_cfg.llm.historyTurns = m_history->value();
    m_cfg.llm.userPrefix = m_prefix->text();
    const QString sys = m_system->toPlainText().trimmed();
    m_cfg.llm.systemPrompt = sys.isEmpty() ? Config::defaultSystemPrompt() : sys;

    m_cfg.asr.baseUrl = m_asrUrl->text().trimmed();
    m_cfg.asr.serverExe = m_whisperExe->text().trimmed();
    m_cfg.asr.modelPath = m_whisperModel->text().trimmed();
    m_cfg.asr.language = m_asrLang->currentData().toString();
    m_cfg.asr.vadThreshold = m_vad->value();
    m_cfg.asr.silenceMs = m_silence->value();
    m_cfg.asr.autoStart = m_asrAuto->isChecked();
    m_cfg.asr.alwaysListen = m_alwaysListen->isChecked();

    m_cfg.aec.enabled = m_aecEnabled->isChecked();
    m_cfg.aec.filterMs = m_aecFilter->value();
    m_cfg.aec.delayMs = m_aecDelay->value();
    m_cfg.aec.denoise = m_aecDenoise->isChecked();
    m_cfg.aec.bargeInWhileSpeaking = m_aecBargeIn->isChecked();

    m_cfg.tts.enabled = m_ttsEnabled->isChecked();
    m_cfg.tts.protocol = m_ttsProtocol->currentData().toString();
    m_cfg.tts.baseUrl = m_ttsUrl->text().trimmed();
    m_cfg.tts.refAudio = m_refAudio->text().trimmed();
    m_cfg.tts.promptText = m_promptText->text().trimmed();
    m_cfg.tts.promptLang = m_promptLang->currentData().toString();
    m_cfg.tts.textLang = m_textLang->currentData().toString();
    m_cfg.tts.streamingMode = m_streamMode->value();
    m_cfg.tts.sampleRate = m_sampleRate->value();
    m_cfg.tts.pcmFormat = m_pcmFormat->currentData().toString();
    m_cfg.tts.topK = m_ttsTopK->value();
    m_cfg.tts.temperature = m_ttsTemp->value();
    m_cfg.tts.speed = m_ttsSpeed->value();
    m_cfg.tts.pythonExe = m_pythonExe->text().trimmed();
    m_cfg.tts.apiDir = m_apiDir->text().trimmed();
    m_cfg.tts.configYaml = m_configYaml->text().trimmed();
    m_cfg.tts.autoStart = m_ttsAuto->isChecked();

    m_cfg.ui.avatar = m_avatar->text().trimmed();
    m_cfg.ui.petHeight = m_petHeight->value();
    m_cfg.ui.opacity = m_opacity->value() / 100.0;
    m_cfg.ui.volume = m_volume->value() / 100.0;
    m_cfg.ui.hotkeyTalk = m_hotkeyTalk->text().trimmed();
    m_cfg.ui.hotkeyToggle = m_hotkeyToggle->text().trimmed();
    m_cfg.ui.hotkeyDashboard = m_hotkeyDash->text().trimmed();
    m_cfg.ui.alwaysOnTop = m_alwaysOnTop->isChecked();
    m_cfg.ui.clickThroughTransparent = m_clickThrough->isChecked();
    m_cfg.ui.muteWhileSpeaking = m_muteSpeaking->isChecked();
    m_cfg.memory.enabled = m_memEnabled->isChecked();
    m_cfg.memory.indexItems = m_memIndex->value();
    m_cfg.memory.searchLimit = m_memSearch->value();
}

void SettingsDialog::testUrl(const QString& url, QLabel* label)
{
    label->setText(QStringLiteral("测试中…"));
    auto* nam = new QNetworkAccessManager(this);
    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(2500);
    QNetworkReply* r = nam->get(req);
    connect(r, &QNetworkReply::finished, this, [label, r, nam]() {
        const int code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (r->error() == QNetworkReply::NoError || code > 0)
            label->setText(QStringLiteral("连接正常（HTTP %1）").arg(code));
        else
            label->setText(QStringLiteral("连接失败：%1").arg(r->errorString()));
        r->deleteLater();
        nam->deleteLater();
    });
}

void SettingsDialog::accept()
{
    collectIntoConfig();
    emit applied(m_cfg);
    QDialog::accept();
}
