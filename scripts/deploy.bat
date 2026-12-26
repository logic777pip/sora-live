@echo off
setlocal
rem Copy every Qt DLL / plugin SoraLive.exe needs into bin\ so the exe never
rem picks up a foreign Qt from PATH (conda, Anaconda, another SDK...).
rem Run this after every rebuild, or just use scripts\build.bat which calls it.

if "%QTDIR%"=="" set QTDIR=C:/Qt/6.8.3/mingw_64
cd /d "%~dp0.."

if not exist bin\SoraLive.exe (
  echo [ERROR] bin\SoraLive.exe not found. Build first.
  exit /b 1
)
if not exist "%QTDIR%\bin\windeployqt.exe" (
  echo [ERROR] windeployqt not found: %QTDIR%\bin\windeployqt.exe
  exit /b 1
)

rem windeployqt itself needs Qt + MinGW on PATH
set PATH=%QTDIR%\bin;C:/Qt/Tools/mingw1310_64/bin;%PATH%

"%QTDIR%\bin\windeployqt.exe" --no-translations --no-opengl-sw bin\SoraLive.exe
if errorlevel 1 (
  echo [ERROR] windeployqt failed.
  exit /b 1
)

set MISSING=
for %%D in (Qt6Core Qt6Gui Qt6Widgets Qt6Network Qt6OpenGL Qt6OpenGLWidgets) do (
  if not exist "bin\%%D.dll" set MISSING=%MISSING% %%D.dll
)
if not exist bin\platforms\qwindows.dll set MISSING=%MISSING% platforms\qwindows.dll
if not "%MISSING%"=="" (
  echo [ERROR] still missing after deploy:%MISSING%
  exit /b 1
)

echo.
echo [OK] Qt runtime deployed into bin\
endlocal
