@echo off
rem TotK in Eden with true 3D positions (spatial output on the BEACN Game channel).
rem   F3 in game = A/B toggle (high beep = spatial ON, low beep = vanilla mix).
rem
rem   EDEN_SPATIAL_RENDER   bed     = true positions panned into the 7.1.4 bed (headphones)
rem                         objects = Dolby Atmos dynamic objects (real 7.1.4 speakers)
rem   EDEN_SPATIAL_OBJECT_DB        volume trim for positioned sounds, dB
rem   Objects mode only:
rem   EDEN_SPATIAL_OBJECT_DISTANCE  object distance in meters (1 sounded best on headphones)
rem   EDEN_SPATIAL_REAR_EQ          headphone rear-tone compensation, dB (0 on speakers)
rem   EDEN_SPATIAL_REAR_SPREAD      0-1, shift sounds behind you to TotK's own pan
set EDEN_SPATIAL_RENDER=bed
set EDEN_SPATIAL_OBJECT_DB=0
set EDEN_SPATIAL_OBJECT_DISTANCE=1
set EDEN_SPATIAL_REAR_EQ=6
set EDEN_SPATIAL_REAR_SPREAD=0
cd /d C:\Tools\eden\build\bin
start "" eden.exe -g "B:\1) Games\Suyu\nps\TLoZ - TOTK [Game + 1.1.0]-002.xci"
