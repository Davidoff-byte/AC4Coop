@echo off
rem Builds AC4Hotswap.asi (32-bit, /MT). Output: hotswap\out\AC4Hotswap.asi
setlocal
set VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat
if not exist "%VCVARS%" ( echo vcvars32.bat not found & exit /b 1 )
call "%VCVARS%" >nul || exit /b 1
cd /d "%~dp0"
if not exist out mkdir out
if not exist out\obj mkdir out\obj
set IMGUI=..\third_party\imgui
cl /nologo /O2 /MT /EHa /LD /std:c++17 /W3 /DNDEBUG /I%IMGUI% /D_CRT_SECURE_NO_WARNINGS /Foout\obj\ ^
  hs_main.cpp hs_game.cpp hs_panel.cpp hs_overlay.cpp hs_chars.cpp hs_env_sa.cpp ^
  %IMGUI%\imgui.cpp %IMGUI%\imgui_draw.cpp %IMGUI%\imgui_tables.cpp %IMGUI%\imgui_widgets.cpp %IMGUI%\backends\imgui_impl_dx11.cpp ^
  /Feout\AC4Hotswap.asi /link /NOLOGO user32.lib kernel32.lib d3d11.lib d3dcompiler.lib dxguid.lib || exit /b 1
echo built %~dp0out\AC4Hotswap.asi
