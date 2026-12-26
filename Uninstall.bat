@echo off
title Remove Mousiki
echo Close Mousiki first. Your music and settings are kept.
pause
rmdir /s /q "%LOCALAPPDATA%\Programs\Mousiki"
powershell -NoProfile -Command "foreach($d in [Environment]::GetFolderPath('Desktop'),[Environment]::GetFolderPath('Programs')){Remove-Item (Join-Path $d 'Mousiki.lnk') -ErrorAction SilentlyContinue}"
echo Removed.
pause
