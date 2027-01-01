@echo off
cd /d "%~dp0"
powershell -NoProfile -File pobserve.ps1 445 1 261 easy_lead,hard_lead,mixed_lead,easy_tail || exit /b 1
exit /b 0
