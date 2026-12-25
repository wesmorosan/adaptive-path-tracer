@echo off
setlocal
cd /d "%~dp0"
where py >nul 2>nul
if errorlevel 1 goto python
py -3 viewer.py
goto done
:python
where python >nul 2>nul
if errorlevel 1 goto gallery
python viewer.py
goto done
:gallery
echo Opening the pre-rendered gallery. Install Python 3 to run the local render controls.
start "" "Gallery.html"
exit /b 0
:done
if errorlevel 1 pause
