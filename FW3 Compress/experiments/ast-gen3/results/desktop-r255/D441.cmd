@echo off
cd /d "%~dp0"
powershell -NoProfile -File independent.ps1 441 2 259,254 easy_lead,hard_lead,mixed_lead,easy_tail || exit /b 1
exit /b 0
