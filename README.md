# SoraLive · 穹的桌面实时对话

基于 **sora-v51**（Qwen2.5-7B QLoRA，春日野穹人设）的 Windows 桌面桌宠：
说话即对话，语音进、语音出，全程本地推理。

> **免责声明**
> 本项目仅供个人学习、研究和技术交流使用，禁止任何商业用途。
> 项目中涉及的《缘之空》角色形象、Live2D 模型、角色参考音及模型权重等，版权均归原作者及权利方所有。
> 若相关权利方认为本项目侵犯了您的合法权益，请通过 GitHub Issues 联系，我们会在核实后立即删除相关内容。
>
> *This project is for personal study and research only, not for commercial use.
> All rights to third-party characters, Live2D models, voice references and model weights belong to their respective owners.
> If you are a rights holder and believe this project infringes your rights, please open an issue and we will remove the content immediately.*

| 环节 | 方案 | 实测 |
|---|---|---|
| 对话 | **llama.cpp** / Ollama（OpenAI 兼容） | 首字 **1.0–1.6 s**；**58 tok/s**（`llm.numGpu=99` 全量上卡） |
| 识别 | **whisper.cpp** `whisper-server`（CPU，`ggml-small.bin`） | 4.6 s 语音 → **2.0–2.6 s** 出文本 |
| 合成 | **GPT-SoVITS v2Pro**（`sora-e10` + `sora_e10_s2310`） | 首包 **1.0–1.6 s**，RTF ≈ 0.4（`tts.device=cpu`） |
| 回声消除 | **SpeexDSP**（MDF + 残余回声抑制） | ERLE **13.0 dB**（4.9 s）/ **22.3 dB**（29.4 s） |
| 记忆 | 本地 JSON + 中文 2-gram 检索 + 模型按需调用 | 显式「记住」当场落库；预检索命中 1–2 条 |
| 界面 | **C++ / Qt 6 Widgets** | 无边框透明悬浮窗 + 桌宠 + 环形菜单 + 仪表盘 |
| 立绘 | **Cubism 2.1 运行时 + OpenGL** + 静态图 | 直接加载 ViewerEX 风格 `model3.json`（其 `model` 指向 `.moc`）；1533 三角形 GPU 0.8 ms/帧，进程 CPU 11.3% |

---

## 1. 已实现

**桌宠**
- 无边框、透明背景，立绘按 alpha 形状裁剪，透明区域点击穿透
- **始终置顶**：桌宠 / 气泡 / 仪表盘 / 输入框 / 设置窗口统一压在最前层，2 s 用
  `SetWindowPos(HWND_TOPMOST)` 重新压一次（`WindowStaysOnTopHint` 只是同组，同组之间仍会互相压叠），
  设置里可关
- **环形菜单不跟立绘打架**：菜单是 `Qt::Popup`，天生不带 `WS_EX_TOPMOST`，一旦立绘置顶就会被压在下面、
  点都点不到。现在①弹出时对菜单自身做一次 `SetWindowPos(HWND_TOPMOST)`；
  ②置顶看门狗把菜单排在最后处理（层序 = 处理顺序，后处理的在上面）；
  ③弹出位置优先避让立绘——右/左/下/上四个方位挑第一个完全不重叠且不出屏的位置，
  实在放不下才叠上去（靠层序保证点得到）
- **单实例**：重复双击图标不会再开第二个（否则会重复拉起 whisper/GPT-SoVITS、
  叠出两个透明窗口、互相覆盖 config.json）。第二次启动只会把已有窗口唤到最前
- 左键拖拽移动（位置持久化）、单击摸摸（本地短句，不走模型）、双击开输入框、滚轮缩放、贴边自动夹紧
- **真 Live2D + GPU 渲染**：不再是静态图。`third_party/live2d2` 是 Cubism 2.1 的开源 C++ 运行时
  （MIT，取自 live2d-py 的 V2 移植），解析 `.moc` 并在 CPU 上算变形，**绘制交给 OpenGL**
  （`Live2DView`：每帧一次 VBO 上传 + 按 drawable 分批 `glDrawElements`）。
  直接吃 Live2DViewerEX 的 `model3.json`：该 JSON 的 `model` 字段指向 `.moc` 本体，
  纹理 / 动作 / 物理并列在同一个文件里，所以「一个目录 = 一个完整模型」，**不需要 moc3**。
  已接：参数驱动呼吸、随机眨眼、视线跟随鼠标、TTS 音频 RMS 驱动口型、
  `.mtn` 动作（待机循环 + 点头/拍身/掀裙三个交互动作）、按 drawable 包围盒的点击命中区域，
  以及 **`physics.json` 物理**（hair_front / hair_side / hair_back / cloth_side 四条链，
  固定 1/30 s 步长积分，转头时头发滞后摆动）。
  不再有伪动画那套呼吸浮动 / 随机眨眼 / 说话点头，地面投影也已去掉
- 系统托盘：显示/隐藏、打字对话、语音开关、仪表盘、重连引擎、设置、退出

**对话**
- 常听模式（VAD 自动断句）或打字输入；说话即打断（barge-in）正在播放的语音
- 流式 LLM → 按句切分 → 流式 TTS → 队列播放，首句不等待全文
- 对话历史（默认 8 轮）随请求回填，支持 `<|im_end|>` 停止符与 `num_predict` 上限
- 输出清洗：去特殊 token / markdown / 角色前缀，统一省略号；TTS 前剥离括号动作
- 中文 TTS 文本规整：`……` 收敛、去掉 emoji、`——` 转停顿

**语音链路**
- **SpeexDSP AEC**：播放链路写声卡的同一份 PCM 直接喂给自适应滤波器当参考信号，
  麦克风信号在进 VAD 之前先减掉回声。可打断、不用「说话时闭嘴」
- 自适应残留门限：放音期间实时估计 AEC 之后的残留能量，按 3 倍幅度（约 +9 dB）抬 VAD 门限，
  避免扬声器泄漏把自己说的话再触发一遍
- whisper 输出默认是**繁体**，统一走内置 OpenCC `t2s` 表（2843 对）转简体
- whisper 幻觉过滤：`字幕`/`谢谢观看`/`请不吝点赞` 等模板句、纯标点、超短复读
- **括号拟声保留**：whisper 把咳嗽/叹气写成 `(咳嗽)` 时不再丢弃，直接送进模型——
  她会顺着这个反应接一句，比装没听见自然得多。这类内容只上字幕、不进 TTS
  （`ttsText()` 会剥掉括号，剥空了就不合成）

**长期记忆**
- 本地 JSON（`memory/store.json`），跨会话保留；`2-gram` 检索 + 时间衰减 + 命中加权，
  不引 embedding、不多占显存
- **三层触发**，共用一套工具：
  1. **规则层**（确定性）：说「记住 …」直接落库，不等模型；提到「上次/之前/我说过」先检索
  2. **原生 tool_calls**：支持 function calling 的模型（Qwen3 等）自己调 `memory_save/search/forget`
  3. **文本协议**：不支持 tools 的角色模型（sora-v51）输出 `[[记住: …]]` / `[[回忆: …]]`，
     客户端解析后执行，再让它继续说话
- 模型发的是工具调用而不是回复时，已输出的内容会被**撤回**（气泡不是慢慢改，是重来），
  所以标记不会漏进语音
- 每轮都把命中记忆作为补充注入 system；写入做重叠系数判重（同一件事换个说法不会堆两条）

**右键环形菜单**
- 7 个扇区：说话 / 打字 / 形象 / 仪表 / 静音 / 设置 / 退出，悬停高亮 + 提示，中心显示当前状态
- 「形象」打开资源选择器（PNG/JPG/WebP 直接换；`.model3.json` 标记为待接入）
- 「设置」分四页：模型、语音、形象与交互、关于

**设置 · 大小调整**
- 「形象与交互」页新增尺寸组：滑杆 `220–1000 px` + 数字框 + 百分比显示 + 320/480/640/800 四个预设
- 拖动即时预览（`sizePreview` 信号），不改窗口锚点、不跳位置
- 与滚轮缩放双向同步（`QSignalBlocker` 防回环）

**资源仪表盘**
- CPU / 内存（系统 + 本进程）/ GPU 利用率 / 显存，四个环形仪表
- GPU 温度、功耗（`nvidia-smi`），tok/s 波形，LLM 首字、ASR 耗时、TTS 首包与 RTF
- LLM / ASR / TTS 三个引擎的实时状态灯

**工程化**
- 三个旁路引擎由程序托管：**先探活再拉起**（避免端口占用→退出→重启的死循环）、
  健康检查、异常退出自动重启（最多 2 次）、退出时按序回收子进程
- 全部参数落在 `config.json`（`version: 3`）
- 日志统一走 `AppLog`：`qInfo`/`qWarning` 全部落 `logs/sora-live.log`（GUI 子系统无控制台，
  不接管就一条诊断都看不到）
- **崩溃兜底**：`CrashGuard` 装 `SetUnhandledExceptionFilter` + `std::set_terminate`，
  写 `logs/crash.log`，含 `StackWalk64` 调用栈、模块名、`SymFromAddr` 符号与行号
- 全局热键：`Ctrl+Alt+M` 语音开关、`Ctrl+Alt+H` 显示/隐藏、`Ctrl+Alt+D` 仪表盘

---

## 2. 编译

需要 **Qt 6.5+（MinGW 套件）**。验证组合：Qt 6.8.3 mingw_64 + MinGW 13.1 + Windows 11。

```bat
scripts\build.bat
```

SpeexDSP 以源码内联（`third_party/speexdsp/`），不需要额外依赖：

```
mdf.c preprocess.c fftwrap.c filterbank.c kiss_fft.c kiss_fftr.c resample.c
```

> 不要加 `scal.c`——它只在 `VORBIS_PSYCHO` 下被引用，会拉进不存在的 `vorbis_psy.h`，且无人调用。

产物：`bin\SoraLive.exe`（自包含）。

`build.bat` 末尾会用 `windeployqt` 把 Qt 运行时拷进 `bin\`，并强校验
`Qt6Core/Gui/Widgets/Network/OpenGL/OpenGLWidgets` 与 `platforms\qwindows.dll` 六个依赖——
缺一个就报错退出。单独补部署（不重编）跑 `scripts\deploy.bat`。

> 这一步不能省：Windows 先找 exe 目录、再按 PATH 找。若 PATH 上有 conda 等其他 Qt，
> 一旦 `bin\` 缺 `Qt6OpenGL.dll`，加载器就会捡到那套不兼容的构建，弹出
> 「无法定位程序输入点 `?glStencilOp@QOpenGLFunctions@@…`」后直接退出。

---

## 3. 运行

```bat
scripts\run.bat
```

或直接 `bin\SoraLive.exe`。`run.bat` 会把 `%QTDIR%\bin` 插到 PATH 最前面兜底，
`bin\` 缺 DLL 时先告警。

首次启动生成 `bin\config.json`。默认按相对路径寻找资源（可在设置页或 `config.json` 中修改）：

| 资源 | 路径 |
|---|---|
| whisper-server | `runtime/whisper-server.exe` + `runtime/models/ggml-small.bin`（487 MB） |
| GPT-SoVITS | `runtime/GPT-SoVITS/api_v2.py`（`tts.apiDir` 指向 GPT-SoVITS 根目录），端口 9880 |
| TTS 权重 | `GPT_weights_v2Pro/sora-e10.ckpt` + `SoVITS_weights_v2Pro/sora_e10_s2310.pth` |
| 参考音 | `runtime/tts/ref/sora_ref.wav`（日语原声，`prompt_lang=ja`） |
| LLM | `runtime/models/sora-v51-q5_k_m.gguf`（`llm.backend = ollama` → `http://127.0.0.1:11434` 的 `sora-v51`，或 `llamacpp`） |

引擎缺失时程序不会崩：对应环节显示「未配置」，对话退化为纯文本气泡。

---

## 4. 操作

| 操作 | 行为 |
|---|---|
| 左键拖拽 | 移动桌宠，松开后保存位置 |
| 左键单击 | 摸摸（本地短句） |
| 双击 | 打开输入框（Enter 发送 / Esc 关闭） |
| 右键 | 环形菜单 |
| 滚轮 | 缩放立绘（220–1000 px） |
| `Ctrl+Alt+M` | 语音开关 |
| `Ctrl+Alt+H` | 显示 / 隐藏 |
| `Ctrl+Alt+D` | 资源仪表盘 |

---

## 5. sora-v51 的四条硬约束（来自上一轮微调调试）

这四条任何一条破掉，模型就会「不像穹」，代码里都做了硬编码保护，改配置时请注意：

1. **必须带训练时的 system**：Qwen2.5 模板在无 system 时会注入 `You are Qwen…`，人格直接退回基座。
   默认值就是 `Modelfile.v51` 原文（约 276 字），设置里清空会自动回填。
2. **用户消息必须带 `悠：` 前缀**：训练集 human 轮全部带此前缀；不加会把「悠」当第三人称。
3. **必须停 `<|im_end|>`**：模型只会这个结束符（v1 的 EOS 未进 loss 事故已修）。
4. **`num_predict` 不能太小**：v5.1 平均回复 22.8 字，压到 20 token 会把句子截半。默认 224。

采样默认沿用 Modelfile：`temperature 0.7 / top_p 0.9 / top_k 40 / repeat_penalty 1.1 / num_ctx 4096`。

---

## 6. 自检（无需麦克风 / 声卡）

```bat
rem AEC 离线自检：合成回声 → 跑完整链路 → 算 ERLE
set SORALIVE_AEC_TEST=1
bin\SoraLive.exe
type docs\aec_test.txt

rem 真实 LLM
set SORALIVE_SELFTEST=今天有点累
set SORALIVE_BACKEND=ollama
set SORALIVE_SELFTEST_OUT=docs\selftest_ollama.txt
bin\SoraLive.exe

rem 真实 TTS（落 wav，验证采样率与时长）
set SORALIVE_TTS_TEST=……嗯。坐下吧。
set SORALIVE_TTS_OUT=docs\selftest_tts.wav
bin\SoraLive.exe

rem 端到端：把 wav 当成"刚说完的一句话"喂进 ASR → LLM → TTS
set SORALIVE_E2E=docs\selftest_tts.wav
set SORALIVE_E2E_DELAY=22000      &rem 等服务冷启动（whisper 要载 487MB 模型）
set SORALIVE_AUTOQUIT=120         &rem 跑满 120 秒自动退出，用于稳定性长测
bin\SoraLive.exe

rem 记忆模块离线自检（不依赖任何服务：增删查 / 协议解析 / 规则层）
set SORALIVE_MEM_TEST=1
set SORALIVE_MEM_OUT=docs\mem_test.txt
bin\SoraLive.exe

rem 文本注入：等价于打字说一句，分号分隔多句，用来测记忆这类跨轮行为
set SORALIVE_SAY=记住了，我对花粉过敏;我对什么过敏来着？
set SORALIVE_SAY_GAP=20000        &rem 两轮间隔，太短会互相打断
set SORALIVE_MEM_PATH=bin\memory\test.json   &rem 指到测试库，别污染正式记忆
bin\SoraLive.exe
```

**实测（RTX 5060 Laptop 8G / Win11）**

| 项目 | 结果 |
|---|---|
| AEC ERLE（4.9 s 单句，480 ms 滤波 / 120 ms 延迟，增益 0.3 + 噪声） | **13.0 dB** |
| AEC ERLE（29.4 s 长音） | **22.3 dB**（内部统计 30.3 dB） |
| ASR（4.9 s 音频 → 文本） | **1991 / 2163 / 2333 / 2411 ms**（多次一致） |
| TTS 首包 → 播放 | **1024 / 1562 ms**（GPU / CPU 版 TTS） |
| TTS 单轮产出 | 3.80–8.81 s 音频，RTF ≈ 0.4 |
| 端到端一轮（注入语音 → 出声） | ASR 2.1 s + LLM 1.1 s + TTS 首包 1.6 s ≈ **4.8 s** |
| LLM 生成吞吐 | **58–62 tok/s**（`numGpu=99` + TTS 走 CPU）/ **21 tok/s**（默认只 offload 部分层）/ **4.7 tok/s**（TTS 占 2.2 GB 显存后分页） |
| 记忆预检索 | 命中 1–2 条，耗时 < 1 ms（纯内存 2-gram 匹配） |
| 记忆增删查自检 | 6 条样本 5 组 query 全命中、无关 query 0 命中、规则层 6/6 通过 |
| 稳定性 | 连续 120 s 无崩溃，`crash.log` 只有启动标记 |
| 子进程回收 | 退出后 `whisper-server` 无残留、8081 端口释放 |

---

## 7. 目录

```
sora-live/
├─ src/                       C++ 源码（见 docs/ARCHITECTURE.md）
│  ├─ EchoCancel.*            SpeexDSP AEC 封装
│  ├─ AppLog.*                统一日志出口
│  ├─ CrashGuard.*            崩溃栈落盘
│  ├─ MemoryStore.*           长期记忆：本地 JSON + 2-gram 检索
│  ├─ MemoryTools.*           记忆工具：schema / 文本协议 / 规则层 / 执行器
│  ├─ Live2DModel.*           Cubism 2.1 运行时封装（moc 解析 / 动作 / 参数动画 / 物理 / 贴图）
│  ├─ Live2DView.*            Live2D 的 OpenGL 后端（VBO + 分批 glDrawElements）
│  └─ T2sTable.h              简繁映射表（OpenCC 生成，2843 对）
├─ third_party/speexdsp/      SpeexDSP 1.2.1 内联源码（BSD-3-Clause）
├─ third_party/live2d2/       Cubism 2.1 C++ 运行时（MIT，取自 live2d-py 的 V2 移植）
├─ assets/
│  ├─ live2d/kasugano/        春日野穹 Live2D 模型（model0.model3.json + model_0.moc + 纹理/动作）
│  ├─ sora_placeholder.png    占位立绘
│  └─ icon.ico / icon.png     应用图标
├─ runtime/
│  ├─ README.md               旁路引擎安装与验证说明
│  ├─ tts/                    GPT-SoVITS 推理配置与参考音（ref/sora_ref.wav）
│  ├─ whisper-server.exe …    whisper.cpp（由 setup_runtime.ps1 下载，不入库）
│  └─ models/                 whisper 模型 / LLM GGUF（不入库，见 Releases）
├─ scripts/
│  ├─ build.bat               编译 + 部署（含依赖校验）
│  ├─ deploy.bat              只补部署 Qt 运行时到 bin\
│  ├─ setup_runtime.ps1       下载 whisper.cpp 与模型
│  ├─ run.bat                 启动
│  ├─ make_assets.py          黑底立绘抠图 + 图标
│  └─ mock/                   最小本地 mock 服务（开发/联调）
├─ docs/
│  ├─ ARCHITECTURE.md         模块、线程、时序、AEC 管线、协议
│  └─ TROUBLESHOOTING.md      常见故障与调参
├─ config.example.json        全量配置示例（version 3）
├─ LICENSE                    MIT（项目代码，第三方见 THIRD_PARTY_NOTICES.md）
└─ bin/                       编译产物（exe + Qt DLL + config + logs，不入库）
   └─ memory/store.json       长期记忆（可直接编辑/备份，删掉即清空）
```

---

## 8. 已知限制

- **Live2D 只支持 Cubism 2.1（`.moc`）**：`moc3` 是闭源二进制，只能由 Cubism Editor 导出，
  没有公开转换器；而 2.1 的官方 SDK 早已停止分发、且只有 32 位。所以这里走的是
  社区开源的 2.1 C++ 重实现，**不支持 moc3**。
- **渲染是混合的**：顶点变形仍在 CPU（deformer 链和参数耦合在 `Moc` 里，搬不上 GPU），
  光栅化在 GPU（OpenGL 3.2 core）。1533 个三角形单帧 GPU 约 **0.8 ms**，30 fps 稳定；
  整进程 CPU 占用 **11.3%**（对比纯 CPU 光栅的 36.1%）。
  显卡驱动不支持 / 上下文创建失败时自动退回 CPU 路径，也可用 `SORALIVE_NO_GL=1` 强制。
- **没做 clipping mask**：`GetDrawableMasks` 有数据但没走 stencil pass，眼部遮罩类模型会有瑕疵
- **表达式只有 fade 时长**：`expressions/*.exp3.json` 里没有参数表，需要 Editor 重新导出才可用
- **默认不预置 llama.cpp**：`llm.backend` 默认为 `ollama`（同一份 sora-v51 权重，
  冷启动首字要等 4–6 s 加载模型）。换 `llamacpp` + GGUF 可以省掉这段冷启动。
- **生成速度完全取决于「显存在谁手里」**（8 GB 卡，实测三种状态）：
  | 配置 | 显存 | LLM 吞吐 |
  |---|---|---|
  | TTS 在 GPU + ollama 默认 offload | 7.7 / 8.1 GB | **4.7 tok/s**（溢出分页） |
  | TTS 在 GPU + `numGpu=99` | 8.7 GB（超额） | 起不来 / 更慢 |
  | **TTS 走 CPU + `numGpu=99`** | 6.5 / 8.1 GB | **58–62 tok/s** |
  - `llm.numGpu` 默认 99：不给的话 ollama 只 offload 一部分层，**同一块卡也只有 21 tok/s**，
    比 58 差 2.7 倍却几乎看不出区别（`ollama ps` 仍显示 100% GPU）。
  - `tts.device` 默认 `cpu`：GPT-SoVITS 常驻显存约 2.2 GB，放 GPU 时把 ollama 挤进
    分页（WDDM overcommit），62 → 4.7 tok/s。挪到 CPU 只慢约 0.5 s（首包 1.0 → 1.6 s）。
  - 换 12 GB 以上的卡可以把 `tts.device` 改回 `cuda`，两边都留在 GPU 上。
- **8 GB 显存的挤占**：LLM 5.4 GB + 系统 1 GB，所以 TTS / whisper 都走 CPU（`-t 4`）。
- **AEC 依赖参考信号同源**：播放链路 32k→16k 与参考路径必须用**同一个** Speex 重采样器，
  否则 ERLE 从 13 dB 掉到 4 dB。改播放链路时注意别把重采样换掉。
- **延迟对齐需按机器调**：`aec.delayMs` 默认 120 ms，是参考声卡 + 扬声器的实测值。
  换机器如果 ERLE 明显下降，先把 `delayMs` 在 0–300 之间扫一遍。
- 唤醒词、多屏跟随、开机自启尚未做。


---

## 9. 模型权重

模型权重不随源码仓库分发，单独发布在 [Releases](https://github.com/logic777pip/sora-live/releases)：

- `sora-v51-q5_k_m.gguf`：分卷上传（每卷 < 2 GiB），下载后按说明合并，放入 `runtime/models/`
- `sora-e10.ckpt` / `sora_e10_s2310.pth`：放入 GPT-SoVITS 根目录的 `GPT_weights_v2Pro/` 与 `SoVITS_weights_v2Pro/`

whisper 模型由 `scripts\setup_runtime.ps1` 自动下载；训练数据与数据集不公开。
