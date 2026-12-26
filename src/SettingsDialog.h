#pragma once

#include "Config.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QSlider;
class QSpinBox;

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(const Config& cfg, QWidget* parent = nullptr);

signals:
    void applied(const Config& cfg);
    void avatarPickRequested();
    void sizePreview(int petHeight); // 拖动尺寸滑杆时实时预览
    void openMemoryRequested();      // 「打开记忆笔记」按钮

private:
    QWidget* buildModelTab();
    QWidget* buildVoiceTab();
    QWidget* buildUiTab();
    QWidget* buildAboutTab();
    void loadFromConfig();
    void collectIntoConfig();
    void testUrl(const QString& url, QLabel* label);
    void accept() override;

    Config m_cfg;

    QComboBox* m_backend = nullptr;
    QLineEdit* m_llamaUrl = nullptr;
    QLineEdit* m_ollamaUrl = nullptr;
    QLineEdit* m_ollamaModel = nullptr;
    QLineEdit* m_serverExe = nullptr;
    QLineEdit* m_ggufPath = nullptr;
    QCheckBox* m_llmAuto = nullptr;
    QSpinBox* m_numCtx = nullptr;
    QSpinBox* m_maxTokens = nullptr;
    QDoubleSpinBox* m_temp = nullptr;
    QDoubleSpinBox* m_topP = nullptr;
    QSpinBox* m_topK = nullptr;
    QSpinBox* m_history = nullptr;
    QLineEdit* m_prefix = nullptr;
    QPlainTextEdit* m_system = nullptr;

    QLineEdit* m_asrUrl = nullptr;
    QLineEdit* m_whisperExe = nullptr;
    QLineEdit* m_whisperModel = nullptr;
    QComboBox* m_asrLang = nullptr;
    QDoubleSpinBox* m_vad = nullptr;
    QSpinBox* m_silence = nullptr;
    QCheckBox* m_asrAuto = nullptr;
    QCheckBox* m_alwaysListen = nullptr;

    QCheckBox* m_aecEnabled = nullptr;
    QSpinBox* m_aecFilter = nullptr;
    QSpinBox* m_aecDelay = nullptr;
    QCheckBox* m_aecDenoise = nullptr;
    QCheckBox* m_aecBargeIn = nullptr;

    QCheckBox* m_ttsEnabled = nullptr;
    QComboBox* m_ttsProtocol = nullptr;
    QLineEdit* m_ttsUrl = nullptr;
    QLineEdit* m_refAudio = nullptr;
    QLineEdit* m_promptText = nullptr;
    QComboBox* m_promptLang = nullptr;
    QComboBox* m_textLang = nullptr;
    QSpinBox* m_streamMode = nullptr;
    QSpinBox* m_sampleRate = nullptr;
    QComboBox* m_pcmFormat = nullptr;
    QSpinBox* m_ttsTopK = nullptr;
    QDoubleSpinBox* m_ttsTemp = nullptr;
    QDoubleSpinBox* m_ttsSpeed = nullptr;
    QLineEdit* m_pythonExe = nullptr;
    QLineEdit* m_apiDir = nullptr;
    QLineEdit* m_configYaml = nullptr;
    QCheckBox* m_ttsAuto = nullptr;

    QLineEdit* m_avatar = nullptr;
    QSlider* m_petHeight = nullptr;
    QSpinBox* m_petHeightSpin = nullptr;
    QLabel* m_petHeightPct = nullptr;
    QSlider* m_opacity = nullptr;
    QSlider* m_volume = nullptr;
    QLineEdit* m_hotkeyTalk = nullptr;
    QLineEdit* m_hotkeyToggle = nullptr;
    QLineEdit* m_hotkeyDash = nullptr;
    QCheckBox* m_clickThrough = nullptr;
    QCheckBox* m_alwaysOnTop = nullptr;
    QCheckBox* m_muteSpeaking = nullptr;
    QCheckBox* m_memEnabled = nullptr;
    QSpinBox* m_memIndex = nullptr;
    QSpinBox* m_memSearch = nullptr;
};
