@echo off
rem TotK Spatial Audio launcher. Put this file next to the patched eden.exe and set the game
rem path at the bottom (or set TOTK_GAME before running). Output goes to the audio device chosen
rem in Eden's settings (Audio > Output engine: Spatial).
rem DEMO: only positioned Atmos objects are audible (music/ambience bed muted),
rem and every object's height offset is exaggerated 4x. For verifying 3D by ear.
set EDEN_SPATIAL_SOLO=1
set EDEN_SPATIAL_HEIGHT=4
if not defined TOTK_GAME set "TOTK_GAME=C:\Games\TotK.xci"
if exist "%TOTK_GAME%" goto run
echo Game not found: "%TOTK_GAME%"
echo Edit TOTK_GAME at the bottom of this file.
pause
exit /b 1
:run
cd /d "%~dp0"
start "" eden.exe -g "%TOTK_GAME%"
