# SoraLive runtime bootstrap (Windows PowerShell 5.1+)
# Downloads llama.cpp / whisper.cpp prebuilt binaries and models, creates a
# Python venv for GSV-TTS-Lite. Safe to re-run: existing files are skipped.
#
#   powershell -ExecutionPolicy Bypass -File scripts\setup_runtime.ps1
#   powershell -ExecutionPolicy Bypass -File scripts\setup_runtime.ps1 -SkipTts
#
param(
    [switch]$SkipLlama,
    [switch]$SkipWhisper,
    [switch]$SkipTts,
    [string]$LlamaVariant = "cuda",   # cuda | vulkan | cpu
    [string]$WhisperModel = "small"   # tiny | base | small | medium
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$rt   = Join-Path $root "runtime"
$dl   = Join-Path $rt "downloads"
New-Item -ItemType Directory -Force -Path $rt, $dl, (Join-Path $rt "models") | Out-Null

function Get-LatestAsset($repo, [string[]]$patterns) {
    $rel = Invoke-RestMethod -Uri "https://api.github.com/repos/$repo/releases/latest" -Headers @{ "User-Agent" = "SoraLive" }
    foreach ($p in $patterns) {
        $asset = $rel.assets | Where-Object { $_.name -like $p } | Select-Object -First 1
        if ($asset) { return $asset }
    }
    throw "No release asset matching $($patterns -join ', ') in $repo"
}

function Save-AndExpand($url, $zipPath, $dest) {
    if (-not (Test-Path $zipPath)) {
        Write-Host "  downloading $(Split-Path -Leaf $zipPath) ..."
        Invoke-WebRequest -Uri $url -OutFile $zipPath -UseBasicParsing
    }
    if (Test-Path $dest) { Remove-Item $dest -Recurse -Force }
    Expand-Archive -Path $zipPath -DestinationPath $dest -Force
}

# ---------------------------------------------------------------- llama.cpp
if (-not $SkipLlama) {
    Write-Host "[1/3] llama.cpp"
    $patterns = switch ($LlamaVariant) {
        "vulkan" { @("*win-vulkan-x64.zip") }
        "cpu"    { @("*win-cpu-x64.zip") }
        default  { @("*win-cuda-x64.zip", "*win-vulkan-x64.zip") }
    }
    $asset = Get-LatestAsset "ggml-org/llama.cpp" $patterns
    $dest = Join-Path $rt "llama.cpp"
    Save-AndExpand $asset.browser_download_url (Join-Path $dl $asset.name) $dest
    $exe = Get-ChildItem -Path $dest -Filter "llama-server.exe" -Recurse | Select-Object -First 1
    if (-not $exe) { throw "llama-server.exe not found in package" }
    Copy-Item $exe.FullName (Join-Path $rt "llama-server.exe") -Force
    Get-ChildItem -Path $exe.DirectoryName -Filter "*.dll" | Copy-Item -Destination $rt -Force
    Write-Host "  -> runtime\llama-server.exe (from $($asset.name))"
    if ($LlamaVariant -eq "cuda") {
        Write-Host "  NOTE: RTX 50 series (sm_120) needs a CUDA 12.8 build; if it falls back to CPU,"
        Write-Host "        download the CUDA 12.8 asset manually from the release page."
    }
}

# -------------------------------------------------------------- whisper.cpp
if (-not $SkipWhisper) {
    Write-Host "[2/3] whisper.cpp"
    $asset = Get-LatestAsset "ggml-org/whisper.cpp" @("*whisper-bin-x64.zip")
    $dest = Join-Path $rt "whisper.cpp"
    Save-AndExpand $asset.browser_download_url (Join-Path $dl $asset.name) $dest
    $exe = Get-ChildItem -Path $dest -Filter "whisper-server.exe" -Recurse | Select-Object -First 1
    if ($exe) {
        Copy-Item $exe.FullName (Join-Path $rt "whisper-server.exe") -Force
        Get-ChildItem -Path $exe.DirectoryName -Filter "*.dll" | Copy-Item -Destination $rt -Force
        Write-Host "  -> runtime\whisper-server.exe"
    } else {
        Write-Host "  WARN: whisper-server.exe not in this package (source build required: cmake -B build -DWHISPER_BUILD_SERVER=ON)"
    }

    $model = Join-Path $rt "models\ggml-$WhisperModel.bin"
    if (-not (Test-Path $model)) {
        Write-Host "  downloading ggml-$WhisperModel.bin (~500MB for small) ..."
        Invoke-WebRequest -Uri "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-$WhisperModel.bin" `
            -OutFile $model -UseBasicParsing
    }
    Write-Host "  -> runtime\models\ggml-$WhisperModel.bin"
}

# ----------------------------------------------------------------- GSV TTS
if (-not $SkipTts) {
    Write-Host "[3/3] GSV-TTS-Lite"
    $repo = Join-Path $rt "GSV-TTS-Lite"
    if (-not (Test-Path $repo)) {
        git clone --depth 1 https://github.com/chinokikiss/GSV-TTS-Lite $repo
    }
    $venv = Join-Path $rt "gsv-venv"
    if (-not (Test-Path $venv)) {
        python -m venv $venv
    }
    $py = Join-Path $venv "Scripts\python.exe"
    & $py -m pip install --upgrade pip
    & $py -m pip install torch torchvision torchaudio --index-url https://download.pytorch.org/whl/cu128
    & $py -m pip install gsv-tts-lite
    & $py -m pip install -r (Join-Path $repo "API\requirements.txt")
    Write-Host "  -> runtime\gsv-venv\Scripts\python.exe"
    Write-Host "  start manually: cd $repo\API; $py personal_api.py"
}

Write-Host ""
Write-Host "Done. Edit bin\config.json:"
Write-Host "  llm.serverExe  = runtime/llama-server.exe"
Write-Host "  asr.serverExe  = runtime/whisper-server.exe"
Write-Host "  asr.modelPath  = runtime/models/ggml-$WhisperModel.bin"
Write-Host "  tts.pythonExe  = runtime/gsv-venv/Scripts/python.exe"
Write-Host "  tts.apiDir     = runtime/GSV-TTS-Lite/API"
