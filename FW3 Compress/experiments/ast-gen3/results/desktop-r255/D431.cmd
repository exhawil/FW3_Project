@echo off
cd /d "%~dp0"
powershell -NoProfile -File independent.ps1 431 2 254,257 easy_lead,hard_lead,mixed_lead,easy_tail || exit /b 1
exit /b 0
