@echo off
cd /d "%~dp0"
powershell -NoProfile -File independentlog.ps1 430 1 257 easy_lead,hard_lead,mixed_lead,easy_tail || exit /b 1
exit /b 0
