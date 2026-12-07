@echo off
rem Makes the SaveRelay Hub start by itself (with no window) every time you log in to Windows.
cd /d "%~dp0"
set "LNK=%APPDATA%\Microsoft\Windows\Start Menu\Programs\Startup\SaveRelay Hub.lnk"
if exist "%LNK%" (
  del "%LNK%"
  echo SaveRelay Hub will no longer start with Windows.
) else (
  powershell -NoProfile -Command "$s=(New-Object -ComObject WScript.Shell).CreateShortcut($env:LNK); $s.TargetPath='wscript.exe'; $s.Arguments='\"%~dp0Start SaveRelay Hub (no window).vbs\"'; $s.WorkingDirectory='%~dp0'; $s.Save()"
  echo Done! SaveRelay Hub now starts by itself when you log in.
  echo Run this file again to turn it off.
  wscript.exe "%~dp0Start SaveRelay Hub (no window).vbs"
  timeout /t 2 >nul
  start "" http://localhost:8642/
)
pause
