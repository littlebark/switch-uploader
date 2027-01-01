@echo off
setlocal
cd /d "%~dp0"

set DEVKITPRO=C:\devkitPro
set DEVKITA64=C:\devkitPro\devkitA64
set DEVKITARM=C:\devkitPro\devkitARM
set PATH=C:\devkitPro\tools\bin;C:\devkitPro\devkitA64\bin;C:\devkitPro\devkitARM\bin;%PATH%

make %*
if errorlevel 1 exit /b %errorlevel%
