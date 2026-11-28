# TotK Spatial Audio

Real 3D spatial audio for *The Legend of Zelda: Tears of the Kingdom* on PC, through Dolby Atmos.

Every positional sound in the game (voices, footsteps, weapons, creatures, water, fire) is placed
at its **true position in the world**, height included, using the positions the game's own sound
engine computes. The sounds are handed to Windows Spatial Audio, so Dolby Atmos renders them on
headphones (Dolby Atmos for Headphones) or on a real Atmos speaker system. There is no upmixing
and no fake surround: the directions come from the game world.

It runs on a patched build of the [Eden](https://git.eden-emu.dev/eden-emu/eden) Switch emulator.

> **Status: experimental.** Tested on Windows 11 with Dolby Atmos for Headphones. Real 7.1.4
> speaker systems and DTS:X are not tested yet. Expect rough edges.

## Requirements

- Windows 10 or 11
- Your own legally dumped copy of TotK, version **1.0.0 or 1.1.0**, plus your own keys
- A spatial sound format on your output device, for example the Dolby Access app
  (Dolby Atmos for Headphones, or Dolby Atmos for home theater over HDMI)
- To build: Visual Studio 2026 Build Tools (C++), CMake 4+, Ninja, and clang-cl.
  See [docs/SETUP.md](docs/SETUP.md)

## Install

1. **Build the patched emulator.** Check out Eden at commit
   `1cd2ecd562c5679c3220129259b64d3f38b862cf`, apply
   `emulator/patches/0001-spatial-audio-wiring.patch` with `git apply`, and build it.
   Details in [docs/SETUP.md](docs/SETUP.md).
2. **Turn on spatial sound** for your output device in Windows sound settings (for example
   "Dolby Atmos for Headphones").
3. **Set up Eden.** Set up your keys, game and controller as usual. Then go to
   *Emulation > Configure > Audio*, set *Output engine* to **Spatial** and pick your output device.
4. **Install the game patch.** Copy `mod/SpatialAudio` into Eden's mod folder for TotK:
   `user/load/0100F2C0115B6000/SpatialAudio/exefs/`. It only works on this patched Eden.
   On any other emulator it crashes the game.
5. **Launch.** Copy `mod/play-totk-spatial.bat` next to `eden.exe`, set `TOTK_GAME` at the bottom
   to your game file, and run it.

## Using it

Press **F3** in game to switch modes. A voice says which one is active.

| Mode | What you get |
|---|---|
| **Hybrid** (default) | Point sources (voices, footsteps, weapons, creatures) as exact Atmos objects; wide sounds in the 7.1.4 bed. Best on headphones so far |
| Bed | Everything panned by its true direction across a virtual 7.1.4 speaker layout (4 overhead) |
| Objects | Every sound as its own Atmos object. Meant for real speaker systems |
| Vanilla | The game's original mix, for comparison |

All tuning settings are listed, with what they do, at the top of `play-totk-spatial.bat`. The
main ones:

| Setting | Default | Effect |
|---|---|---|
| `EDEN_SPATIAL_RENDER` | `hybrid` | Starting mode: `hybrid`, `bed` or `objects` |
| `EDEN_SPATIAL_HEIGHT_CROSSOVER` | `30` | Degrees above you at which a sound is fully overhead. Lower = more height |
| `EDEN_SPATIAL_DECORRELATION` | `0.55` | Spaciousness of big sounds such as waterfalls and rivers (0 to 0.7) |
| `EDEN_SPATIAL_REAR_WIDTH` | `0.25` | Keeps sounds behind you apart (0 = exact directions) |
| `EDEN_SPATIAL_OBJECT_DB` | `0` | Volume trim for positioned sounds, in dB |
| `EDEN_SPATIAL_REAR_EQ` | `6` | Brightens sounds behind you on headphones (use 0 on speakers) |

## How it works

1. **Game hooks.** A small IPSwitch patch replaces two instructions in TotK's sound engine with
   `svc` calls that the patched Eden handles. One reads every emitter position the game computes,
   the other links each sound to its audio voices.
2. **Positions.** Emitters are converted to positions relative to the camera (the camera is the
   listener, as in Atmos PC games). Sounds with several emitters, like two waterfalls, get one
   source per emitter. Ambience whose emitters the game generates around you (grass, leaves)
   keeps the game's own spread instead of being pinned to moving points.
3. **Audio.** Eden's audio renderer takes each positioned voice before the game pans it. Its reverb
   and effect sends stay exactly as the game set them, and its loudness matches the original.
4. **Output.** An `ISpatialAudioClient` output sends a 7.1.4 bed plus dynamic objects to the
   selected device, which renders them with Atmos.

More detail in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Roadmap

### Done

- [x] Hooks for TotK 1.0.0 and 1.1.0; nearly all 3D sounds positioned
- [x] Camera as the listener, full orientation and height
- [x] Reverb and effects preserved, loudness matched to the original mix
- [x] Multi-emitter sounds (waterfalls, rivers) as separate sources
- [x] Hybrid, bed and objects render modes, switchable in game with F3
- [x] Smooth panning while moving; low added latency
- [x] Ambience whose emitters the game re-picks (grass, leaves) kept steady using the game's
      own spread
- [x] Tuning settings in the launcher

### Next

- [ ] Grass and leaves ambience: still sits slightly above and around you
- [ ] Polish overhead sounds on headphones
- [ ] Keep two sources behind you (waterfalls) apart without bending directions
- [ ] Test on real 7.1.4 speaker systems (objects and hybrid modes)
- [ ] Test DTS:X
- [ ] A settings file instead of launcher variables, with headphone defaults
- [ ] Prebuilt release and a simpler install

### Later experiments

- [ ] Steam Audio HRTF renderer for plain stereo headphones (no Dolby license needed)
- [ ] Occlusion and reflections from the game's level geometry

## Repository

| Folder | What |
|---|---|
| `emulator/` | The Eden patch (`patches/`) and a readable copy of the new sources (`src/`) |
| `mod/` | The game patches and launchers |
| `tools/` | Ghidra and LLDB scripts used to find the hook points |
| `docs/` | Architecture notes and build guide |

No game code, keys or dumps are in this repository. The `.pchtxt` files only contain offsets and
the replacement `svc` instructions. Eden is GPLv3, and so are the emulator changes here.
