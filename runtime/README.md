# runtime/

程序默认在这里找旁路引擎（相对路径会自动在 exe 目录、项目根之间解析）：

```
runtime/
├─ whisper-server.exe        whisper.cpp 的 server（已验证可用）
├─ whisper-cli.exe           命令行版，调试单文件识别用
├─ whisper-stream.exe        实时流式版（未使用）
├─ whisper.dll / ggml*.dll   whisper-server 依赖
├─ SDL2.dll
├─ models/ggml-small.bin     whisper 模型（487 MB，中文够用）
├─ tts/
│  ├─ ref/sora_ref.wav       GPT-SoVITS 参考音（日语原声 3.5 s）
│  └─ tts_infer_sora.yaml    推理配置：指向 sora 的 v2Pro 权重
├─ llama-server.exe          llama.cpp 的 server（可选，未预置时走 Ollama）
└─ dl/                       下载缓存（可删）
```

## 已部署并验证的服务

| 服务 | 启动方式 | 端口 | 状态 |
|---|---|---|---|
| whisper.cpp | `runtime/whisper-server.exe -m models/ggml-small.bin --host 127.0.0.1 --port 8081 -t 4 --no-context` | 8081 | 可用，4.9 s 音频 → 2.0–2.4 s |
| GPT-SoVITS v2Pro | `python.exe -s api_v2.py -c runtime/tts/tts_infer_sora.yaml -a 127.0.0.1 -p 9880` | 9880 | 可用，首包 0.75–1.1 s |
| Ollama | 系统服务 | 11434 | 可用，`sora-v51` 9.6 tok/s |

> `--no-context` 不是可选参数。不加的话 whisper-server 会拿上一段结果当 prompt，
> 在 VAD 送进 1 s 噪声块时直接「复读」上一句。

> GPT-SoVITS 的 `api_v2.py` 工作目录必须是 **GPT-SoVITS 根目录**（`tts.apiDir`），
> 因为它的 `configYaml`、权重的相对路径都相对该目录解析。

## tts/tts_infer_sora.yaml

```yaml
custom:
  device: cuda:0
  is_half: true
  version: v2Pro
  t2s_weights_path: .../GPT_weights_v2Pro/sora-e10.ckpt
  vits_weights_path: .../SoVITS_weights_v2Pro/sora_e10_s2310.pth
```

权重从 GPT-SoVITS 根目录下的 `GPT_weights_v2Pro/` 与 `SoVITS_weights_v2Pro/` 直接引用，
没有拷贝过来（避免重复占用）。

## 一键准备 whisper

```powershell
powershell -ExecutionPolicy Bypass -File scripts\setup_runtime.ps1 -SkipLlama -SkipTts
```

也可以把 `bin/config.json` 里的 `asr.serverExe` / `asr.modelPath` / `tts.pythonExe` /
`tts.apiDir` / `llm.serverExe` 指到已有的安装位置 —— 程序不要求这些文件都在 runtime 下。

## 手动验证

```bat
rem ASR
curl --noproxy "*" -F file=@sample.wav -F response_format=json -F language=zh ^
  http://127.0.0.1:8081/inference

rem TTS（media_type=raw → 32kHz int16 裸流，重定向到文件后可以直接当 pcm 播）
curl --noproxy "*" -X POST http://127.0.0.1:9880/tts -H "Content-Type: application/json" ^
  -d "{\"text\":\"……唔。今天有空？\",\"text_lang\":\"zh\",\"ref_audio_path\":\"<绝对路径>/sora_ref.wav\",\"prompt_text\":\"終わりにする、この関係を\",\"prompt_lang\":\"ja\",\"media_type\":\"raw\",\"streaming_mode\":3,\"text_split_method\":\"cut0\"}" ^
  -o out.pcm
```

环境若有 `HTTP_PROXY`，curl 必须加 `--noproxy "*"`，否则 502。
