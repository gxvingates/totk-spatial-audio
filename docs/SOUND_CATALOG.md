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

## 3. Name-Aware Overhead Atmos Canopies (`EDEN_SPATIAL_CANOPY=1`)
Non-positional weather, sky, and elevated canopy layers (which Switch's 5.1 engine can only mix to ear level) are classified by exact `AMTA` asset name and rendered across 7.1.4 with constant-power, flat prime-delay decorrelation (preserving stereo L/R separation with zero metallic resonance):

| Atmos Class | Overhead / Ear Split | TotK Asset Prefixes | Ch | Notes |
|---|---|---|---|---|
| **Overhead Canopy** (`1`) | 70% top / 30% ear | `Env_Rain_Near*`, `Env_Rain_Far*`, `Env_FarawayThunder*`, `Env_BrownNoise_Ascending*`, non-3D `Env_Rain_Cave*` / `Supercell_*` | 2 | Sky rain, distant thunder rolls, Ascend through ceiling; follows TotK's own roof/cave occlusion & LPF in real time |
| **Sky & Storm Wind** (`2`) | 55% top / 45% ear | `Env_SuperHeavySnow*`, `Env_Wind_Global*`, `Env_FieldWind_Strong*`, `Wind_Glide_*`, `SkyObj_AncientMemoryIsland_FallWind` | 1–2 | Blizzards, strong gusts, skydiving glide & dive wind |
| **Tree Canopy** (`3`) | 65% top / 35% ear | `Env_ForestShake*` (`Near_01`, `Far_01`) | 1–2 | Rustling tree leaves elevated overhead without swirling |
| **Enveloping Biome** (`4`) | 35% top / 65% ear | `Env_FieldWind_Normal`, `Env_FieldWind_Cold`, `Env_FieldWind_Minus`, `Env_Miasma_OpeningField` | 2 | Steady biome wind & Depths gloom presence |

## 4. Kept Strictly on the Ear-Level Bed (Not Lifted Overhead)
- **Music / BGM** (`Mix 1`, `BGM_*`)
- **UI / Menus / Purah Pad** (`Sys_*`)
- **Ground Foliage Underfoot:** `Env_GrassShake_*`, `Env_BushShake` (32-bin terrain probes kept grounded in the 5.1/7.1 bed so they never swirl)
- **Player Gear Noise:** `EquipmentNoise_*`
- **Pre-baked Multichannel Beds:** `BaseNoise_UnderGrond_4ch` (4ch), `Env_Subspace_00` (6ch)
