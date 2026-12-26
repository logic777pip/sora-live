#pragma once

#include "Config.h"

#include <QElapsedTimer>
#include <QObject>
#include <QPoint>
#include <QString>

class AsrClient;
class AudioCapture;
class AudioPlayer;
class AvatarPicker;
class ChatInput;
class Dashboard;
class EchoCancel;
class EngineManager;
class HotkeyManager;
class LlmClient;
class MemoryStore;
class Metrics;
class PetWindow;
class RadialMenu;
class SettingsDialog;
class SpeechBubble;
class TtsClient;
class QSystemTrayIcon;
class QMenu;
class QTimer;

class AppController : public QObject {
    Q_OBJECT
public:
    explicit AppController(QObject* parent = nullptr);
    ~AppController() override;

    void initialize();
    void savePreview(const QString& path);
    void injectUtterance(const QByteArray& pcm16k); // 联调注入（等价于对着麦克风说一句）
    void say(const QString& text);                 // 联调注入（等价于打字说一句）

    // 第二个实例启动时被唤起：把窗口全部提到最前，给个提示
    void bringToFront();
    // 置顶开关：统一作用到所有顶层窗口（含设置对话框）
    void applyAlwaysOnTop(bool on);
    // 打开环形菜单（右键立绘 / 托盘 / 测试钩子）
    void openMenu(const QPoint& globalPos);
    void openMenuAtPet(); // 在立绘中心弹出（托盘与联调走这个）

private:
    enum class State { Idle, Listening, Thinking, Speaking };

    void buildUi();
    void buildTray();
    void wire();
    void applyConfig(bool restartEngines);
    void setState(State s);
    void enforceTopMost(); // 定时把可见窗口重新压回 HWND_TOPMOST
    QString stateText() const;

    void onUtterance(const QByteArray& wav);
    void onSpeechStarted();
    void onAsrText(const QString& text, int ms);
    void submitText(const QString& text);
    // 记忆的规则层：用户明确说「记住 …」直接落库；像是在翻旧账就先检索一轮，
    // 把结果作为本轮补充交给模型。模型自己能调工具时这两条只是加速/兜底。
    QString prepareMemoryHint(const QString& userText, bool* allowTools);
    void openMemoryFile();
    void onLlmDelta(const QString& delta);
    void onLlmFinished(const QString& full, double tps);
    void onTtsChunk(const QByteArray& pcm, int rate);
    void bargeIn();

    void menuAction(int action);
    void toggleListening();
    void toggleDashboard();
    void openSettings();
    void openAvatarPicker();
    void openInput();
    void showBubbleMessage(const QString& who, const QString& text, bool dim, int hideMs);
    void updateBubbleAnchor();
    void applyPetHeight(int h);
    void resetTurnStats();
    void saveChatLog(const QString& user, const QString& assistant);
    void refreshTray();

    QString resolveAsset(const QString& p) const;
    void log(const QString& line);

    Config m_cfg;
    QString m_appDir;
    QString m_configPath;

    PetWindow* m_pet = nullptr;
    SpeechBubble* m_bubble = nullptr;
    ChatInput* m_input = nullptr;
    RadialMenu* m_menu = nullptr;
    Dashboard* m_dash = nullptr;
    SettingsDialog* m_settings = nullptr;
    QSystemTrayIcon* m_tray = nullptr;
    QMenu* m_trayMenu = nullptr;

    EchoCancel* m_aec = nullptr;
    AudioCapture* m_capture = nullptr;
    AudioPlayer* m_player = nullptr;
    LlmClient* m_llm = nullptr;
    AsrClient* m_asr = nullptr;
    TtsClient* m_tts = nullptr;
    EngineManager* m_engines = nullptr;
    Metrics* m_metrics = nullptr;
    HotkeyManager* m_hotkeys = nullptr;
    MemoryStore* m_memory = nullptr;

    State m_state = State::Idle;
    bool m_listening = true;
    bool m_muted = false;
    bool m_ttsActive = false;
    int m_turns = 0;
    QString m_pendingUser;
    QString m_sentenceBuf;
    QString m_lastReply;
    // 短句复读抑制：whisper 在近静音片段上会把上一段结果吐回来，
    // 这里记住上一次被接受的结果和它对应的音频长度
    QString m_prevAsrText;
    int m_curAsrBytes = 0;
    int m_prevAsrBytes = 0;
    qint64 m_prevAsrAt = 0;
    int m_firstTokenMs = 0;
    int m_ttsFirstMs = 0;
    qint64 m_ttsBytes = 0;
    int m_ttsQueued = 0;
    QElapsedTimer m_turnClock;
    QTimer* m_watchdog = nullptr;
    QTimer* m_topmost = nullptr; // 周期性把窗口重新压回最前层（Win32 SetWindowPos）
    bool m_fallbackChecked = false;
};
