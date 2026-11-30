@echo off
setlocal enabledelayedexpansion
title TotK Spatial Audio - One-Click Setup

echo ============================================================================
echo   TotK Spatial Audio - Setup
echo   Genuine 3D Dolby Atmos and DTS:X for Tears of the Kingdom
echo ============================================================================
echo.
echo What this setup will do:
echo   1. Install the TotK SpatialAudio ExeFS mod (v1.0.0 and v1.1.0) into
echo      Eden's TotK mod folder (Title ID: 0100F2C0115B6000).
echo   2. Back up your Eden qt-config.ini (to qt-config.ini.bak) and set
echo      Audio Output Engine = Spatial, Output Device = Auto.
echo   3. Copy (or build, if Rust is installed) totk-spatial-launcher.exe next
echo      to eden.exe so you can configure presets and launch without .bat files.
echo.
echo Before you continue - Risks and Impact on Other Games:
echo   * Other Switch games: ZERO impact. The ExeFS mod only loads for TotK
echo     (0100F2C0115B6000). Other games continue playing normally through Eden's
echo     Spatial bed (or you can set their Output Engine to Auto per-game).
echo   * Patched Eden required: This mod ONLY works with the patched Eden build.
echo     If you ever switch back to unpatched/stock Eden, disable or delete the
echo     SpatialAudio mod first or TotK will crash on boot.
echo   * Windows Spatial Sound: Make sure Dolby Atmos for Headphones, Dolby Atmos
echo     for Home Theater, DTS:X, or Windows Sonic is enabled in Windows Sound
echo     Settings on your output device.
echo   * Isolation tip: Keep a "user" folder next to your patched eden.exe for a
echo     100%% portable install separate from any other Eden installation.
echo ============================================================================
echo.

set /p "CONFIRM=Continue with setup? (Y/N): "
if /i not "%CONFIRM%"=="Y" (
    echo Setup cancelled.
    pause
    exit /b 0
)

rem Check if Eden is running (Eden overwrites qt-config.ini on exit)
tasklist /FI "IMAGENAME eq eden.exe" 2>nul | find /i "eden.exe" >nul
if %errorlevel%==0 (
    echo.
    echo [ERROR] Eden is currently running!
    echo Please close Eden first and run setup.bat again so your audio config is not overwritten.
    pause
    exit /b 1
)

set "REPO_DIR=%~dp0"
if "%REPO_DIR:~-1%"=="\" set "REPO_DIR=%REPO_DIR:~0,-1%"

rem Auto-detect patched eden.exe
set "EDEN_DIR="
if exist "%REPO_DIR%\eden.exe" set "EDEN_DIR=%REPO_DIR%"
if not defined EDEN_DIR if exist "%REPO_DIR%\build\bin\eden.exe" set "EDEN_DIR=%REPO_DIR%\build\bin"

if not defined EDEN_DIR (
    echo.
    echo Paste the full folder path containing your patched eden.exe
    echo (or drag and drop the folder into this window and press Enter):
    set /p "EDEN_DIR=Eden folder: "
    set "EDEN_DIR=!EDEN_DIR:"=!"
    if "!EDEN_DIR:~-1!"=="\" set "EDEN_DIR=!EDEN_DIR:~0,-1!"
    if /i "!EDEN_DIR:~-8!"=="eden.exe" (
        for %%F in ("!EDEN_DIR!") do set "EDEN_DIR=%%~dpF"
        if "!EDEN_DIR:~-1!"=="\" set "EDEN_DIR=!EDEN_DIR:~0,-1!"
    )
)

if not exist "%EDEN_DIR%\eden.exe" (
    echo.
    echo [ERROR] Could not find eden.exe in: "%EDEN_DIR%"
    echo Make sure you have built or downloaded the patched Eden binary first.
    echo See README.md for build/download instructions.
    pause
    exit /b 1
)

rem Detect Eden user directory (portable user\ next to eden.exe first, else %APPDATA%\eden)
set "USER_DIR=%EDEN_DIR%\user"
if not exist "%USER_DIR%" (
    if exist "%APPDATA%\eden" (
        set "USER_DIR=%APPDATA%\eden"
    )
)

echo.
echo Using Eden folder: "%EDEN_DIR%"
echo Using user folder: "%USER_DIR%"

rem 1. Install ExeFS mod
set "MOD_SRC=%REPO_DIR%\mod\SpatialAudio\exefs"
set "MOD_DST=%USER_DIR%\load\0100F2C0115B6000\SpatialAudio\exefs"
if not exist "%MOD_SRC%\spatial-1.1.0.pchtxt" (
    echo [ERROR] Missing mod patch files in "%MOD_SRC%".
    pause
    exit /b 1
)
mkdir "%MOD_DST%" 2>nul
copy /y "%MOD_SRC%\*.pchtxt" "%MOD_DST%\" >nul
echo [OK] Installed TotK SpatialAudio ExeFS patches (1.0.0 and 1.1.0).

rem 2. Configure Eden qt-config.ini via PowerShell (clean backup + exact [Audio] update)
set "INI_FILE=%USER_DIR%\config\qt-config.ini"
mkdir "%USER_DIR%\config" 2>nul
powershell -NoProfile -ExecutionPolicy Bypass -Command ^
    "$ini = '%INI_FILE%';" ^
    "if (Test-Path $ini) {" ^
    "  $bak = $ini + '.bak'; if (-not (Test-Path $bak)) { Copy-Item $ini $bak };" ^
    "  $lines = Get-Content $ini;" ^
    "  $out = New-Object System.Collections.Generic.List[string];" ^
    "  $inAudio = $false; $sawAudio = $false; $wrote = $false;" ^
    "  foreach ($l in $lines) {" ^
    "    $t = $l.Trim();" ^
    "    if ($t -match '^\[.*\]$') {" ^
    "      if ($inAudio -and -not $wrote) { $out.Add('output_engine\default=false'); $out.Add('output_engine=4'); $out.Add('output_device\default=true'); $out.Add('output_device=auto'); $wrote = $true }" ^
    "      $inAudio = ($t -ieq '[Audio]'); if ($inAudio) { $sawAudio = $true }; $out.Add($l); continue" ^
    "    }" ^
    "    if ($inAudio -and ($t -like 'output_engine*' -or $t -like 'output_device*')) {" ^
    "      if (-not $wrote) { $out.Add('output_engine\default=false'); $out.Add('output_engine=4'); $out.Add('output_device\default=true'); $out.Add('output_device=auto'); $wrote = $true }" ^
    "      continue" ^
    "    }" ^
    "    $out.Add($l)" ^
    "  }" ^
    "  if ($inAudio -and -not $wrote) { $out.Add('output_engine\default=false'); $out.Add('output_engine=4'); $out.Add('output_device\default=true'); $out.Add('output_device=auto') }" ^
    "  elseif (-not $sawAudio) { $out.Add(''); $out.Add('[Audio]'); $out.Add('output_engine\default=false'); $out.Add('output_engine=4'); $out.Add('output_device\default=true'); $out.Add('output_device=auto') }" ^
    "  Set-Content -Path $ini -Value $out -Encoding UTF8" ^
    "} else {" ^
    "  Set-Content -Path $ini -Value @('[Audio]','output_engine\default=false','output_engine=4','output_device\default=true','output_device=auto') -Encoding UTF8" ^
    "}"
echo [OK] Configured Eden audio (Output Engine = Spatial, Device = Auto).

rem 3. Install or build the Rust configurator/launcher app
set "LAUNCHER_EXE="
if exist "%REPO_DIR%\totk-spatial-launcher.exe" set "LAUNCHER_EXE=%REPO_DIR%\totk-spatial-launcher.exe"
if not defined LAUNCHER_EXE if exist "%REPO_DIR%\launcher\target\release\totk-spatial-launcher.exe" set "LAUNCHER_EXE=%REPO_DIR%\launcher\target\release\totk-spatial-launcher.exe"

if not defined LAUNCHER_EXE (
    where cargo >nul 2>nul
    if !errorlevel!==0 (
        if exist "%REPO_DIR%\launcher\Cargo.toml" (
            echo.
            echo Building totk-spatial-launcher.exe with Rust (first build may take ~1 minute)...
            cargo build --release --manifest-path "%REPO_DIR%\launcher\Cargo.toml"
            if exist "%REPO_DIR%\launcher\target\release\totk-spatial-launcher.exe" (
                set "LAUNCHER_EXE=%REPO_DIR%\launcher\target\release\totk-spatial-launcher.exe"
            )
        )
    )
)

if defined LAUNCHER_EXE (
    if /i not "%LAUNCHER_EXE%"=="%EDEN_DIR%\totk-spatial-launcher.exe" (
        copy /y "%LAUNCHER_EXE%" "%EDEN_DIR%\totk-spatial-launcher.exe" >nul
    )
    echo [OK] Installed totk-spatial-launcher.exe next to eden.exe.
    echo.
    echo ============================================================================
    echo   Setup Complete! Opening TotK Spatial Audio Launcher...
    echo ============================================================================
    start "" "%EDEN_DIR%\totk-spatial-launcher.exe"
) else (
    echo [INFO] totk-spatial-launcher.exe was not found and Rust (cargo) is not installed.
    echo        Install Rust from https://rustup.rs and re-run setup.bat to build the GUI
    echo        launcher, or copy mod\play-totk-spatial.bat next to eden.exe.
    echo.
    echo ============================================================================
    echo   Mod and Eden Audio Setup Complete!
    echo ============================================================================
    pause
)
exit /b 0
