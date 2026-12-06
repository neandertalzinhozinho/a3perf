@echo off
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 (
    echo [ERROR] Failed to initialize vcvars64.bat
    exit /b 1
)
set "PATH=d:\PROJETOS\ARMA3PERFORMANCE\tools\cmake\bin;d:\PROJETOS\ARMA3PERFORMANCE\tools\ninja;%PATH%"
%*
exit /b %ERRORLEVEL%
