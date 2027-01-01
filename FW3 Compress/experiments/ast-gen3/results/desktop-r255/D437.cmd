@echo off
cd /d "%~dp0"
powershell -NoProfile -File independent.ps1 437 2 257,254 easy_tail,mixed_lead,hard_lead,easy_lead || exit /b 1
exit /b 0
