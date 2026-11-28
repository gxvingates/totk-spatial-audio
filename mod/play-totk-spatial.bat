@echo off
rem TotK in Eden with real Atmos objects (spatial output on the BEACN Game channel).
rem   F3 in game = A/B toggle (high beep = spatial ON, low beep = vanilla mix).
rem   EDEN_SPATIAL_OBJECT_DB: volume trim for positioned sounds, in dB (e.g. 3 for +3 dB).
set EDEN_SPATIAL_OBJECT_DB=0
cd /d C:\Tools\eden\build\bin
start "" eden.exe -g "B:\1) Games\Suyu\nps\TLoZ - TOTK [Game + 1.1.0]-002.xci"
