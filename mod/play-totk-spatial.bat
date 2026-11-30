@echo off
rem TotK Spatial Audio launcher. Put this file next to the patched eden.exe and set the game
rem path at the bottom (or set TOTK_GAME before running). Output goes to the audio device chosen
rem in Eden's settings (Audio > Output engine: Spatial).
rem   F3 in game = toggle Spatial (hybrid) <-> Vanilla (a voice announces each mode).
rem   F7 in game = toggle Spatial only (mute 5.1 bed) <-> Full mix, to verify what is in Atmos.
rem
rem   EDEN_SPATIAL_RENDER   bed     = positions panned across 7.1.4 virtual speakers (headphones)
rem                         objects = each sound sent as its own Atmos/DTS:X object
rem                         hybrid  = point sources as objects, wide/ambient sounds in the bed
rem   EDEN_SPATIAL_OBJECT_DB          volume trim for positioned sounds, dB
rem   EDEN_SPATIAL_HEIGHT_CROSSOVER   elevation (deg) at which a sound is fully in the overhead
rem                                   speakers: 45 = standard, lower = more height content
rem   EDEN_SPATIAL_DECORRELATION      0-0.7 spaciousness of big multi-point sounds
rem                                   (waterfalls, rivers); 0 = off, 0.45 = old default
rem   EDEN_SPATIAL_REAR_WIDTH         0-1, optional headphone rear widening (0 = exact angles)
rem   EDEN_SPATIAL_FALLOFF_RANGE      0.5-4.0, stretches TotK's 3D sound falloff distance
rem                                   (1.0 = vanilla, 1.75 = 75%% longer hearing falloff range)
rem   EDEN_SPATIAL_VANILLA_SPREAD     0-1, how much of TotK's own spread multi-emitter ambience
rem                                   (grass, leaves) keeps; single sounds are always exact
rem   EDEN_SPATIAL_NEAR               meters; sounds closer than this surround you instead
rem                                   of pointing (stops near-camera sounds flicking around)
rem   EDEN_SPATIAL_HANDBACK           1 = (experimental, misfires) sounds whose direction jumps
rem                                   go back to TotK's own pan; 0 = always positioned
rem   EDEN_SPATIAL_REAR_SPREAD        0-1, blend sounds behind you into TotK's own mix
rem   EDEN_SPATIAL_SURROUND_BACK      0-0.5, share of 5.1 bed surrounds sent to 7.1 BackLeft/Right
rem                                   (0.30 matches ITU 5.1 +-110 deg; 0 = sides only)
rem   EDEN_SPATIAL_REVERB_HEIGHT      0-1.5, wet gain of TotK's reverb bus fed to the 4 Atmos
rem                                   overhead channels (TFL/TFR/TBL/TBR); 0 = ear-level only
rem   EDEN_SPATIAL_CANOPY             1 = route sky rain, distant thunder, blizzards, sky wind,
rem                                   and tree canopies overhead in 7.1.4; 0 = off
rem   EDEN_SPATIAL_CANOPY_PROFILE     headphones = layered 7.1.4 rain/trees, speakers = full
rem                                   ceiling speakers, ear = ear-level lossless rain/trees
rem   EDEN_SPATIAL_MUSIC              0 = vanilla 5.1 bed music
rem                                   1 = multi-stem scores & vertical highlights (skydive, sky
rem                                       islands, tower launch, fanfares, dragons) in Atmos
rem                                   2 = full Atmos music covering all 1,009 BGM tracks (default)
rem   Objects mode only:
rem   EDEN_SPATIAL_OBJECT_DISTANCE    object distance in meters (1 sounded best on headphones)
rem   EDEN_SPATIAL_REAR_EQ            optional headphone rear-tone boost, dB (0 = off, default)
set EDEN_SPATIAL_RENDER=hybrid
set EDEN_SPATIAL_OBJECT_DB=0
set EDEN_SPATIAL_HEIGHT_CROSSOVER=30
set EDEN_SPATIAL_DECORRELATION=0.55
set EDEN_SPATIAL_REAR_WIDTH=0
set EDEN_SPATIAL_FALLOFF_RANGE=1.75
set EDEN_SPATIAL_VANILLA_SPREAD=1
set EDEN_SPATIAL_NEAR=0.75
set EDEN_SPATIAL_HANDBACK=0
set EDEN_SPATIAL_REAR_SPREAD=0
set EDEN_SPATIAL_SURROUND_BACK=0.30
set EDEN_SPATIAL_REVERB_HEIGHT=0.45
set EDEN_SPATIAL_CANOPY=1
set EDEN_SPATIAL_CANOPY_PROFILE=headphones
set EDEN_SPATIAL_MUSIC=2
set EDEN_SPATIAL_OBJECT_DISTANCE=1
set EDEN_SPATIAL_REAR_EQ=0
if not defined TOTK_GAME set "TOTK_GAME=C:\Games\TotK.xci"
if exist "%TOTK_GAME%" goto run
echo Game not found: "%TOTK_GAME%"
echo Edit TOTK_GAME at the bottom of this file.
pause
exit /b 1
:run
cd /d "%~dp0"
start "" eden.exe -g "%TOTK_GAME%"
