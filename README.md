# TotK Spatial Audio

Genuine 3D **Dolby Atmos & DTS:X** spatial audio for *The Legend of Zelda: Tears of the Kingdom* on PC — tested on **Dolby Atmos for Headphones**, **Dolby Atmos Home Theater**, and **DTS:X Home Theater** speaker systems.

Every positional sound in the world (voices, footsteps, weapons, braziers, wildlife, waterfalls, rivers, lightning) is placed at its **true 3D position and elevation** directly from the game's own audio engine. Non-positional overhead elements — rain, distant thunder, tree canopies, skydiving wind, cave/shrine reverb, teleports, Skyview Tower launches, the Depths cavern, and multi-stem music — are routed natively into the 7.1.4 Atmos stage using Nintendo's exact in-memory asset names. No fake upmixing.

Runs on Windows 10/11 via Windows Spatial Audio (`ISpatialAudioClient`) and a patched build of the [Eden](https://git.eden-emu.dev/eden-emu/eden) Switch emulator.

---

## Features

- **True 3D World Positioning:** Exact azimuth, elevation, and full-arc multi-point rendering (rivers, twin waterfalls) with zero comb-filter phasing and exact Mid/Side stereo decoding.
- **3D Overhead Atmos Reverb:** Taps TotK's dedicated wet reverb return bus (`Mix 8`) into `TFL/TFR/TBL/TBR` for cavernous overhead echoes in caves, shrines, and canyons.
- **Name-Aware Overhead Weather, Depths & Events:** Exact `AMTA` asset-name routing for rain, thunder, tree canopies, blizzards, skydiving, 4-channel Depths cavern ambience, teleports, Lightroots, and Skyview Tower launches.
- **Tiered Atmos Music:** True 3D stem placement for multi-stem scores (Skydive, Chasm Dive, Sky Islands, Overworld, Stables, Tower Launch, Fanfares) plus automatic Atmos staging across all 1,009 BGM tracks.
- **Native Hearing / Falloff Range Control:** Smoothly stretches TotK's tight distance-fade bubble (default `1.75x`) without boosting close-up volume.
- **Native Rust Configurator & Launcher App:** Simple & Advanced modes with one-click **Headphones** and **Home Theater / Speakers** presets — no more editing `.bat` files.
- **Live In-Game A/B Hotkeys:** Press **F3** anytime to toggle **Spatial ↔ Vanilla**, or **F7** to toggle **Spatial Only** (mutes the 5.1 bed so you hear only Atmos objects/height) ↔ **Full Mix**.

---

## Requirements

- **Windows 10 or 11** (64-bit) + latest [Microsoft Visual C++ Redistributable (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe)
- **Windows Spatial Sound enabled** on your output device:
  - **Headphones:** Dolby Atmos for Headphones (Dolby Access), DTS Headphone:X, or Windows Sonic
  - **Home Theater:** Dolby Atmos for Home Theater (free in Dolby Access over HDMI) or DTS:X for Home Theater
- Your own legally dumped copy of **Tears of the Kingdom v1.0.0 or v1.1.0** + `prod.keys`

---

## Quick Start (Prebuilt Download — No Compiling!)

> Want every single click explained? See the **[Complete Start-to-Finish Setup Guide](docs/SETUP.md)**.

1. **Download the latest portable Windows release** from **[GitHub Releases](https://github.com/gxvingates/totk-spatial-audio/releases/latest)** (`totk-spatial-audio-*-win64.zip`) and extract it to a folder of your choice.
   - *Everything is pre-configured in isolated Portable Mode (`user/` folder included), so it won't touch any other Switch emulator you already have.*
2. **Add your keys:** Copy your `prod.keys` into `user\keys\prod.keys`.
3. **Turn on Spatial Sound in Windows:**
   - **Headphones:** Enable *Dolby Atmos for Headphones*, *DTS Headphone:X*, or *Windows Sonic* in Windows Sound Settings.
   - **Home Theater (HDMI AVR):** Install **Dolby Access** (free for Home Theater), run Home Theater setup inside Dolby Access, and set your AVR as Windows' default output.
4. **Launch & Play:**
   - Double-click **`totk-spatial-launcher.exe`** *(if Windows SmartScreen prompts on first run, click **More info → Run anyway**)*.
   - Pick **Headphones** or **Home Theater / Speakers**, click **Browse...** to select your TotK `.xci`/`.nsp` (1.0.0 or 1.1.0), and click **Launch Tears of the Kingdom**!
   - *(On first boot, configure your controller inside Eden under **Emulation → Configure → Controls**.)*
   - In game, press **F3** anytime to A/B compare **Spatial ↔ Vanilla**, and **F7** to solo the Atmos layer.

*(Prefer to compile everything yourself? Full step-by-step build instructions are in [docs/SETUP.md](docs/SETUP.md#option-b-building-from-source).)*

---

## Presets & Configuration App

The native Rust app (`totk-spatial-launcher.exe`) stores your settings in `totk-spatial-config.json` and gives you two views:

- **Simple Mode:**
  - **Headphones Preset:** Uses a layered 7.1.4 rain/tree blend (with an optional *Ear-Level Pure* setting if you prefer 100% uncolored rain/leaves on headphone HRTF while keeping thunder, reverb, skydiving, music, and 3D objects overhead).
  - **Home Theater / Speakers Preset:** Sends full-bandwidth rain, trees, and blizzards directly to physical ceiling speakers (`TFL/TFR/TBL/TBR`) with exact linear 360° rear speaker panning (`Rear Width = 0`, `Rear EQ = 0`).
  - **Hearing / Falloff Range (`1.0x–3.0x`):** Stretches how far away world sounds fade out (`1.75x` default, `1.0x` = vanilla).
  - **Atmos Music:** Switch between **All Music (1,009 tracks)**, **Stems & Highlights**, or **Vanilla 5.1 Bed**.
  - **Overhead Reverb (`0–100%`):** Adjusts ceiling reverb intensity.
- **Advanced Mode:** Full access to Render Mode (`Hybrid` / `Dynamic Objects` / `7.1.4 Bed`), Height Crossover, Object Volume Trim, Decorrelation, 5.1→7.1 Surround-to-Back Split, Near-Field Radius, Object Distance, Rear Width/EQ, and Level Listener.

*(Prefer a command-line script? `mod/play-totk-spatial.bat` is still included for manual scripting.)*

---

## FAQ, Safety & Impact on Other Games

### Does this affect other Switch games I play on Eden?
**No.**
- The ExeFS hook mod is installed strictly under Tears of the Kingdom's Title ID (`0100F2C0115B6000`), so it **never loads for any other game**.
- Our custom `svc` hooks are never triggered by other games.
- With Eden's audio engine set to `Spatial`, other games continue working normally (their audio plays cleanly through the standard 5.1/7.1 bed). If you ever prefer a different backend for another game, you can override *Audio → Output engine* per-game in Eden's game properties.

### Are there any risks to be aware of?
- **Requires the patched Eden build:** The `SpatialAudio` ExeFS mod only works with this patched Eden build. If you ever switch back to unpatched/stock Eden (or overwrite `eden.exe` with a stock Eden update), **disable or uninstall the `SpatialAudio` mod first** — otherwise TotK will crash on boot.
- **Keep installs isolated (optional):** If you already have a separate stock Eden installation, keep a `user/` folder next to your patched `eden.exe` (Eden portable mode). That keeps saves, mods, and config 100% separate.
- **Easy 1-click uninstall:** Click **Uninstall / Revert Eden Audio** inside the launcher's **Setup** tab anytime to remove the mod folder and restore Eden's audio engine back to Auto (a backup of your original `qt-config.ini.bak` is also saved automatically).
- **Unsigned self-built binaries:** Because you compile `eden.exe` and `totk-spatial-launcher.exe` locally (or from community builds), Windows SmartScreen may show a first-run warning.

### Why do rain and trees sound slightly different on Headphones vs. Real Speakers?
Headphone elevation HRTF (like Dolby Atmos for Headphones) simulates overhead height by carving narrow spectral pinna notches around `6–9 kHz`. Tonal sounds (fires, thunder, music, birds) hide these notches cleanly, while steady broadband white noise (rain, rustling leaves) makes them noticeable. Physical ceiling speakers don't use headphone HRTF pinna notches at all, so overhead rain and trees sound 100% lossless on a home theater! Use the **Rain & Trees Style** selector in the app to choose between **Full Ceiling (Speakers)**, **Layered (Balanced)**, or **Ear-Level Pure (Headphones)**.

---

## Building from Source

### 1. Build Patched Eden
1. Check out Eden at commit `1cd2ecd562c5679c3220129259b64d3f38b862cf`.
2. Apply `emulator/patches/0001-spatial-audio-wiring.patch` with `git apply`.
3. Build with Visual Studio Build Tools (C++), CMake 4+, Ninja, and `clang-cl`. Full step-by-step instructions are in [docs/SETUP.md](docs/SETUP.md).

### 2. Build the Rust Configurator & Launcher App
With [Rust](https://rustup.rs) installed:
```powershell
cargo build --release --manifest-path launcher/Cargo.toml
```
Output binary: `launcher/target/release/totk-spatial-launcher.exe`. Copy it next to `eden.exe` (or run `setup.bat`, which builds and copies it automatically).

---

## How It Works

1. **Game Hooks:** Two tiny IPSwitch patches replace two instructions in TotK's sound engine (`1.0.0` & `1.1.0`) with custom `svc` calls handled by patched Eden — capturing exact emitter coordinates, camera listener matrices, and Nintendo's `AMTA` asset names directly from memory.
2. **Audio Interception:** Eden's audio renderer taps dry voices before Switch 5.1 panning, preserves all wet/reverb sends, decodes Mid/Side stereo pairs cleanly back to studio L/R, and taps TotK's wet-only reverb return bus (`Mix 8`).
3. **Windows Spatial Audio Output:** Streams a 7.1.4 static bed plus up to 128 dynamic objects (20 on HDMI Dolby Atmos Home Theater) straight to Dolby Atmos / DTS:X.

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) and [docs/SOUND_CATALOG.md](docs/SOUND_CATALOG.md) for full technical details.

---

## Roadmap

### Done
- [x] Hooks for TotK 1.0.0 and 1.1.0; true 3D positioning with camera as listener
- [x] Mid/Side stereo 3D decoding, full-arc multi-emitter rivers/waterfalls, flat pure-delay decorrelation
- [x] Hybrid Atmos renderer with live **F3** (Spatial/Vanilla) and **F7** (Spatial Only) hotkeys
- [x] 3D overhead Atmos reverb tapped from TotK's wet return bus (`Mix 8`) into `TFL/TFR/TBL/TBR`
- [x] Name-aware overhead Atmos dome routing (rain, thunder, trees, blizzards, skydiving, 4ch Depths cavern, teleports, tower launches)
- [x] Tiered Atmos music covering all 1,009 BGM tracks (with custom 3D multi-stem mixes)
- [x] Native 3D distance-falloff range stretching (`EDEN_SPATIAL_FALLOFF_RANGE`)
- [x] Verified on real Dolby Atmos & DTS:X Home Theater speaker systems and Dolby Atmos for Headphones
- [x] Native Rust configurator & launcher app with Simple/Advanced modes, Headphones/Speakers presets, persistent JSON config, and one-click setup (`setup.bat`)
- [x] Prebuilt portable Windows release package (`eden.exe` + `totk-spatial-launcher.exe`)

### Next
- [ ] Port game hooks to TotK **1.2.1** (and other popular versions)
- [ ] Test DTS Headphone:X

### Later Experiments
- [ ] Steam Audio HRTF renderer for plain stereo headphones (no Dolby license needed)
- [ ] Occlusion and reflections from level geometry

---

## Repository Layout

| Path | Contents |
|---|---|
| `launcher/` | Native Rust GUI configurator & launcher (`totk-spatial-launcher`) |
| `setup.bat` | One-click Windows setup script (installs mod, configures Eden, launches app) |
| `emulator/` | Eden patch (`patches/`) and readable copies of the spatial audio source files |
| `mod/` | TotK IPSwitch ExeFS patches (`1.0.0` & `1.1.0`) and legacy `.bat` launchers |
| `tools/` | Ghidra & debugging scripts used to find hook points |
| `docs/` | Architecture notes, build guide, and full sound catalog |

No game code, keys, or dumps are in this repository. The `.pchtxt` files contain only offsets and replacement `svc` instructions. Eden is GPLv3, and so are the emulator changes here.
