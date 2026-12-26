@echo off
setlocal
cd /d "%~dp0.."

if not exist bin\SoraLive.exe (
  echo [ERROR] bin\SoraLive.exe not found. Run scripts\build.bat first.
  pause
  exit /b 1
)

rem Safety net: make sure the Qt kit we built against wins over any other
rem Qt6*.dll that may sit on PATH (conda / Anaconda are the usual suspects).
if "%QTDIR%"=="" set QTDIR=C:/Qt/6.8.3/mingw_64
if exist "%QTDIR%\bin\Qt6Core.dll" set PATH=%QTDIR%\bin;%PATH%

if not exist bin\Qt6OpenGL.dll (
  echo [WARN] bin\Qt6OpenGL.dll is missing - the app may load a foreign Qt and fail.
  echo        Run scripts\deploy.bat to fix it.
)

start "" "bin\SoraLive.exe"
endlocal
