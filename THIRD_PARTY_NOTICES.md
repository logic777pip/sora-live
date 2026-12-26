# Third-Party Notices

The following components are bundled with or required by SoraLive. Their
licenses apply to those components; the project's MIT license covers only the
original source in `src/` and `scripts/`.

## SpeexDSP 1.2.1 (`third_party/speexdsp/`)

BSD-3-Clause — Copyright (c) Jean-Marc Valin / Xiph.Org Foundation.
See the license headers in `third_party/speexdsp/include/speex/*.h`.

## Cubism 2.1 C++ runtime (`third_party/live2d2/`)

MIT — C++ port of the Live2D Cubism 2.1 runtime, taken from the V2 port in
`live2d-py`. Only used to load and
animate `.moc` files; Cubism 2.1 is not the current Cubism SDK.

## whisper.cpp / ggml (downloaded, not in repo)

MIT — Copyright (c) ggml-org. `scripts/setup_runtime.ps1` downloads the
official prebuilt binaries and the `ggml-small` model from GitHub/Hugging Face.

## GPT-SoVITS v2Pro (not in repo)

MIT — used externally for TTS inference; install it yourself and point
`tts.apiDir` / `tts.pythonExe` at it.

## Qt 6

LGPLv3 / commercial — Qt runtime DLLs are deployed via `windeployqt` and are
not part of the source repository.

## Bundled character assets

- `assets/live2d/kasugano/` — Live2D model, textures, motions and sounds
- `runtime/tts/ref/sora_ref.wav` — reference voice clip

These assets remain the property of their respective rights holders and are
included for personal, non-commercial demonstration only. They are not covered
by the MIT license; do not redistribute or use them commercially without the
rights holder's permission.

## Model weights (separate Release)

LLM and TTS weights are published separately from the source repository.
They are based on Qwen2.5 (Apache-2.0) and GPT-SoVITS (MIT); see the release
notes for details. Training datasets are not published.
