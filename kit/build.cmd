@echo off
setlocal
rem Thin per-game build wrapper for starboard-nx/albw-switch on Windows.
rem Delegates to the pinned deps\starboard-ctr\kit\build.ps1 with ALBW's
rem starboard-game.json and identity variables set, as kit/build.sh does.
for %%I in ("%~dp0..") do set "ROOT=%%~fI"
if not exist "%ROOT%\deps\starboard-ctr\kit\build.ps1" (
  echo error: deps\starboard-ctr is not initialised; run: 1>&2
  echo   git submodule update --init --recursive 1>&2
  exit /b 2
)
set "STARBOARD_TITLE_NAME=A Link Between Worlds"
set "STARBOARD_TITLE_SLUG=albw"
set "STARBOARD_SD_DIR=switch/albw"
set "STARBOARD_NRO_NAME=albw.nro"
set "STARBOARD_PLUGIN_NAME=albw_title_aot.so"
set "STARBOARD_MANIFEST_NAME=albw_native_process_manifest.json"
if not defined STARBOARD_GAME_CONFIG set "STARBOARD_GAME_CONFIG=%ROOT%\kit\starboard-game.json"
if not defined STARBOARD_SUPPORTED_JSON set "STARBOARD_SUPPORTED_JSON=%ROOT%\kit\supported.json"
if not defined STARBOARD_CONFIG_DEFAULTS_DIR set "STARBOARD_CONFIG_DEFAULTS_DIR=%ROOT%\kit\config-defaults"
rem The SD card folder goes to this repository's out\ unless a second argument names another.
set "KIT_ARG1=%~1"
set "KIT_ARG2=%~2"
if not defined KIT_ARG2 set "KIT_ARG2=%ROOT%\out"
powershell -NoProfile -STA -ExecutionPolicy Bypass -File "%ROOT%\deps\starboard-ctr\kit\build.ps1"
exit /b %ERRORLEVEL%
