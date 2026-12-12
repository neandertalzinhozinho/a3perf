@echo off
REM Autotest autonomo A3Perf: lanca o jogo, carrega missao VR com 240 IA, valida o log e fecha.
REM Uso: tools\autotest_game.bat [DurationSec]
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0autotest_game.ps1" %*
exit /b %ERRORLEVEL%
