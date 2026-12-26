@echo off
setlocal
rem ===== adjust if your Qt lives elsewhere =====
if "%QTDIR%"=="" set QTDIR=C:/Qt/6.8.3/mingw_64
if "%MINGWDIR%"=="" set MINGWDIR=C:/Qt/Tools/mingw1310_64
rem ===========================================

set PATH=%QTDIR%\bin;%MINGWDIR%\bin;%PATH%
cd /d "%~dp0.."

if not exist "%QTDIR%\bin\qmake.exe" (
  echo [ERROR] qmake not found: %QTDIR%\bin\qmake.exe
  echo         install Qt 6.5+ MinGW kit, or edit QTDIR / MINGWDIR at top of this script
  exit /b 1
)

qmake sora-live.pro || exit /b 1
mingw32-make -j8 || exit /b 1

rem ---- deploy Qt runtime next to the exe -------------------------------------
rem Do NOT silence this step. If it fails, bin\SoraLive.exe falls back to whatever
rem Qt6*.dll it finds on PATH (e.g. a conda / Anaconda Python install) and dies with
rem "cannot locate entry point ... Qt6OpenGL.dll".
if not exist "%QTDIR%\bin\windeployqt.exe" (
  echo [ERROR] windeployqt not found: %QTDIR%\bin\windeployqt.exe
  exit /b 1
)
"%QTDIR%\bin\windeployqt.exe" --no-translations --no-opengl-sw "bin\SoraLive.exe" || exit /b 1

for %%D in (Qt6Core Qt6Gui Qt6Widgets Qt6Network Qt6OpenGL Qt6OpenGLWidgets) do (
  if not exist "bin\%%D.dll" (
    echo [ERROR] bin\%%D.dll missing after windeployqt - the app will not start.
    echo         Check that the Qt kit at %QTDIR% is complete.
    exit /b 1
  )
)
if not exist "bin\platforms\qwindows.dll" (
  echo [ERROR] bin\platforms\qwindows.dll missing after windeployqt.
  exit /b 1
)

if not exist bin\assets mkdir bin\assets
xcopy /E /I /Y assets bin\assets >nul
if not exist bin\config.json copy /Y config.example.json bin\config.json >nul

echo.
echo [OK] bin\SoraLive.exe
endlocal
