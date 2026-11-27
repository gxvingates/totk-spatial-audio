@echo off
rem DEMO: only positioned Atmos objects are audible (music/ambience bed muted),
rem and every object's height offset is exaggerated 4x. For verifying 3D by ear.
set EDEN_SPATIAL_SOLO=1
set EDEN_SPATIAL_HEIGHT=4
cd /d C:\Tools\eden\build\bin
start "" eden.exe -g "B:\1) Games\Suyu\nps\TLoZ - TOTK [Game + 1.1.0]-002.xci"
