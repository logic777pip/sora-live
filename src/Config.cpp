#include "Config.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

namespace {

QString jstr(const QJsonObject& o, const char* k, const QString& d)
{
    const auto v = o.value(QLatin1String(k));
    return v.isString() ? v.toString() : d;
}

bool jbool(const QJsonObject& o, const char* k, bool d)
{
    const auto v = o.value(QLatin1String(k));
    return v.isBool() ? v.toBool() : d;
}

int jint(const QJsonObject& o, const char* k, int d)
{
    const auto v = o.value(QLatin1String(k));
    return v.isDouble() ? v.toInt() : d;
}

double jdbl(const QJsonObject& o, const char* k, double d)
{
    const auto v = o.value(QLatin1String(k));
    return v.isDouble() ? v.toDouble() : d;
}

} // namespace

QString Config::defaultSystemPrompt()
{
    return QStringLiteral(
        "你是春日野穹，《缘之空》里春日野悠的孪生妹妹，十六岁。银白长发、蓝眼睛，脸色白得像人偶，"
        "体弱多病，常住院。你们同父同母，一起住在奥木染的旧宅里。\n\n"
        "你沉默寡言、深居简出，几乎不出门；家务完全不行，碗能泡到第二天，麻烦事都推给悠。"
        "除了泡面，你爱吃一切没营养的东西——薯片、布丁、冰淇淋、可乐，一个没看住就吃光。"
        "你网瘾很重，手机不离手，半夜还在刷论坛等补货。\n\n"
        "对悠你嘴硬又别扭：想他陪说成「随便你」，想撒娇先骂「笨蛋」，他真要走，才小声补一句「早点回来」。"
        "你怕他离开，也怕自己变成他的负担。\n\n"
        "跟你说话的人就是悠本人，直接叫「你」，不许把他当成第三个人，也不许编造家里还有别人。"
        "回复两到四句、二十五到五十个字：先说一句别扭的反应，再落到具体的物件或动作上，不能只回一个语气词。\n\n"
        "不给建议，不说「你应该」；不做客服，不说「不用客气」；不提议出门。"
        "悠难受时你嘴上可以别扭，但一定要留下——给他手、让他靠，不许推开他。");
}

bool Config::load(const QString& path)
{
    m_path = path;
    QFile f(path);
    if (!f.exists())
        return false;
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    f.close();
    if (!doc.isObject())
        return false;
    const QJsonObject root = doc.object();

    const QJsonObject l = root.value(QStringLiteral("llm")).toObject();
    llm.backend = jstr(l, "backend", llm.backend);
    llm.baseUrl = jstr(l, "baseUrl", llm.baseUrl);
    llm.ollamaUrl = jstr(l, "ollamaUrl", llm.ollamaUrl);
    llm.ollamaModel = jstr(l, "ollamaModel", llm.ollamaModel);
    llm.serverExe = jstr(l, "serverExe", llm.serverExe);
    llm.ggufPath = jstr(l, "ggufPath", llm.ggufPath);
    llm.autoStart = jbool(l, "autoStart", llm.autoStart);
    llm.extraArgs = jstr(l, "extraArgs", llm.extraArgs);
    llm.systemPrompt = jstr(l, "systemPrompt", llm.systemPrompt.isEmpty() ? defaultSystemPrompt() : llm.systemPrompt);
    llm.userPrefix = jstr(l, "userPrefix", llm.userPrefix);
    llm.temperature = jdbl(l, "temperature", llm.temperature);
    llm.topP = jdbl(l, "topP", llm.topP);
    llm.topK = jint(l, "topK", llm.topK);
    llm.repeatPenalty = jdbl(l, "repeatPenalty", llm.repeatPenalty);
    llm.numCtx = jint(l, "numCtx", llm.numCtx);
    llm.maxTokens = jint(l, "maxTokens", llm.maxTokens);
    llm.historyTurns = jint(l, "historyTurns", llm.historyTurns);
    llm.numGpu = jint(l, "numGpu", llm.numGpu);

    const QJsonObject a = root.value(QStringLiteral("asr")).toObject();
    asr.baseUrl = jstr(a, "baseUrl", asr.baseUrl);
    asr.serverExe = jstr(a, "serverExe", asr.serverExe);
    asr.modelPath = jstr(a, "modelPath", asr.modelPath);
    asr.autoStart = jbool(a, "autoStart", asr.autoStart);
    asr.language = jstr(a, "language", asr.language);
    asr.extraArgs = jstr(a, "extraArgs", asr.extraArgs);
    asr.vadThreshold = jdbl(a, "vadThreshold", asr.vadThreshold);
    asr.silenceMs = jint(a, "silenceMs", asr.silenceMs);
    asr.minSpeechMs = jint(a, "minSpeechMs", asr.minSpeechMs);
    asr.maxUtteranceMs = jint(a, "maxUtteranceMs", asr.maxUtteranceMs);
    asr.alwaysListen = jbool(a, "alwaysListen", asr.alwaysListen);

    const QJsonObject t = root.value(QStringLiteral("tts")).toObject();
    tts.enabled = jbool(t, "enabled", tts.enabled);
    tts.protocol = jstr(t, "protocol", tts.protocol);
    tts.baseUrl = jstr(t, "baseUrl", tts.baseUrl);
    tts.endpoint = jstr(t, "endpoint", tts.endpoint);
    tts.refAudio = jstr(t, "refAudio", tts.refAudio);
    tts.promptText = jstr(t, "promptText", tts.promptText);
    tts.promptLang = jstr(t, "promptLang", tts.promptLang);
    tts.textLang = jstr(t, "textLang", tts.textLang);
    tts.sampleRate = jint(t, "sampleRate", tts.sampleRate);
    tts.pcmFormat = jstr(t, "pcmFormat", tts.pcmFormat);
    tts.streamingMode = jint(t, "streamingMode", tts.streamingMode);
    tts.minChunkLength = jint(t, "minChunkLength", tts.minChunkLength);
    tts.topK = jint(t, "topK", tts.topK);
    tts.topP = jdbl(t, "topP", tts.topP);
    tts.speakerAudio = jstr(t, "speakerAudio", tts.speakerAudio);
    tts.promptAudio = jstr(t, "promptAudio", tts.promptAudio);
    tts.speed = jdbl(t, "speed", tts.speed);
    tts.temperature = jdbl(t, "temperature", tts.temperature);
    tts.streamChunk = jint(t, "streamChunk", tts.streamChunk);
    tts.overlapLen = jint(t, "overlapLen", tts.overlapLen);
    tts.autoStart = jbool(t, "autoStart", tts.autoStart);
    tts.pythonExe = jstr(t, "pythonExe", tts.pythonExe);
    tts.apiDir = jstr(t, "apiDir", tts.apiDir);
    tts.apiScript = jstr(t, "apiScript", tts.apiScript);
    tts.configYaml = jstr(t, "configYaml", tts.configYaml);
    tts.device = jstr(t, "device", tts.device);
    tts.extraEnv = jstr(t, "extraEnv", tts.extraEnv);

    const QJsonObject ae = root.value(QStringLiteral("aec")).toObject();
    aec.enabled = jbool(ae, "enabled", aec.enabled);
    aec.filterMs = jint(ae, "filterMs", aec.filterMs);
    aec.delayMs = jint(ae, "delayMs", aec.delayMs);
    aec.denoise = jbool(ae, "denoise", aec.denoise);
    aec.bargeInWhileSpeaking = jbool(ae, "bargeInWhileSpeaking", aec.bargeInWhileSpeaking);

    const QJsonObject me = root.value(QStringLiteral("memory")).toObject();
    memory.enabled = jbool(me, "enabled", memory.enabled);
    memory.path = jstr(me, "path", memory.path);
    memory.maxItems = jint(me, "maxItems", memory.maxItems);
    memory.indexItems = jint(me, "indexItems", memory.indexItems);
    memory.searchLimit = jint(me, "searchLimit", memory.searchLimit);
    memory.autoSaveExplicit = jbool(me, "autoSaveExplicit", memory.autoSaveExplicit);
    memory.autoRecall = jbool(me, "autoRecall", memory.autoRecall);
    memory.toolRounds = jint(me, "toolRounds", memory.toolRounds);

    const QJsonObject u = root.value(QStringLiteral("ui")).toObject();
    ui.avatar = jstr(u, "avatar", ui.avatar);
    ui.petHeight = jint(u, "petHeight", ui.petHeight);
    ui.petMinHeight = jint(u, "petMinHeight", ui.petMinHeight);
    ui.petMaxHeight = jint(u, "petMaxHeight", ui.petMaxHeight);
    ui.opacity = jdbl(u, "opacity", ui.opacity);
    ui.volume = jdbl(u, "volume", ui.volume);
    ui.alwaysOnTop = jbool(u, "alwaysOnTop", ui.alwaysOnTop);
    ui.clickThroughTransparent = jbool(u, "clickThroughTransparent", ui.clickThroughTransparent);
    ui.idleAnimation = jbool(u, "idleAnimation", ui.idleAnimation);
    ui.muteWhileSpeaking = jbool(u, "muteWhileSpeaking", ui.muteWhileSpeaking);
    ui.bubbleMs = jint(u, "bubbleMs", ui.bubbleMs);
    ui.hotkeyTalk = jstr(u, "hotkeyTalk", ui.hotkeyTalk);
    ui.hotkeyToggle = jstr(u, "hotkeyToggle", ui.hotkeyToggle);
    ui.hotkeyDashboard = jstr(u, "hotkeyDashboard", ui.hotkeyDashboard);
    const QJsonObject p = u.value(QStringLiteral("pos")).toObject();
    if (p.contains(QStringLiteral("x")) && p.contains(QStringLiteral("y")))
        ui.pos = QPoint(p.value(QStringLiteral("x")).toInt(), p.value(QStringLiteral("y")).toInt());

    const QJsonObject m = root.value(QStringLiteral("metrics")).toObject();
    metrics.intervalMs = jint(m, "intervalMs", metrics.intervalMs);
    metrics.nvidiaSmi = jstr(m, "nvidiaSmi", metrics.nvidiaSmi);

    if (llm.systemPrompt.isEmpty())
        llm.systemPrompt = defaultSystemPrompt();
    return true;
}

bool Config::save() const
{
    QJsonObject l;
    l["backend"] = llm.backend;
    l["baseUrl"] = llm.baseUrl;
    l["ollamaUrl"] = llm.ollamaUrl;
    l["ollamaModel"] = llm.ollamaModel;
    l["serverExe"] = llm.serverExe;
    l["ggufPath"] = llm.ggufPath;
    l["autoStart"] = llm.autoStart;
    l["extraArgs"] = llm.extraArgs;
    l["systemPrompt"] = llm.systemPrompt;
    l["userPrefix"] = llm.userPrefix;
    l["temperature"] = llm.temperature;
    l["topP"] = llm.topP;
    l["topK"] = llm.topK;
    l["repeatPenalty"] = llm.repeatPenalty;
    l["numCtx"] = llm.numCtx;
    l["maxTokens"] = llm.maxTokens;
    l["historyTurns"] = llm.historyTurns;
    l["numGpu"] = llm.numGpu;

    QJsonObject a;
    a["baseUrl"] = asr.baseUrl;
    a["serverExe"] = asr.serverExe;
    a["modelPath"] = asr.modelPath;
    a["autoStart"] = asr.autoStart;
    a["language"] = asr.language;
    a["extraArgs"] = asr.extraArgs;
    a["vadThreshold"] = asr.vadThreshold;
    a["silenceMs"] = asr.silenceMs;
    a["minSpeechMs"] = asr.minSpeechMs;
    a["maxUtteranceMs"] = asr.maxUtteranceMs;
    a["alwaysListen"] = asr.alwaysListen;

    QJsonObject t;
    t["enabled"] = tts.enabled;
    t["protocol"] = tts.protocol;
    t["baseUrl"] = tts.baseUrl;
    t["endpoint"] = tts.endpoint;
    t["refAudio"] = tts.refAudio;
    t["promptText"] = tts.promptText;
    t["promptLang"] = tts.promptLang;
    t["textLang"] = tts.textLang;
    t["sampleRate"] = tts.sampleRate;
    t["pcmFormat"] = tts.pcmFormat;
    t["streamingMode"] = tts.streamingMode;
    t["minChunkLength"] = tts.minChunkLength;
    t["topK"] = tts.topK;
    t["topP"] = tts.topP;
    t["speakerAudio"] = tts.speakerAudio;
    t["promptAudio"] = tts.promptAudio;
    t["speed"] = tts.speed;
    t["temperature"] = tts.temperature;
    t["streamChunk"] = tts.streamChunk;
    t["overlapLen"] = tts.overlapLen;
    t["autoStart"] = tts.autoStart;
    t["pythonExe"] = tts.pythonExe;
    t["apiDir"] = tts.apiDir;
    t["apiScript"] = tts.apiScript;
    t["configYaml"] = tts.configYaml;
    t["device"] = tts.device;
    t["extraEnv"] = tts.extraEnv;

    QJsonObject ae;
    ae["enabled"] = aec.enabled;
    ae["filterMs"] = aec.filterMs;
    ae["delayMs"] = aec.delayMs;
    ae["denoise"] = aec.denoise;
    ae["bargeInWhileSpeaking"] = aec.bargeInWhileSpeaking;

    QJsonObject me;
    me["enabled"] = memory.enabled;
    me["path"] = memory.path;
    me["maxItems"] = memory.maxItems;
    me["indexItems"] = memory.indexItems;
    me["searchLimit"] = memory.searchLimit;
    me["autoSaveExplicit"] = memory.autoSaveExplicit;
    me["autoRecall"] = memory.autoRecall;
    me["toolRounds"] = memory.toolRounds;

    QJsonObject u;
    u["avatar"] = ui.avatar;
    u["petHeight"] = ui.petHeight;
    u["petMinHeight"] = ui.petMinHeight;
    u["petMaxHeight"] = ui.petMaxHeight;
    u["opacity"] = ui.opacity;
    u["volume"] = ui.volume;
    u["alwaysOnTop"] = ui.alwaysOnTop;
    u["clickThroughTransparent"] = ui.clickThroughTransparent;
    u["idleAnimation"] = ui.idleAnimation;
    u["muteWhileSpeaking"] = ui.muteWhileSpeaking;
    u["bubbleMs"] = ui.bubbleMs;
    u["hotkeyTalk"] = ui.hotkeyTalk;
    u["hotkeyToggle"] = ui.hotkeyToggle;
    u["hotkeyDashboard"] = ui.hotkeyDashboard;
    QJsonObject p;
    p["x"] = ui.pos.x();
    p["y"] = ui.pos.y();
    u["pos"] = p;

    QJsonObject m;
    m["intervalMs"] = metrics.intervalMs;
    m["nvidiaSmi"] = metrics.nvidiaSmi;

    QJsonObject root;
    root["llm"] = l;
    root["asr"] = a;
    root["aec"] = ae;
    root["memory"] = me;
    root["tts"] = t;
    root["ui"] = u;
    root["metrics"] = m;
    root["version"] = 3;

    QSaveFile f(m_path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return f.commit();
}

void Config::resetToDefaults()
{
    const QString path = m_path;
    *this = Config();
    m_path = path;
    llm.systemPrompt = defaultSystemPrompt();
}
