@echo off
rem Builds the x64 EOS bridge into bin\v2\eos\ (eos_bridge.exe + EOS SDK DLL + x64 VC runtime). docs/v2/design/eos-core.md.
rem Needs the EOS SDK in local\eos-sdk\ (git-ignored). Run from the repo root: v2\eosbridge\build.cmd [outdir]
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set SDK=%~dp0..\..\local\eos-sdk\SDK
set OUT=%~1
if "%OUT%"=="" set OUT=%~dp0..\..\bin\v2\eos
if not exist "%OUT%" mkdir "%OUT%"
if not exist "%OUT%\obj" mkdir "%OUT%\obj"
cl /nologo /std:c++17 /EHsc /O2 /MT /W4 /wd4100 /Brepro /I"%SDK%\Include" "%~dp0main.cpp" /Fo"%OUT%\obj\\" /Fe"%OUT%\eos_bridge.exe" /link /Brepro "%SDK%\Lib\EOSSDK-Win64-Shipping.lib" || exit /b 1
copy /y "%SDK%\Bin\EOSSDK-Win64-Shipping.dll" "%OUT%\" >nul
copy /y "%SDK%\Bin\x64\xaudio2_9redist.dll" "%OUT%\XAudio2_9Redist.dll" >nul
echo built %OUT%\eos_bridge.exe
