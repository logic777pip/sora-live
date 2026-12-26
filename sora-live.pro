QT += core gui widgets network opengl openglwidgets

CONFIG += c++17
CONFIG -= app_bundle
TEMPLATE = app
TARGET = SoraLive
DESTDIR = $$PWD/bin

DEFINES += NOMINMAX WIN32_LEAN_AND_MEAN
QMAKE_CXXFLAGS += -Wall -Wextra

# ---------------------------------------------------------------- SpeexDSP AEC
# 内联源码编译（不带 DLL 依赖），仅启用回声消除 / 预处理 / 重采样必需的文件
SPEEX_DIR = $$PWD/third_party/speexdsp
DEFINES += FLOATING_POINT USE_KISS_FFT
DEFINES += EXPORT=
INCLUDEPATH += $$SPEEX_DIR/include $$SPEEX_DIR/src
SOURCES += \
    $$SPEEX_DIR/src/mdf.c \
    $$SPEEX_DIR/src/preprocess.c \
    $$SPEEX_DIR/src/fftwrap.c \
    $$SPEEX_DIR/src/filterbank.c \
    $$SPEEX_DIR/src/kiss_fft.c \
    $$SPEEX_DIR/src/kiss_fftr.c \
    $$SPEEX_DIR/src/resample.c
HEADERS += \
    $$SPEEX_DIR/include/speex/speex_echo.h \
    $$SPEEX_DIR/include/speex/speex_preprocess.h \
    $$SPEEX_DIR/include/speex/speex_resampler.h \
    $$SPEEX_DIR/include/speex/speexdsp_types.h \
    $$SPEEX_DIR/include/speex/speexdsp_config_types.h

# ---------------------------------------------------------------- Cubism 2.1 runtime
# 纯 CPU 的 .moc 运行时（MIT，取自 live2d-py 的 V2 C++ 移植），
# 直接加载 Live2DViewerEX 风格的 model3.json（其 model 字段指向 .moc）。
L2D_DIR = $$PWD/third_party/live2d2
INCLUDEPATH += $$L2D_DIR/include $$L2D_DIR/include/V2 $$L2D_DIR/include/V2/Core \
               $$L2D_DIR/include/V2/Framework $$L2D_DIR/common
SOURCES += \
    $$files($$L2D_DIR/src/Core/*.cpp) \
    $$L2D_DIR/src/Framework/PhysicsHair.cpp \
    $$L2D_DIR/common/Log.cpp
# 注意：Framework/Physics.cpp 依赖 nlohmann/json，此处不编译——
# physics 配置改由 Live2DModel 用 QJsonDocument 解析后直接构造 PhysicsHair。
HEADERS += $$files($$L2D_DIR/include/V2/Core/*.hpp) \
           $$L2D_DIR/include/V2/Framework/PhysicsHair.hpp \
           $$L2D_DIR/common/Log.hpp

SOURCES += \
    src/main.cpp \
    src/AppController.cpp \
    src/AppLog.cpp \
    src/SingleInstance.cpp \
    src/AsrClient.cpp \
    src/AudioCapture.cpp \
    src/AudioPlayer.cpp \
    src/AvatarPicker.cpp \
    src/ChatInput.cpp \
    src/Config.cpp \
    src/CrashGuard.cpp \
    src/Dashboard.cpp \
    src/EchoCancel.cpp \
    src/EngineManager.cpp \
    src/HotkeyManager.cpp \
    src/Live2DModel.cpp \
    src/Live2DView.cpp \
    src/LlmClient.cpp \
    src/MemoryStore.cpp \
    src/MemoryTools.cpp \
    src/Metrics.cpp \
    src/PetRenderer.cpp \
    src/PetWindow.cpp \
    src/RadialMenu.cpp \
    src/SettingsDialog.cpp \
    src/SpeechBubble.cpp \
    src/TextUtils.cpp \
    src/TtsClient.cpp \
    src/WavUtils.cpp

HEADERS += \
    src/AppController.h \
    src/AppLog.h \
    src/SingleInstance.h \
    src/AsrClient.h \
    src/AudioCapture.h \
    src/AudioPlayer.h \
    src/AvatarPicker.h \
    src/ChatInput.h \
    src/Config.h \
    src/CrashGuard.h \
    src/Dashboard.h \
    src/EchoCancel.h \
    src/EngineManager.h \
    src/HotkeyManager.h \
    src/Live2DModel.h \
    src/Live2DView.h \
    src/LlmClient.h \
    src/MemoryStore.h \
    src/MemoryTools.h \
    src/Metrics.h \
    src/PetRenderer.h \
    src/PetWindow.h \
    src/RadialMenu.h \
    src/SettingsDialog.h \
    src/SpeechBubble.h \
    src/Theme.h \
    src/T2sTable.h \
    src/TextUtils.h \
    src/TtsClient.h \
    src/WavUtils.h

LIBS += -lwinmm -lpsapi -ldbghelp

RC_ICONS = assets/icon.ico
