@echo off
rem TotK in Eden with real Atmos objects (spatial output on the BEACN Game channel).
rem   F3 in game = A/B toggle (high beep = spatial ON, low beep = vanilla mix).
rem
rem Tuning (edit and relaunch):
rem   EDEN_SPATIAL_OBJECT_DB        volume trim for positioned sounds, dB (e.g. 3 = +3 dB)
rem   EDEN_SPATIAL_OBJECT_DISTANCE  distance objects are placed at, meters (direction is exact;
rem                                 try 1-5; larger may sound less "close and dry" on headphones)
rem   EDEN_SPATIAL_REAR_EQ          headphone rear-tone compensation, max dB boost when a sound is
rem                                 directly behind you (try 3-9; 0 on real 7.1.4 speakers)
rem   EDEN_SPATIAL_REAR_SPREAD      0-1: how much of a sound behind you moves to TotK's own
rem                                 5.1 pan (smoother rear on headphones; 0 = pure objects)
set EDEN_SPATIAL_OBJECT_DB=0
set EDEN_SPATIAL_OBJECT_DISTANCE=3
set EDEN_SPATIAL_REAR_EQ=6
set EDEN_SPATIAL_REAR_SPREAD=0.5
cd /d C:\Tools\eden\build\bin
start "" eden.exe -g "B:\1) Games\Suyu\nps\TLoZ - TOTK [Game + 1.1.0]-002.xci"
