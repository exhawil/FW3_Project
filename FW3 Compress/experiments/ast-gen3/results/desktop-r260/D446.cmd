@echo off
cd /d "%~dp0"
powershell -NoProfile -File pindependent.ps1 446 2 257,261 easy_lead,hard_lead,mixed_lead,easy_tail || exit /b 1
exit /b 0
