# TotK Sound Catalog & Atmos Routing Map

TotK ships with **23,891 files** under `Sound/` (including **21,949 `.bwav` audio streams** and **1,628 `.bars` archives**).  
Every active sound carries its exact Nintendo `AMTA` asset name in memory (`holder + 0x30 -> AMTA + 0x24`), allowing the spatial audio hook to identify sounds cleanly without guessing.

## 1. True 3D World Objects & Multi-Point Emitters (Automatic)
All discrete 3D world sounds with emitter positions are rendered at their exact 3D direction and elevation (single emitters & localized stereo as dynamic Atmos objects; multi-point & wide sounds in the 7.1.4 bed):

- **Actors, Combat & Gameplay:** NPC voices, footsteps, weapons, shields, bows/arrows, Zonai devices, enemies, bosses, dragons, Koroks, torches/braziers/campfires, localized lightning strikes (`ThunderFallNear_*`).
- **Nature & Wildlife:** 90 bird assets (`Env_Bird_*`), 76 insect/cricket/cicada assets (`Env_GrassInsect_*`, `Env_Insect_*`, `Env_ForestInsect_*`).
- **Water, Lava, Sludge & Fire:** 14 waterfalls (`Env_WaterFall_Flow_*`, `Env_WaterFall_Bottom_*`), 13 water surfaces/rivers (`Env_WaterSurface_*`), mist (`Env_Water_Splash_Mist`), lavafalls & lava (`Env_Lavafall`, `Env_LavaSurface_*`), sludge (`Env_SludgeFall_*`, `Env_Sludge_Surface_*`), sand/bog (`Env_SandFlow_*`, `Env_BogSurface_*`), large fires (`Env_Fire_Big*`, `Env_GrassBurning_*`).
- **3D Storm Clouds (`Supercell_*`):** Positioned in true 3D when TotK supplies world coordinates (`Sound/Shape/Supercell`), falling back to overhead canopy if non-positional.

## 2. 3D Overhead Atmos Reverb (Automatic via `Mix 8`)
TotK routes all four wet reverb/aux buses (`Mix 4–7`, driven by `GameReverbController` / `RoomReverbController`) into a dedicated wet-only return bus (`Mix 8 -> Mix 0`).
- **Ear-level 7.1 bed:** Preserves TotK's exact 5.1 reverb mapped constant-power across `FL/FR/FC/SL/SR/BL/BR`.
- **Overhead 4-channel canopy (`TFL/TFR/TBL/TBR`):** Taps `Mix 8` directly through 4 mutually-prime pure delays (`17 / 23 / 29 / 37 ms`) and ceiling air-absorption filters (`180 Hz` HP / `5.5 kHz` LP), controlled by `EDEN_SPATIAL_REVERB_HEIGHT` (default `0.45`).

## 3. Name-Aware Overhead Atmos Dome Objects (`EDEN_SPATIAL_CANOPY=1`)
Non-positional weather, sky, cavern, and elevated canopy layers (which Switch's 5.1 engine can only mix to ear level) are classified by exact `AMTA` asset name and routed with **zero artificial delays** (zero boxiness):
- **Tonal, transient & spatial dome sounds** (`canopy = 1`: thunder, skydiving, teleports, Depths cavern, music) render as clean dynamic Atmos objects (`AudioObjectType_Dynamic`).
- **Continuous broadband white/pink-noise canopies** (`canopy = 2`: rain, tree leaves, blizzards) render on the **layered zero-delay 7.1.4 static bed** (`PanToStatics`), preserving full 48 kHz clarity without steep dynamic-object headphone HRTF pinna notching while still feeding the 4 Atmos ceiling channels (`TFL/TFR/TBL/TBR`).

| Atmos Dome Group | Atmos Routing (`az`, `el`) | TotK Assets | Ch | Notes |
|---|---|---|---|---|
| **Rain Sky Dome** *(7.1.4 bed)* | Near: `±50°, +10°` (~75% ear / ~25% `TFL+TFR`)<br>Far: `±125°, +19°` (~30% ear / ~70% `TBL+TBR`) | `Env_Rain_Near*`, `Env_Rain_Far*`, non-3D `Env_Rain_Cave*` | 2 + 2 | Layered zero-delay 7.1.4 bed keeps foreground raindrop clarity lossless while lifting ambient sky rain overhead; follows TotK's real-time roof/cave occlusion & LPF |
| **Depths & Dungeon Cavern Dome** | `(-45°, +35°)`, `(+45°, +35°)`, `(-135°, +35°)`, `(+135°, +35°)` | `BaseNoise_UnderGrond_4ch` (4ch), `Env_BaseNoise_Dungeon_Front/Rear_L/R` | 4 | Turns the Depths' 4-channel subterranean bed and dungeon ambience into a 4-corner elevated Atmos cavern dome |
| **Distant Thunder, Supercell & Ascend** | `(-55°, +60°)`, `(+55°, +60°)` | `Env_FarawayThunder*`, `Env_BrownNoise_Ascending*`, non-3D `Supercell_*` / `ThunderFall*` | 2 | Overhead thunder rolls & Ascend stone whoosh |
| **Tree Canopy** *(7.1.4 bed)* | Far: `±75°, +12°` (~65% ear / ~35% top)<br>Near: `0°, +17°` (~40% ear / ~60% `TFL+TFR`) | `Env_ForestShake_Far*`, `Env_ForestShake_Near*` | 2 + 1 | Zero-delay layered 7.1.4 bed keeps continuous leaf rustling crisp and uncompressed above ear level without swirling |
| **Skydiving, Launch & Storm Wind** | Glide: `(-65°, +42°)` / `(+65°, +42°)`<br>Dive/Global: `±50–65°, +45–55°`<br>Blizzard *(7.1.4 bed)*: `±65°, +17°`<br>Strong/Tower: `(0°, +50°)` | `Wind_Glide_*`, `wind_high_*`, `wind_low_*`, `Pl_CannonJump_Wind*`, `Env_SuperHeavySnow*`, `Env_Wind_Global*`, `Env_FieldWind_Strong*` | 1–2 | Clean overhead rush while diving from Skyview Towers or flying through storms; blizzards stay crisp on the 7.1.4 bed |
| **Depths Gloom Floor** | `(-80°, -15°)`, `(+80°, -15°)` | `Env_Miasma_Area_ms` | 2 | Steady low-ground gloom aura (eliminates 8-probe swirling and drop-in pops) |
| **Biome Wind & Non-3D Forest Insects** | Wind: `(-90°, +25°)`, `(+90°, +25°)`<br>Insects: `(0°, +38°)` | `Env_FieldWind_Normal/Cold/Minus`, `Env_Miasma_OpeningField`, non-3D `Env_ForestInsect*` | 1–2 | Wide open elevated ambience |
| **Teleport, Tower Blast-Off & Lightroot Pillars** | `(-45°, +60°)`, `(+45°, +60°)` | `Event_Demo_MapWarp*`, `MapWarp_Horse*`, `DmF_SY_Cannon_C15–C18*`, `Dm_CheckPoint_LightFall/Pillar/Shine*`, `Dm_ZonauShrineEntrance_Open` | 1–2 | Overhead warp beams, Skyview Tower ignition/launch/shoot, and Lightroot pillars |
| **Skydive & Chasm Multi-Stem Orchestra** (`Tier 1`) | Piano L/R: `±40°/+35°`, `±110°/+30°`, `±75°/+50°`, `±145°/+25°`<br>Flutes: `±40°/+52°`, Sax: `±30°/+30°`<br>Harp/Strings: `±75°/+25°`, Blowing: `±55°/+48°` | `BGM_SkyDive_*`, `BGM_DeepHoleDive_*` | 1–4 | True multi-stem Dolby Atmos mix placing TotK's separate live piano, flute, sax, string, and brass stems in 3D sky/chasm space |
| **Sky Islands, Overworld & Stable Stems** (`Tier 1`) | Sky Bass `±50°/+8°`, Sky Melody `±45°/+48°`<br>Field Part0/1 `±45°/+18°`, Part2/3 `±65°/+38°`<br>LocationOpen Main `±45°/+22°`, Sub `±50°/+48°` | `BGM_EnvSky_*`, `BGM_EnvField_*`, `BGM_LocationOpen_*`, `BGM_HorseInn_Ens*` | 2 | Separates low bass/core melodies from high floating harmonies & discovery chords |
| **Tower Launch, Fanfares & Dragons** (`Tier 1`) | `±48°/+38°` (4ch adds `±125°/+32°`) | `BGM_DmF_SY_Cannon_*`, `BGM_Get*`, `BGM_Dragon*`, `BGM_Cumulonimbus*` | 2–4 | Enveloping overhead lift for Skyview Tower launches, item/heart fanfares, and dragons |
| **All Other Stereo & 4ch Music** (`Tier 2`) | 2ch: `±45°/+18°`<br>4ch: `±45°/+18°`, `±130°/+22°` | All remaining `BGM_*` tracks (towns, shrines, battles, Depths, cutscenes) | 1–4 | Automatic catch-all covering all 1,009 BGM tracks via `EDEN_SPATIAL_MUSIC=2` (set `1` for stems/highlights only, `0` for vanilla 5.1 bed music) |

## 4. Kept Strictly on the Ear-Level Bed (Not Lifted Overhead)
- **UI / Menus / Purah Pad** (`Sys_*`, `PuruaPad_*`)
- **Ground Foliage Underfoot (By Exact Name):** `Env_GrassShake_*`, `Env_BushShake` — always kept grounded and steady in the 5.1/7.1 bed so shifting terrain probes never swirl in the overworld or Depths
- **Player Gear Noise:** `EquipmentNoise_*`
- **6–8 Channel Pre-Baked Beds & Cutscenes:** `Env_Subspace_00` (6ch), `BGM_Cumulonimbus` (6ch), `BGM_AncientZoraFacility` (8ch), and native 5.1 story cutscenes (`Dm_BC_*`, `Dm_ED_*`)
