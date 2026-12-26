# 架构说明

## 1. 总览

```
┌──────────────────────────── SoraLive.exe (Qt 6 / C++) ────────────────────────────┐
│                                                                                   │
│  PetWindow ──┬── RadialMenu          ┌────────── AppController ──────────┐         │
│  SpeechBubble│   AvatarPicker        │  状态机 Idle/Listening/Thinking/  │         │
│  ChatInput   ├── Dashboard           │        Speaking；打断与轮次编排   │         │
│  Tray/Hotkey ┘   SettingsDialog      └───┬──────────┬──────────┬─────────┘         │
│                                          │          │          │                   │
│                                    LlmClient   TtsClient   AsrClient               │
│                                          │          │          │                   │
│                                    EngineManager（探活 + 进程托管 + 健康检查）      │
│                                          │          │          │                   │
│                              AudioCapture(VAD)   AudioPlayer(waveOut)              │
│                                    │   ▲               │                           │
│                                    ▼   │               ▼                           │
│                              ┌── EchoCancel (SpeexDSP) ──┐                         │
│                              │  process(mic) feedRef(pcm)│                         │
│                              └───────────────────────────┘                         │
└──────────────────────────────────────────┼──────────┼──────────┼───────────────────┘
                                           │ HTTP     │ HTTP     │ HTTP
                                  llama-server   GPT-SoVITS  whisper-server
                                  / Ollama        /tts        /inference
```

三套推理引擎都是「本机 HTTP 服务」，Qt 侧只做协议客户端。这样：
- 崩溃隔离：某个引擎挂了，界面还能显示状态并自动重启；
- 可替换：llama.cpp 换 Ollama、GPT-SoVITS 换 GSV-TTS-Lite，只改一个 `protocol` 字段；
- 可调试：所有请求都能用 curl 复现。

## 2. 模块职责

| 文件 | 职责 |
|---|---|
| `AppController` | 唯一编排者：状态机、流水线、菜单/托盘/热键、配置应用、AEC 生命周期 |
| `PetWindow` | 无边框透明窗口、拖拽、遮罩点击穿透、滚轮缩放、事件转发 |
| `PetRenderer` | 立绘入口：静态图走缩放缓存，Live2D 走 `Live2DModel`；alpha 遮罩、口型/视线/动作转发 |
| `Live2DModel` | Cubism 2.1 运行时封装：读 ViewerEX `model3.json` → `.moc` 解析、纹理、`.mtn` 动作、参数动画、`physics.json` 物理；变形后导出顶点/索引给渲染器 |
| `Live2DView` | Live2D 的 OpenGL 后端：`QOpenGLWidget` + VBO + 分批 `glDrawElements`；失败时自动回退 CPU 光栅 |
| `SpeechBubble` | 独立顶层窗口，打字机显示、自动排版、避让屏幕边缘、淡入淡出 |
| `RadialMenu` | `Qt::Popup` 环形菜单，7 扇区、矢量图标、开合动画、悬停文案；弹出时自提 TopMost 并避让立绘 |
| `Dashboard` | 2×2 环形仪表 + 状态灯 + tok/s 波形，可拖动 |
| `SettingsDialog` | 四页配置（含尺寸滑杆实时预览）、连通性测试、恢复默认 |
| `AvatarPicker` | 扫描资源目录、九宫格缩略图；静态图与 Live2D 模型目录（含 `model3.json`）都可以选 |
| `AudioCapture` | `waveIn` 16 kHz/16 bit，100 ms 分块 → **AEC** → 自适应底噪 VAD + pre-roll |
| `AudioPlayer` | `waveOut` 流式队列，`stopAll()` 立即打断；每写入一块发 `chunkWritten` 作 AEC 参考 |
| `EchoCancel` | **SpeexDSP AEC**：MDF 自适应滤波 + 残余回声抑制/降噪 + Speex 重采样 |
| `LlmClient` | llama.cpp `/v1/chat/completions`（SSE）与 Ollama `/api/chat`（NDJSON）双实现；记忆工具回合调度 |
| `MemoryStore` | 长期记忆：本地 JSON、2-gram 检索、时间衰减与命中加权、重叠系数判重 |
| `MemoryTools` | 记忆工具：tool schema、文本协议解析、规则层（显式记忆/回忆意图）、执行器 |
| `TtsClient` | GPT-SoVITS `/tts`（`media_type=raw`）与 GSV-TTS-Lite `/tts/stream`（SSE）双协议 |
| `AsrClient` | `/inference` multipart，JSON 解析 + 简繁转换 + 幻觉过滤 |
| `EngineManager` | 三个 `QProcess` 的**探活**/拉起/停止/健康检查/重启；退出时按序回收 || `Metrics` | `GetSystemTimes` / `GlobalMemoryStatusEx` / `GetProcessMemoryInfo` / `nvidia-smi` |
| `HotkeyManager` | `RegisterHotKey` + `QAbstractNativeEventFilter`，字符串热键解析 |
| `TextUtils` | 输出清洗、TTS 文本规整、按句切分、ASR 幻觉判定、**简繁转换**、摸摸短句 |
| `AppLog` | 统一日志出口：接管 `qInfo/qWarning` 落 `logs/sora-live.log` |
| `SingleInstance` | 本地命名管道互斥：第二个实例只唤醒主实例前置，然后自己退出 |
| `CrashGuard` | `SetUnhandledExceptionFilter` + `std::set_terminate`，`StackWalk64` 写崩溃栈 |
| `Config` / `Theme` / `WavUtils` | 配置持久化（`version 3`）、视觉规范、WAV 打包 |

### 2.1 引擎健康与自愈

`EngineManager` 对三个引擎做同一套状态机：`未启动 → 启动中 → 就绪 / 异常 → 重启中`，
每 4 s 探一次（LLM `/health`、ASR `/`、TTS `/docs`）。

- **子进程输出落文件，不走管道**（`bin/logs/{llama-server,whisper-server,tts-api}.log`）。
  用管道时，SoraLive 被强杀后子进程变孤儿，`print()` 写断掉的管道会抛 `OSError`；
  `api_v2.py` 的 `print` 在 `try` 之外，结果是**每次 `/tts` 都 500**，而 `/docs` 仍 200。
  落文件顺带把服务端 `Traceback` 留了下来。
- **TTS 不做「端口通就算就绪」**：`/docs` 200 之后还会真合成一句（"嗯。"，非流式，30 s），
  拿到 >512 字节音频才转「就绪 · 合成自检通过」。失败原因（`message` / `Exception` / body）
  直接进状态里的 `detail`，仪表盘和托盘都能看到。
- **两级自愈**：`TtsClient` 的失败会经 `noteTtsFailure()` 回报（只对 HTTP 5xx / 连不上 / 超时算硬失败，
  400 这类参数错误不重启）；`AsrClient` 的单句耗时经 `noteAsrLatency()` 回报，
  **连续两句 > 9 s** 判为服务退化。两者都走 `recoverEngine()`：杀掉自管进程，
  或对端口上的孤儿 `taskkill`，1.2 s 后重新拉起，30 s 内只恢复一次。
- **子进程优先级**：拉起 1.2 s 后 `SetPriorityClass(HIGH_PRIORITY_CLASS)`。
  12/13 代大小核上，默认优先级会让 whisper 线程被挪到 E-core（实测 2.4 s → 21 s）。

## 3. 线程模型

| 线程 | 内容 |
|---|---|
| GUI 主线程 | 所有窗口、网络（`QNetworkAccessManager`）、定时器、编排 |
| `AudioCapture`（QThread） | 阻塞式 `waveIn` 缓冲轮询 → AEC → VAD，发 `utteranceReady(QByteArray)` |
| `AudioPlayer`（QThread） | 阻塞式 `waveOut` 队列喂数据，4 ms 轮询空闲缓冲 |
| 引擎子进程 | llama-server / whisper-server / python，stdout 汇入日志 |

音频跨线程原则上只用值传递（QByteArray 隐式共享、写时复制）。**唯一例外是 `EchoCancel`**：
采集线程调 `process()`，播放线程调 `feedReference()`，两者都碰同一个 `SpeexEchoState`，
内部用 `QMutex` 串行化。

`AudioPlayer::chunkWritten` 到 `EchoCancel::feedReference` 必须用 `Qt::DirectConnection`——
排队投递会让参考信号晚于播放，延迟线直接失配。

## 4. AEC 管线（SpeexDSP）

```
播放线程                                    采集线程
────────                                    ────────
waveOutWrite(chunk, 32k)
   │ emit chunkWritten  (DirectConnection)
   ▼
feedReference(32k)
   │ speex_resampler 32k→16k        ← 与播放链路用"同一个"重采样器
   ▼
参考 FIFO (上限 700 ms)
   │
   │  ── 延迟线：必须始终压住 delayMs ──
   │     凑不够就喂静音且"不消耗"FIFO
   ▼
process(mic16k)
   │ 20 ms 一帧 → speex_echo_cancellation()
   │            → speex_preprocess_run()（挂 echo_state，残余回声抑制 + 降噪）
   ▼
干净 PCM → VAD → ASR
```

三个坑，都踩过：

1. **延迟线不能"见底就吐"**：早期版本在参考 FIFO 不足时仍然取一帧出去，等于把 `delayMs` 吃掉，
   ERLE 从 13 dB 掉到 4 dB。正确做法是「不足即静音、且不消耗 FIFO」。
2. **参考信号必须与回声同源**：播放链路 32k→16k 和参考路径若用不同重采样器（比如一个线性插值、
   一个 Speex），两路信号本身就不同，自适应滤波器再强也消不掉。
3. **在线自检要能复现真实管线**：`SORALIVE_AEC_TEST` 用 Speex 重采样器造回声，
   否则测出来的 ERLE 反映的是"重采样器差异"，不是 AEC 性能。

放音期间的 VAD 门限：

```
m_playResidual = 0.94*prev + 0.06*rms      (仅在"放音中 且 未在说话"时更新)
gate = max(threshold, noiseFloor*2.6) * 2.4
floor = max(0.013, m_playResidual*3.0)     ← 高于实测残留 ~9 dB 才算人声
```

固定常数在不同扬声器音量 / 不同机型上必然要么误触发、要么打断不了，所以从实测残留反推。

## 5. 一次对话的时序

```
用户说话
  │  AudioCapture: AEC → rms>阈值 → speechStarted（若正在说话 → bargeIn）
  │  静音 650ms → utteranceReady(wav)
  ▼
AsrClient POST /inference (multipart wav)
  │  {"text": "嗯,坐下吧,今天回来得早。"}   ← 繁体已转简体
  ▼
AppController.onAsrText
  │  短句复读抑制（<2 s 且与上次一字不差 → 丢弃）
  ▼
AppController.submitText
  │  ① 插话处理：上一轮还在生成/播放 → 先 cancel，否则统计和气泡会串
  │  ② prepareMemoryHint：
  │       「记住 …」      → MemoryStore.add() 当场落库，本轮关掉工具（allowTools=false）
  │       其余每一句      → MemoryStore.search()，命中就拼进本轮 system
  │  气泡显示「你：…」→ 420ms 后切成「穹」的流式气泡
  ▼
LlmClient POST /v1/chat/completions  stream=true
  │  messages = [system(人设+记忆说明+索引+hint), ...history, {"user","悠："+text}]
  │  tools = [memory_save, memory_search, memory_forget]（allowTools=false 时不带）
  │  stop=["<|im_end|>","<|im_start|>"]  max_tokens=224  temperature=0.7
  │
  ├─ delta "……唔。"  → 气泡追加 + 句末触发 TtsClient.speak
  │        TtsClient POST /tts（一次一句，避免 GPU 抢跑）
  │        media_type=raw → 32kHz int16 裸流 → AudioPlayer.enqueue
  │        AudioPlayer waveOut 连续播放（首个 chunk 到达即出声）
  │
  └─ 流结束 → 尾部句子入队 → endOfUtterance → allDone → playingChanged(false) → Idle
```

**记忆工具回合**（只在模型主动调用时发生）：

```
模型输出 [[回忆: 布丁]]  （或原生 tool_calls）
  │  客户端在流里遇到 "[[" 就暂停推送（m_holding），避免半句标记闪进气泡
  ▼
finishUp: 识别出工具调用
  │  emit retracted → 气泡清空（已输出的正文作废，可能是幻觉）
  │  MemoryTools::execute → MemoryStore.search() / add() / forget()
  │  把结果作为一条 user 消息回填，重发请求（最多 memory.toolRounds 轮）
  ▼
第二轮正常流式输出 → 气泡 + TTS
```

**延迟预算（实测）**：VAD 断句 650 ms → ASR **2.0–2.4 s**（4.9 s 音频，CPU small）→
LLM 首字 **1.2–2.8 s** / **4–6 s**（冷启动加载模型）→ TTS 首包 **1.0–1.1 s**。
端到端首声约 5 s，
后续句子与 LLM 生成重叠，实际听感是连续的。
（ASR 是大头，换 `large-v3-turbo` 走 GPU 或换 `base` 能砍掉一半。）

## 6. 协议细节

### LLM（llama.cpp OpenAI 兼容 / Ollama）

```http
POST /v1/chat/completions
{
  "model": "sora-v51",
  "messages": [
    {"role": "system", "content": "<训练用的 276 字人设>"},
    {"role": "user", "content": "悠：今天有点累"}
  ],
  "stream": true, "temperature": 0.7, "top_p": 0.9, "top_k": 40,
  "max_tokens": 224, "repeat_penalty": 1.1, "cache_prompt": true,
  "stop": ["<|im_end|>", "<|im_start|>"],
  "stream_options": {"include_usage": true}
}
```

GGUF 自带 Qwen2.5 的 ChatML 模板；只要第一条是 system，就不会被注入 Qwen 默认人设。
`llm.backend=ollama` 时改走 `/api/chat` 的 NDJSON 流，语义等价。

### whisper.cpp

```http
POST /inference      Content-Type: multipart/form-data
file=@utterance.wav  response_format=json  language=zh
temperature=0.0  temperature_inc=0.2
prompt=以下是普通话的句子。
→ {"text": "..."}
```

WAV 必须 16 kHz/单声道/16 bit。

两个必须注意的点：

1. **服务端要带 `--no-context`**。默认会把上一段的识别结果当 context 喂进下一段，
   桌面场景里 VAD 经常送进 1 s 左右的噪声块，模型会直接把上一句「复读」出来。
2. **输出常是繁体**（模型训练语料偏繁体）。`TextUtils::toSimplified()` 用内置 OpenCC
   `t2s` 表（`T2sTable.h`，2843 对，仅 U+4E00..U+9FFF，按码点升序二分查找）逐字转换。
   生成时只收「源字→单字且目标在 BMP 汉字区」的映射，一对多的（如「乾」→「干乾」）直接跳过。

幻觉过滤 `TextUtils::looksLikeAsrHallucination`：`字幕`/`谢谢观看`/`请不吝点赞` 等模板句、
纯标点、单字。

### GPT-SoVITS v2Pro

```http
POST /tts
{
  "text": "……唔。今天有空？",
  "text_lang": "zh",
  "ref_audio_path": "<绝对路径>/sora_ref.wav",
  "prompt_text": "終わりにする、この関係を",
  "prompt_lang": "ja",
  "text_split_method": "cut0",
  "media_type": "raw",
  "streaming_mode": 3,
  "top_k": 15, "top_p": 1.0, "temperature": 1.0,
  "speed_factor": 1.0, "seed": -1
}
```

- `media_type=raw` 返回 **32 kHz / 单声道 / int16 裸流**，没有文件头，按 chunk 直接喂 `waveOut`。
- `streaming_mode`：0 不流式 / 1 逐句 / 2 逐词 / 3 全流式。3 的首包最快。
- `text_split_method=cut0`：客户端已经按句切好了，别再让服务端二次切分。
- **`ref_audio_path` 必须是绝对路径**。传相对路径 `api_v2.py` 解析失败，
  表现是 200 但返回空音频（早期 `chunks=0 bytes=0` 就是栽在这）。

> 旧协议 GSV-TTS-Lite 的 `/tts/stream` SSE（base64 float32）仍保留在 `TtsClient` 里，
> `tts.protocol=gsv-lite` 可切回。

## 7. Live2D 运行时

现状：**真 Live2D + GPU 渲染 + 物理**，不是静态图。

### 为什么是 Cubism 2.1 而不是 moc3

素材是从 Live2DViewerEX 的加密包（`STM_1_0`）里解出来的，本体是 `model_0.moc`（Cubism **2.1**）。
`moc3` 是闭源二进制，编码器只存在于 Cubism Editor 内部，没有公开 CLI/转换器；
2.1 的官方 Native SDK 又早已停止分发、且只有 32 位（本项目是 x64）。
所以走社区开源的 2.1 C++ 重实现：`third_party/live2d2`（MIT，取自 live2d-py 的 `Live2D/V2` 移植）。

### 分层

```
Live2DViewerEX model3.json   ← "model":"model_0.moc" + textures + motions + physics + hit_areas
        │
Live2DModel (src/Live2DModel.cpp)            ← 解析 + 参数动画 + 物理，全部 CPU
        ├─ Moc::Read()    解析 .moc：31 参数 / 44 drawable / 17 part / 48 deformer
        ├─ Moc::Init()    建 deformer DAG、drawable 运行时缓冲、mask 索引
        ├─ 每帧 update()  重置参数 → 呼吸/眨眼/视线/口型 → 动作曲线混合
        │                 → 物理积分 → Moc::Update/Resolve
        └─ buildDrawData() 输出 [(x,y,u,v)…] + 全局索引 + 按 drawable 分组
        │
Live2DView (src/Live2DView.cpp)              ← 只做光栅化
        └─ 每帧 1 次 VBO 上传 + 按 DrawRange 分批 glDrawElements
```

**为什么变形还在 CPU**：Cubism 2.1 的 deformer 链（warp / rotation）与参数强耦合，
`Moc::Update/Resolve` 用整型索引互相引用，搬到 GPU 等于重写整个运行时；
而实测 CPU 变形只占 0.03 ms（`build` 那一项），真正的瓶颈一直是逐三角形光栅化。

### GPU 后端

- `QOpenGLWidget` 子控件，`#version 150` core，纹理为预乘 alpha →
  `glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, …)`
- canvas → NDC 直接线性映射：`uScale=(2/cw, -2/ch)`、`uOffset=(-1, 1)`（canvas 的 y 向下）
- 纹理上传时 **不翻转**（`glTexImage2D` 第一行 = 图片顶部 = `t=0`），
  fragment 里采样 `vec2(u, 1-v)`，因为 Cubism 的 uv.v 向上
- 上下文创建失败 / 着色器编译失败 → 700 ms 后自动隐藏 GL 控件，退回 CPU 路径；
  也可以 `SORALIVE_NO_GL=1` 强制 CPU

**踩过的坑：窗口遮罩**。原来为了「点空白处穿透」调了 `setMask(alphaMask)`。
纯 CPU 光栅下没问题（30 fps），但换成 `QOpenGLWidget` 后掉到 **6.7 fps** ——
窗口带 region 时每帧 flush 都要按区域合成 layered window。
现在 GPU 路径不调 `setMask`（逐像素 alpha 本来就让空白处视觉透明），
改为维护一个 `QRegion m_hitRegion`，在 `nativeEvent` 里接 `WM_NCHITTEST`，
命中区外返回 `HTTRANSPARENT`。实测：模型区域返回 `HTCLIENT`、空白区返回 `HTTRANSPARENT`，
帧率回到 30 fps。

另一个细节：`WM_NCHITTEST` 的 lParam 是屏幕**物理**坐标，命中区是**逻辑**坐标，
要 `(px - rect.left) / devicePixelRatioF()`（高分屏 DPR 1.5）。

### 物理

`physics.json` 的 `physics_hair` 数组逐条建 `PhysicsHair`（`third_party/live2d2`：
`src/Framework/PhysicsHair.cpp` 参与编译，`Physics.cpp` 不编译——它依赖 nlohmann/json，
配置改由 Qt 的 `QJsonDocument` 解析后直接构造）。

| 链 | 源参数 | 目标 | length / regist / mass |
|---|---|---|---|
| hair_front | `PARAM_ANGLE_X/Z`、`PARAM_BODY_ANGLE_X/Z` | `PARAM_HAIR_FRONT` | 3 / 0.5 / 0.1 |
| hair_side | 同上 | `PARAM_HAIR_SIDE` | 3 / 0.8 / 0.1 |
| hair_back | 同上 | `PARAM_HAIR_BACK` | 3 / 0.3 / 0.25 |
| cloth_side | `PARAM_BODY_ANGLE_X` | `PARAM_CLOTH_SIDE` | 3 / 0.8 / 0.5 |

三个容易踩的点：

1. **长度取 `setup` 的键数**（3），不是 `setup.length`（0.15/0.3/0.2）。
   这是 Cubism 2.1 官方 SDK 的行为，`Physics.cpp` 里那行 `hair->Setup((float)setup->size(), …)`
   原样保留，否则头发会软成面条。
2. **固定 1/30 s 步长**。`PhysicsHair::UpdatePhysics` 里 `deltaSec < 0.033` 会被抬到 0.033，
   所以 60 fps 时必须按累计时间补齐步数，否则物理跑半速。代码里 `physAccMs` 累加到 33 ms 才走一步，
   掉帧超过 3 步就丢弃积压（避免追帧抖动）。
3. **必须在 `Moc::Update` 之前**：物理输出的是 `PARAM_HAIR_*` 目标参数，之后才轮到变形计算。

### 动画驱动

| 层 | 来源 | 参数 |
|---|---|---|
| 呼吸 | `sin(t/3.2s)` 0..1 | `PARAM_BREATH` |
| 眨眼 | 随机 2.2–5.5 s，闭 90 ms / 持 40 ms / 开 140 ms | `PARAM_EYE_L/R_OPEN` |
| 视线 | 鼠标相对窗口中心 ±0.75 半宽归一化，一阶低通 `k=6·dt` | `PARAM_ANGLE_X/Y`、`PARAM_EYE_BALL_X/Y`、`PARAM_BODY_ANGLE_X/Y` |
| 口型 | 播放线程 `chunkWritten` 的 16-bit PCM RMS × 6.5 | `PARAM_MOUTH_OPEN_Y` |
| 动作 | `.mtn` 文本曲线，`$fps=30`，按 fadeIn/Out 权重与默认值混合 | 曲线里声明的 `PARAM_*` |
| 物理 | 上面四条链，源参数取自上面几层的结果 | `PARAM_HAIR_*`、`PARAM_CLOTH_SIDE` |

动作组：`idle` 循环 6.73 s / `tap_head` 4.77 s / `tap_body` 4.50 s / `tap_skirt` 3.80 s。
点击时按 drawable 包围盒判定 `head`/`body`/`skirt`（来自 `hit_areas` 的 `D_REF.*`），
播完自动回 `idle`。

### 性能（实测，i7 + Intel UHD 770）

| 指标 | GPU 后端 | CPU 光栅 |
|---|---|---|
| 帧率 | 30.3 fps | 30 fps |
| 单帧绘制 | **0.8 ms**（含 `glFinish`） | 8 ms |
| 每帧数据构建 | 0.03 ms | — |
| 整进程 CPU | **11.3%**（单核） | 36.1% |

变形仍是 CPU，所以极复杂模型（十万级三角形）也不会卡在构建上，压力全在 GPU 填充率。

### 未做的部分

- **表达式**：`expressions/*.exp3.json` 里只有 fade 时长、没有参数表，需要 Editor 重新导
- **遮罩（clipping）**：`GetDrawableMasks` 有数据但没用来做 stencil pass，眼部遮罩类模型会有瑕疵
  （GL 上下文已按 `setStencilBufferSize(8)` 准备，接 stencil 只差一层）

## 8. 资源预算（8 GB 显存笔记本，RTX 5060 Laptop）

| 组件 | 显存 | 备注 |
|---|---|---|
| sora-v51 Q5_K_M（Ollama） | ≈5.4 GB | KV cache 4k 上下文约 0.3 GB |
| GPT-SoVITS v2Pro | ≈0.8–1.5 GB | `is_half: true`、`device: cuda:0` |
| whisper-small（CPU，`-t 4`） | 0 | 当前配置；延迟 2.0–2.4 s（4.9 s 音频） |
| whisper-small（GPU） | ≈1.0 GB | 与上面两项叠加会顶到 7.2 GB，不推荐 |

UI 进程本身约 150–200 MB 内存、1–3% CPU（静态立绘，无 30 fps 重绘）。

## 9. 关键取舍

- **真 AEC 而不是「说话时闭嘴」**：SpeexDSP 的 MDF 在 4.9 s 单句上给出 13 dB、
  长音 22.3 dB，推开 barge-in 的能力；代价是三条线程共享一个滤波状态（加锁），
  以及 `delayMs` 要按机器标定。8 通道以上声卡 / 蓝牙耳机会让延迟飘移，需重扫。
- **ASR 走 CPU**：显存要留给 LLM + TTS。代价是 2 s 级延迟——这是当前链路最大的瓶颈。
- **一句一请求 TTS**：并行请求会让同一张显卡上的 GPT/SoVITS 互相排队，反而抖动更大。
- **按句而不是按 token 播**：穹的回复本来就短（20–25 字），按 token 切的收益不足以抵消拼接噪声。
- **状态机只有 4 态**：任何异常都回落到 Idle，配合看门狗（3 s 空转 / 90 s 超时）避免卡死。
- **变形在 CPU、光栅在 GPU**：deformer 链和参数强耦合，搬上 GPU 等于重写运行时，
  而它只花 0.03 ms；真正贵的是逐三角形光栅化，那部分交给 GPU 后单帧从 8 ms 降到 0.8 ms。
- **宁可撤掉窗口遮罩也不用 CPU 光栅**：`setMask` 会让 `QOpenGLWidget` 掉到 6.7 fps，
  改用 `WM_NCHITTEST` 返回 `HTTRANSPARENT` 实现同样的点击穿透，帧率换回来了、视觉无差别。
