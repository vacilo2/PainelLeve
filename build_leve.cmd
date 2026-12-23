@echo off
rem Compila o Checklist Leve (so o checklist, sem DLL do Explorer). Resultado: ChecklistLeve.exe nesta pasta.
setlocal
cd /d "%~dp0"
set ZIG=zig
where zig >nul 2>nul || for /f "delims=" %%z in ('dir /s /b "%LOCALAPPDATA%\Microsoft\WinGet\Packages\zig.exe" 2^>nul') do set "ZIG=%%z"
"%ZIG%" cc -std=c11 -O2 -s -Wl,--subsystem,windows -Wall -Wextra -Wno-missing-field-initializers -Wno-macro-redefined -municode -o ChecklistLeve.exe checklist_leve.c checklist.c notion.c notes.c prints.c board.c pix.c ChecklistLeve.rc ^
  -luser32 -lgdi32 -lshell32 -ladvapi32 -ldwmapi -lole32 -luuid -lcomctl32 -lwinhttp -lcrypt32 -lgdiplus
if errorlevel 1 (echo FALHOU & exit /b 1)
echo OK: ChecklistLeve.exe
