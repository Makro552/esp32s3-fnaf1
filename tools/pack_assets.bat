@echo off
setlocal
cd /d "%~dp0.."

set "PY_CMD="
where py >nul 2>&1 && (
    py -3 -c "import PIL" >nul 2>&1 && set "PY_CMD=py -3"
)
if not defined PY_CMD (
    where python >nul 2>&1 && (
        python -c "import PIL" >nul 2>&1 && set "PY_CMD=python"
    )
)
if not defined PY_CMD (
    echo [ERROR] Python 3 with Pillow is required.
    echo Install Python 3 from python.org, then run:
    echo   pip install pillow
    pause
    exit /b 1
)

if "%~1"=="" (
    %PY_CMD% tools\pack_assets.py
) else (
    %PY_CMD% tools\pack_assets.py "%~1"
)
set "RC=%ERRORLEVEL%"

echo.
pause
exit /b %RC%
