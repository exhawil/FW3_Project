@echo off
cd /d "%~dp0"
powershell -NoProfile -File observe.ps1 432 1 257 easy_lead,hard_lead,mixed_lead,easy_tail || exit /b 1
exit /b 0
