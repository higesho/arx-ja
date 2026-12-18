@echo off
rem Arx Libertatis 日本語化（字幕）DLL のビルド。build.bat test で確認用（cmd.txt と log.txt）
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
cd /d "%~dp0"
set O=..\build\release
set OUT=..\build\dbghelp.dll
set DEF=
set EXTRA=
if "%1"=="test" (
  set O=..\build\test
  set OUT=..\build\test\dbghelp.dll
  set DEF=/DAJP_TEST
  set EXTRA=test.c
)
if not exist %O% mkdir %O%
rc /nologo /fo %O%\alj.res alj.rc || exit /b 1
ml64 /nologo /c /Fo%O%\proxy_jmp.obj proxy_jmp.asm || exit /b 1
cl /nologo /O2 /MT /W3 /utf-8 /LD /D_CRT_SECURE_NO_WARNINGS %DEF% /Fo%O%\ proxy.c alj.c %EXTRA% %O%\proxy_jmp.obj %O%\alj.res /Fe%OUT% /link /DEF:dbghelp.def kernel32.lib user32.lib gdi32.lib || exit /b 1
