# 故障排查

## A. 人格不对

| 现象 | 原因 | 处理 |
|---|---|---|
| 自称 Qwen / 客服腔 | system 没发出去，或 Qwen2.5 模板注入了默认 system | 设置→模型→System 人设，确认非空；复现：不带 system 请求 `你好`，会得到「您好！有什么可以帮助您的吗？」 |
| 把「悠」当第三人称（「你找悠？他出去了」） | 用户消息没加 `悠：` 前缀 | 设置→「用户消息前缀」保持 `悠：`；改前缀后必须重启会话（清空历史） |
| 只回「……嗯。」一句 | `num_predict` 或历史被截断 | `maxTokens` 保持 ≥224；历史轮数 8 足够 |
| 偶尔「我妹妹 / 你的双胞胎姐姐」 | v5.1 剩余 5.6% 所有格翻转，数据层面问题 | 客户端不改写，避免破坏人格；需要彻底修只能补数据重训 |
| 说到一半跑偏成旁白 / 喘息 | 停止符没生效 | 确认 `stop` 含 `<|im_end|>`、`<|im_start|>`；llama.cpp 若忽略 stop，检查是否用了 chat template 覆盖 |

## B. 模型不会停

`finish_reason=length` 且内容开始复读 → 说明模型没学会输出 `<|im_end|>`。
sora-v51 已修（v1 的 `emit()` 把 EOS 排除在 loss 之外的 bug），如果换回旧模型会出现。
客户端兜底：`max_tokens=224` + `stop` 双保险，并把超长回复按句切分，避免一次念 200 字。

## C. LLM 起不来

1. `runtime\llama-server.exe` 不存在 → 跑 `scripts\setup_runtime.ps1`，或把 `serverExe` 指到已有构建。
   默认配置走 `llm.backend=ollama`，不依赖 llama-server。
2. 显存不足 / 直接崩：
   ```bat
   llama-server.exe -m runtime\models\sora-v51-q5_k_m.gguf --host 127.0.0.1 --port 8080 ^
       -c 4096 -ngl 99 -np 1
   ```
   - `-ngl 99` 全量上 GPU；8 GB 卡若 OOM，降到 `-ngl 20` 或 `-c 2048`。
   - **RTX 50 系（sm_120）需要 CUDA 12.8 的构建**；旧包会回落到 CPU（首字 2 s+）。
3. 端口被占：程序按 URL 端口拉起进程，`baseUrl` 与 `--port` 要保持一致。
   `EngineManager` 会**先探活再拉起**，所以手动起的服务不会被抢端口。
4. 手动验证：
   ```bat
   curl http://127.0.0.1:8080/health
   curl http://127.0.0.1:11434/api/tags        &rem Ollama 回退可用性
   ```

## D. 没声音 / 只有半句（GPT-SoVITS）

| 检查点 | 说明 |
|---|---|
| TTS 状态灯 | 仪表盘 TTS 不是绿色 → `/docs` 探活失败，先手动起 `api_v2.py` 看报错 |
| 200 但没音频 | **`ref_audio_path` 用了相对路径**。`api_v2.py` 会按自己的 CWD 解析，传相对路径就是空音频。客户端已强制转绝对路径，改代码时别退回去 |
| 中文读出日语腔 | `prompt_lang` 与参考音语言必须一致（现在是日语参考音 `ja`）。想改善就换一条中文参考音 + `prompt_lang=zh` |
| 首包特别慢（>3 s） | `streaming_mode` 不是 3，或 `text_split_method` 不是 `cut0`；也可能是显存不足退回了 CPU |
| 声音断断续续 | 并行请求让 GPT/SoVITS 排队。确认是「一句一请求」，别改成并发 |
| 只有第一句 | `endOfUtterance` 提前触发或 `cancel` 被调用；看日志里的「本轮 N 句」是否符合预期 |
| 端口被占（`Errno 10048`） | 已修的坑：`startAll()` 曾无脑拉进程。现在先 `probeAndStart()`，探活成功就不再启动第二个 |

## E. 识别不准 / 一直触发

- **凭空冒出一句完整的话**（内容还不像人说的）：
  1. whisper-server **必须带 `--no-context`**。默认会把上一段的识别结果当作 context，
     桌面场景里 VAD 常送进 1 s 噪声块，模型会把上一句复读出来。
  2. 客户端还有一层「短句复读抑制」：<2 s 且与上次一字不差 → 丢弃并记日志。
  3. 仍出现就提高 `minSpeechMs`（450 → 700）或 `vadThreshold`。
- **一直触发**：`vadThreshold` 调高（0.018 → 0.03）；或关掉「默认常听」用 `Ctrl+Alt+M` 手动开关。
- **说话被截断**：`silenceMs` 650 → 900。
- **识别成「请不吝点赞 / 字幕由… / 谢谢观看」**：whisper 静音幻觉，`looksLikeAsrHallucination`
  已覆盖常见模板句；换成 `ggml-small` 以上模型也能缓解。
- **输出繁体字**：正常。whisper 中文常出繁体，客户端用内置 OpenCC `t2s` 表转简体。
  如果发现漏转的字，那是「一对多映射」被跳过的（如「乾」），可以在 `TtsTable` 生成脚本里单独补。
- **中文识别差**：确认 `language=zh` 且模型不是 `*.en`；`base` 对中文明显不够。

## F. 回声 / 打断（SpeexDSP AEC）

现象与处置：

| 现象 | 原因 | 处置 |
|---|---|---|
| 穹说话时把自己说的又当成用户输入 | AEC 没生效，或 ERLE 太低 | 看日志 `[VAD] speech start ... aec_erle`；低于 6 dB 见下面「ERLE 低」 |
| 明明在放音，却完全打断不了 | 残留门限抬得太高 | 调低 `aec.bargeInWhileSpeaking` 外的 `vadThreshold`，或把 `aec.filterMs` 降到 240 |
| 放音期间频繁误触发 | `m_playResidual` 还没收敛（刚启动的 1–2 s） | 正常，收敛后自动抬高门限 |

**ERLE 低（<6 dB）的排查顺序**：

1. **`aec.delayMs` 与机器不匹配**。默认 120 ms 是参考环境（板载声卡 + 扬声器）的实测值。
   换机器 / 换蓝牙耳机 / 开音效增强都会变。把 `delayMs` 在 `0 / 60 / 120 / 180 / 240 / 300`
   扫一遍，取 `bin/logs/sora-live.log` 里 `aec_erle` 最高的一组。
2. **参考信号不同源**。播放链路 32k→16k 与参考路径必须用同一个 Speex 重采样器。
   曾经为了省事在参考路径用线性插值，ERLE 从 13 dB 掉到 4 dB。
3. **`chunkWritten` 被改成排队连接**。必须是 `Qt::DirectConnection`，
   否则参考信号晚于实际播放，延迟线直接失配。
4. **`filterMs` 太小**。480 ms 覆盖大多数房间混响；空旷房间/大音量可试 800–1200 ms
   （CPU 开销线性增长，16000 Hz 下 1200 ms ≈ 19200 taps）。
5. 有 AEC 时**不要**再开 `muteWhileSpeaking`：那会让 barge-in 失效。

离线自检（不需要声卡）：

```bat
set SORALIVE_AEC_TEST=1
set SORALIVE_AEC_GAIN=0.3       &rem 回声增益（0.3 ≈ -10 dB）
set SORALIVE_AEC_DELAY=120      &rem 人为延迟
set SORALIVE_AEC_NOISE=120      &rem 噪声幅度（≈-49 dBFS）
set SORALIVE_AEC_REF=docs\selftest_tts.wav
bin\SoraLive.exe
type docs\aec_test.txt          &rem 看 erle_db 与 aec_erle_db
```

参考基线：4.9 s 单句 **13.0 dB**，29.4 s 长音 **22.3 dB**。明显低于这个数就是上面某一项出了问题。

## G. 崩溃

1. 先看 `bin\logs\crash.log`。`CrashGuard` 会写：异常码、出错模块与偏移、`StackWalk64` 调用栈、
   `SymFromAddr` 出来的符号名与行号。
2. 只有「进程启动 pid=…」一行 → 没崩，是正常退出。
3. 已知历史问题（已修）：`SpeechBubble::fadeTo` 里 `m_fade` 指向带 `DeleteWhenStopped` 的动画，
   动画自销毁后指针悬垂，下一次 `fadeTo` 调 `m_fade->stop()` → `0xC0000005`，
   **固定运行约 45 秒必崩**。修法是先取旧指针置空，并连 `destroyed` 保证置空。
4. **启动弹「无法定位程序输入点 `?glStencilOp@QOpenGLFunctions@@QEAAXIII@Z` 于动态链接库
   `C:\conda\Library\bin\Qt6OpenGL.dll` 上」，点确定就退出**：
   这不是崩溃，是**加载到了别人的 Qt**。Windows 先找 exe 目录，找不到就按 PATH 顺序找，
   PATH 上 `C:\conda\Library\bin` 排在最前面，那里的 Qt 是另一套构建，缺当前 exe 需要的导出符号。
   - 根因：`QT += opengl openglwidgets` 之后 `bin\` 里没有 `Qt6OpenGL.dll` /
     `Qt6OpenGLWidgets.dll`——重编 exe 后没再跑 `windeployqt`（旧 `build.bat` 把它的输出
     `>nul` 了，失败也看不见）。
   - 修法：`scripts\deploy.bat`，或直接重跑 `scripts\build.bat`（现在会强校验
     `Qt6Core/Gui/Widgets/Network/OpenGL/OpenGLWidgets` + `platforms\qwindows.dll` 六个依赖，
     缺一个就报错退出）。
   - 自查：`objdump -p bin\SoraLive.exe | findstr "DLL Name"` 列出的每个 DLL 都要能在 `bin\` 里找到。
   - `scripts\run.bat` 现在会把 `%QTDIR%\bin` 插到 PATH 最前面兜底，`bin\` 里缺 DLL 时也会先告警。
   - **不要**把 `bin\` 里的 DLL 换成 conda 版本，也不要靠全局改 PATH 硬修；exe 目录优先级才可靠。
     真要验证符号是否齐全，`objdump -p bin\Qt6OpenGL.dll | findstr glStencilOp`。

## H. 界面

- **立绘完全不显示（只剩一片空白/一团影子）**：
  历史 bug，已修。`PetRenderer::paint()` 用「底部中心锚点」写了 `(-w/2, -h)` 的局部坐标，
  但 `paintEvent` 并没有把画笔平移到窗口底部中心，整幅图画到了窗口上方（可视区外）。
  现在直接按窗口矩形绘制。**改这里时注意**：窗口尺寸恒等于 `scaledFor()` 的结果，
  宽高比与原图一致，不需要再做锚点换算；`alphaMask()` 用的是同一份缓存图，改绘制就必须同步改遮罩，
  否则点击区域会和画面对不上。
- **点了图标却没有任何反应**：单实例机制生效了——说明已经有一个在跑，它会被唤到最前。
  想确认是不是这个原因，看 `logs/sora-live.log` 里有没有「收到第二个实例的唤醒请求」。
  管道名是 `SoraLive.DesktopPet`；上一次异常退出留下的僵尸管道会在下次启动时自动清理。
- **被别的窗口盖住**：设置→形象与交互→「始终保持在最前层（所有窗口）」。
  关掉后所有窗口回到普通层叠；开启时每 2 s 会用 `SetWindowPos(HWND_TOPMOST)` 重新压一次。
- **点不到 / 点穿**：透明区域默认穿透（按 alpha 生成 `QRegion` 遮罩）。想整块可拖拽，设置里关闭「透明区域点击穿透」。
- **桌宠消失**：`Ctrl+Alt+H` 或托盘单击切换；位置保存在 `config.json` 的 `ui.pos`，删掉该字段即回到右下角。
- **环形菜单不出现**：菜单是 `Qt::Popup`，若被其他全屏独占程序（游戏）挡住，先退出全屏。
- **环形菜单被立绘盖住 / 点不到**：这是 `Qt::Popup` 不带 `WS_EX_TOPMOST` 导致的（立绘置顶后就压在它上面）。
  已修：菜单弹出时自己 `SetWindowPos(HWND_TOPMOST)`，置顶看门狗也把它排在最后处理。
  若仍旧被盖，检查是不是有别的程序也在周期性抢 TopMost。
- **环形菜单跑到立绘旁边了**：设计如此。菜单 400×400，压在立绘身上会挡住画面，
  所以优先落到立绘右/左/下/上的空位；四个方位都放不下（立绘开得很大）时才叠回鼠标点，
  这时靠层序保证可点。想要菜单居中，把 `ui.petHeight` 调小即可。
- **大小改不了 / 改完跳位置**：尺寸走 `ui.petMinHeight`–`ui.petMaxHeight`（默认 220–1000）。
  设置页滑杆会实时预览（`sizePreview`），`setAvatar`/`applyPetHeight` 都保持窗口中心不动。
- **高 DPI 模糊**：Qt6 默认按系统缩放渲染；如需固定 100%，设置 `QT_SCALE_FACTOR=1`。

## I. 记忆

- **说了「记住 …」，但下次问她想不起来**
  先看日志有没有 `[MEM] 直接记下 #xxxx`。没有就是规则层没命中——检查句子是不是被 ASR 识别成了
  别的字（「记住」被识别成「技术」之类）。命中后看库：`bin/memory/store.json` 里应该有这条。
- **库里有记录，问的时候还是答"不知道"**
  - 看 `[MEM] 预检索命中 N 条`。没有这行说明检索没命中：这句和那条记忆的 2-gram 重叠太低。
    把记忆写得更具体一点（「下周三去医院复查牙齿」比「去医院」好检索得多）。
  - 有这行但回答跑偏：`memory.indexItems` 调小（默认 12）。索引条目太多会稀释注意力。
- **记忆变多后回复明显变慢**
  这是 system prompt 变长的代价。`memory.indexItems` 降到 4–6，或凑够一批后手动清理旧的。
- **同一件事存了两三条**
  写入有重叠系数判重（0.65 + 至少 3 个 2-gram），但只对**同一轮内**生效。
  跨天的不同说法（「牙疼」「去医院复查牙齿」）会被当成两件事——这是有意的，
  强行合并会丢信息。要清就在 `store.json` 里删。
- **模型把 `[[记住: …]]` 念出来了**
  说明它把标记写在了正文中间而不是单独一行。`LlmClient` 会在流里遇到 `[[` 就暂停推送并撤回，
  正常不会漏；如果真漏了，看 `memory.toolRounds` 是不是被设成 0（那样第二轮不会触发）。
- **不想让模型自己记**
  设置 → 形象与交互 → 记忆，关掉「启用记忆笔记」。关掉后 `[[...]]` 会被当普通文本剥离，不执行。
- **想清空记忆**
  删除 `bin/memory/store.json`（或托盘的「记忆笔记…」打开后清空 `items` 数组）。
  注意这是**全部**长期记忆，不可恢复。

## I2. Live2D 立绘

**立绘回退成占位图 / 日志报「目录内没有 model3.json / model.json」**
`ui.avatar` 指向的应该是**模型目录**（里面放 `model0.model3.json`），或直接给 `.model3.json`。
相对路径按 `bin/` 解析，也支持写 `assets/...`（会往上找一层到工程根）。

**「这是 Cubism 3 的 moc3，本运行时只处理 2.1 的 .moc」**
模型本体以 `moc3` 开头就是 Cubism 3+，本运行时解析不了。
要么换 2.1 素材（`.moc`），要么自己拿 Cubism Editor 导出 moc3 后换 Native SDK。

**模型显示不全 / 只到裙子**
先看裤袜——这套模型的裤袜是深灰色，在深色桌面上跟背景糊在一起，容易被当成被裁掉了。
真要确认，用浅色壁纸或打开模型目录里的贴图对照。

**姿态僵硬、头发不动**
物理靠 `physics.json`（`physics_hair` 数组）驱动，日志里应该有
`Live2D: 物理 4 条链 — hair_front, hair_side, hair_back, cloth_side`。
若那行是 0 条链，多半是目标参数（`PARAM_HAIR_FRONT` 等）不在 `.moc` 里，
日志会跟着一条 `物理目标参数 xxx 不在模型里` 的告警。
另外幅度本来就不大：源是头部角度 ±30°、`scale=0.022`，输出约 ±0.1，
看起来是「头发轻微滞后」，不是大幅甩动。想确认它在跑，用
`SORALIVE_L2D_TRACE=1 SORALIVE_L2D_SWEEP=1`，日志里的 `hair=(...)` 会随视线摆动变化。

**画面卡在 6~7 fps**
几乎一定是窗口被 `setMask` 了。`QOpenGLWidget` + 带 region 的 layered window，
每帧 flush 都要按区域合成，实测从 30 fps 掉到 6.7 fps。
本项目在 GPU 生效后会 `clearMask()`，改用 `WM_NCHITTEST` 返回 `HTTRANSPARENT`
做点击穿透；如果你的改动里又调回了 `setMask`，就是这个原因。

**GL 起不来 / 只想用 CPU**
日志里搜 `Live2D GL:`，正常会打印 `4.6.0 ... | Intel(R) UHD Graphics 770` 和「上传纹理 1 张」。
初始化失败 700 ms 后会自动隐藏 GL 控件并回退 CPU 光栅（日志有「回退 CPU 光栅」）。
想强制 CPU：设环境变量 `SORALIVE_NO_GL=1`。

**动作不触发**
命中判定用 `hit_areas` 里的 `D_REF.HEAD/BODY/SKIRT` 对应 drawable 的顶点包围盒。
点中了会有 `tapped` 日志对应的动作组 `tap_head` / `tap_body` / `tap_skirt`，
播完自动回 `idle`。若模型没有 `hit_areas`，点了只会走默认的摸摸短句。

**CPU 占用偏高**
正常情况下 GPU 后端整进程约 11% 单核（实测 i7 + UHD 770）。
如果看到 30% 以上，说明走的是 CPU 光栅路径（单帧 8 ms），查上一条。
滚轮连续缩放时会有一点点卡：遮罩 / 命中区要用 CPU 渲染一帧再算 `QRegion`，
已做 260 ms 防抖，停下来才重算。

## I3. 说话后反应慢 / 嗓子哑了 / TTS 没声音

**说完话要等十几二十秒才有回应**
先看日志里的 `[ASR] xxxx ms`。正常 **2–2.6 s**；到 20 s 就是 `whisper-server` 退化了
（进程跑久了，OpenMP 线程被系统挪到 E-core；`PriorityClass` 仍是 Normal，看不出来）。
从 2.4 s 退化到 21 s 只发生在同一个长期运行的进程上，重启即恢复。
现在 `EngineManager` 会在**连续两句 > 9 s** 时自动杀掉重启，并在 `bin/logs/sora-live.log`
里留一行 `[ENG] 结束占用 :8081 的进程 pid=…`。手动复现：

```bat
curl -s -X POST http://127.0.0.1:8081/inference -F "file=@某16k.wav" -F "response_format=json" -w " %{time_total}\n"
```

**一直「……嗓子哑了。」但仪表盘写着 TTS 就绪**
旧版的健康检查只 `GET /docs`——uvicorn 活着就算就绪，可 `/tts` 可能每次 500。
两个典型成因，都已经在代码里堵掉了：
1. **孤儿进程的 stdout 管道断了**。SoraLive 被强杀/崩溃后，它拉起的 `api_v2.py` 还活着，
   `print()` 写一个已经关掉的管道会抛 `OSError`，而 `api_v2.py` 的 `print` 在 `try` 之外
   → **每一次 /tts 都返回纯文本 500**（4 ms 就返回，`docs=200` 一切正常）。
   现在子进程输出直接落 `bin/logs/tts-api.log`，不再走管道。
2. 参考音频不存在。`tts.refAudio` 指向的文件没了，`api_v2` 会 400/500。
   启动时会打 `[TTS] 参考音频缺失：…` 并自动回退到 `promptAudio` / `speakerAudio`。

现在的判定是**真实合成一次**（"嗯。"，非流式，30 s 超时）才算「就绪 · 合成自检通过」；
连续两次硬失败会走 `/control?command=exit` + `taskkill` 后重启（30 s 内只恢复一次，防抖）。

排查顺序：
1. `bin/logs/tts-api.log` 尾部找 `Traceback`（这是完整服务端报错）。
2. `curl "http://127.0.0.1:9880/control?command=exit"` 让残留实例退出，托盘「重新拉起引擎」。
3. 看 `sora-live.log` 里的 `TTS 失败: …`，现在会带上服务端的 `message` / `Exception`。

**回复慢、但显卡看起来没跑满**
不是 GPU 慢，是**显存分配**问题。8 GB 卡上的三种状态：

| 配置 | `nvidia-smi` | LLM 吞吐 |
|---|---|---|
| TTS 在 GPU + ollama 默认 offload | 7.7 / 8.1 GB | 4.7 tok/s |
| TTS 在 GPU + `llm.numGpu=99` | 8.7 GB（超额） | 起不来或更慢 |
| TTS 走 CPU + `llm.numGpu=99` | 6.5 / 8.1 GB | **58–62 tok/s** |

- `llm.numGpu` 必须是 99：**不给的话 ollama 只 offload 一部分层，只有 21 tok/s**，
  而 `ollama ps` 照样显示 `100% GPU`，非常容易误判。
- `tts.device` 默认 `cpu`（对应 `runtime/tts/tts_infer_sora_cpu.yaml`）。想让 TTS 回 GPU
  就把 `tts.device` 改成 `cuda`，同时把 `llm.numGpu` 降到 24 左右，别让两边把显存挤爆。
- 验证命令：`curl -s http://127.0.0.1:11434/api/generate -d '{"model":"sora-v51","prompt":"你好","stream":false,"options":{"num_predict":32,"num_gpu":99}}'`
  看返回里的 `eval_count / eval_duration`。

## J. 日志与复现

```
bin\logs\sora-live.log          启动、麦克风、AEC、VAD、ASR、TTS、引擎状态、错误
bin\logs\crash.log              崩溃栈（只有启动标记 = 没崩）
bin\logs\chat-YYYYMMDD.jsonl    每轮 user/assistant 原文（便于回看人格漂移）
```

日志由 `AppLog` 统一接管：`qInfo`/`qWarning` 全部落盘（GUI 子系统没有控制台，
不接管就一条诊断都看不到）。`qDebug` 默认丢弃，需要时设 `SORALIVE_DEBUG=1`。

一次正常对话的日志长这样：

```
[22:17:14.973] SoraLive 启动完成 · 后端 ollama · 立绘 .../sora_placeholder.png
[22:17:15.076] 麦克风 已就绪 · 16kHz/mono · AEC 480 ms 滤波 / 120 ms 延迟
[22:17:36.981] 拾到一句话，156796 字节
[22:17:38.974] [ASR] 1991 ms · 嗯,坐下吧,今天回来得早。
[22:17:45.867] 回复(9.6 tok/s, 首字 5741ms): ……哦。鞋……你帮我脱一下。
[22:17:45.919] [TTS] 首包 752 ms
[22:17:47.230] [TTS] 本轮 1 句 · 3.80 秒音频 · 首包 752 ms
```

复现一次请求：

```bat
curl --noproxy "*" -F file=@sample.wav -F response_format=json -F language=zh ^
  http://127.0.0.1:8081/inference
```

> 环境变量里若有 `HTTP_PROXY`，不加 `--noproxy "*"` 会走代理然后 502。
> 这一点在 `QNetworkAccessManager` 里没影响（它读系统代理但不代理 127.0.0.1），
> 只有 curl 需要额外指定。
