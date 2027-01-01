@echo off
cd /d "%~dp0"
powershell -NoProfile -File isolate.ps1 435 2 258,257 easy_lead,mixed_lead || exit /b 1
exit /b 0
