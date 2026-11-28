# TotK Spatial Audio

Object-based spatial audio for *The Legend of Zelda: Tears of the Kingdom*, running in a patched
build of the [Eden](https://git.eden-emu.dev) emulator. Every positional sound the game plays is
given its **true 3D position** (height included), taken from the game's own sound engine, and
rendered through Windows Spatial Audio by Dolby Atmos (Atmos for Headphones, or a 7.1.4 home
theater over HDMI). No upmixing and no fake channels: the directions come from the game world.

**Status:** working and playable, still being tuned. See the checklist below and
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## How it works

1. **Hooks in the game.** A small IPSwitch patch (`mod/SpatialAudio/exefs/*.pchtxt`) replaces two
   instructions in TotK's sound engine with `svc` calls that the patched Eden intercepts. One
   captures every emitter point the game computes for the camera listener; the other links each
   sound to its audio voices. Both 1.0.0 and 1.1.0 are supported.
2. **Positions.** Emitter points are turned into camera-relative positions (the camera is the
   listener, like in Atmos PC games). Sounds with several emitters (two waterfalls) get one
   object per point; TotK's own width data keeps wide sounds wide.
3. **Audio.** Eden's audio renderer taps each positioned voice's dry signal before the game pans
   it, keeps its reverb and effect sends untouched, and matches the game's loudness.
4. **Output.** A Windows `ISpatialAudioClient` sink sends the result to the chosen device as a
   7.1.4 bed plus dynamic objects.

| Folder | What |
|---|---|
| `emulator/` | New Eden sources (`src/`) and the patch for Eden's own files (`patches/`) |
| `mod/` | The game patches and the launcher with all settings |
| `tools/ghidra/`, `tools/lldb/` | Reverse-engineering scripts used to find the hook points |
| `docs/` | Architecture notes and the known-good dev setup |
| `plugin/` | First design (an in-game subsdk plugin), superseded by the svc hooks |

## Using it

Run `mod/play-totk-spatial.bat`. In game, **F3** cycles the render mode and a voice names it:

| Mode | What you get |
|---|---|
| Bed | Positions panned across virtual 7.1.4 speakers (4 overhead) |
| Hybrid (default) | Point sources (voices, footsteps, weapons) as exact objects, wide sounds in the bed. Best on headphones so far |
| Objects | Every sound as its own Atmos object. Intended for a real 7.1.4 system |
| Vanilla | The game's original mix, for A/B comparison |

All tuning settings (height crossover, spaciousness, rear width and more) are documented at the
top of the launcher.

## Checklist

### Done

- [x] Patched Eden build with a Windows Spatial Audio output (7.1.4 bed + dynamic objects)
- [x] Game hooks for TotK 1.0.0 and 1.1.0; sounds linked to their audio voices
- [x] Fallback positioning for sounds the main hook misses (97-100% of 3D sounds placed)
- [x] Camera as the listener, full orientation (look up and sounds move down)
- [x] Reverb and effect sends preserved; loudness matched to vanilla
- [x] Multi-point sounds (waterfalls, rivers), one object per emitter, stable slots
- [x] Width from TotK's own data; spaciousness (decorrelation) for big sounds
- [x] Bed mode with layered pairwise 7.1.4 panning (fixes the coloured overhead tone)
- [x] Hybrid and objects modes
- [x] Direction smoothing (no more snapping while walking); latency cap on the object queue
- [x] Settings: height crossover, decorrelation, rear width, near-field spread, rear EQ, trim
- [x] F3 mode cycle with spoken announcements in the game's own output
- [x] Multi-emitter sounds rendered as a smoothed directional distribution in the bed (TotK bins = point directions, confirmed from logs)
- [x] Diagnostics for jumpy ambience (leaves/grass); behaviour-based hand-back kept as an off-by-default experiment

### To do: real spatial audio first

- [x] Decompiled TotK's bin panner: near sounds and ambience are played wide on purpose
- [x] Game-measured spread applied only to emitter sets the game re-picks every update (grass/leaves); fixed emitter sets (crickets, birds) and single sounds stay exact
- [x] Hybrid is the default mode (best so far on headphones)
- [ ] Leaves/grass ambience: still sits slightly above and around you; decide if it needs work
- [ ] Overhead sounds on headphones: further polish of the remaining tint
- [ ] Waterfalls behind you: keep two sources apart without exaggerating directions
- [ ] Test objects and hybrid modes on the 7.1.4 home theater (AV Receiver over HDMI, rear EQ 0)
- [ ] Shrine sound that sweeps left-right in vanilla but not in spatial
- [ ] Map the 1.1.0 listener-2 (player) hook site (currently covered by the fallback)
- [ ] DTS:X: blocked on the BEACN Game device (try 48 kHz; may need a headphone-type device)

### To do: sharing the mod

- [ ] Settings file with headphone defaults instead of launcher environment variables
- [ ] Launcher without hard-coded paths; release build and install guide
- [ ] Clear first-run checks (spatial sound enabled, device picked, correct game version)

### Later experiments

- [ ] Steam Audio HRTF headphone renderer (plain stereo output, no Dolby license needed), the
      approach behind Valve's games' directional audio
- [ ] Occlusion and geometry-based reflections (would need TotK's level collision)

## Not in this repo

No game code, keys, dumps or Ghidra databases are committed. You need your own legally dumped
game. The `.pchtxt` files contain only offsets and the replacement `svc` instructions.
