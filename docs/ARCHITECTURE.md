# TotK Object-Based Spatial Audio — Probe Findings & Build Plan

Probe date: 2026-11-27. Output goes through Windows Spatial Audio (ISpatialAudioClient) to
Dolby Atmos for Home Theater (7.1.4 over HDMI), Dolby Atmos for Headphones, or DTS:X.

## 0. Decisions since the first probe

- **Game build: TotK 1.0.0**, main build ID `082CE09B06E33A123CB1E2770F5F9147709033DB`
  (sdk `B9046C31…`, subsdk0 `A6BB7C6F…`). The bundled "Game + 1.1.0" XCI boots as 1.0.0 in both
  yuzu-cmd and the yuzu GUI, and the 1.0.0 60fps patch is the one that applies. The plugin checks
  the build ID and refuses to hook any other build.
- **Emulator base: Eden** (`git.eden-emu.dev/eden-emu/eden`, GPLv3, tested at commit `1cd2ecd5`),
  not the yuzu-vanced zip. The zip has no submodule contents and no `.gitmodules`, and its
  Windows dependency downloads point at the removed `yuzu-emu/ext-windows-bin`. Eden fetches its
  dependencies with CPM, bundles Qt/FFmpeg/SDL3 on MSVC, and has the same `audio_core` (same
  6-channel cubeb clamp, same `GenerateVoiceCommand` tap point). Our changes live in
  `emulator/patches/` against a pinned Eden commit.
- **RE workspace:** `C:\Tools\totk-re` (outside the repo). Ghidra 12.1.2 with SwitchLoader
  1.6.1, project `TotK100`. Ghidra's batch launcher can't handle `)` in paths, so nothing
  RE-related lives under `B:\1) Games`.
- **Toolchain:** VS 2022 (MSVC 14.43, CMake 3.30, Ninja), Windows SDK 22621
  (`spatialaudioclient.h`), Vulkan SDK 1.4.309, Temurin JDK 21, devkitPro devkitA64 (GCC 16.1)
  and libnx via MSYS2 pacman.

## 1. What the probe established

### Source download (`downloads/YZ.zip`)
- It's a yuzu fork ("Yuzu-vanced", based on EA 4176). Only the source was extracted, to
  `yuzu-vanced-src/`, with no binaries.
- The zip also contains prebuilt vcpkg binaries (boost/fmt/zstd DLLs, vcpkg.exe, 7za.exe). These
  are normal build-cache files but come from an unverified source. **Don't use them.** Let vcpkg
  rebuild its dependencies from scratch.
- The source scan was clean: no downloaders, process injection, webhooks or obfuscated payloads.
  The only hits were standard yuzu code (OpenSSL keylog callback, mbedtls base64 in the room
  server, crypt32 linkage), and every URL is a code comment.

### Why the game's existing output can't carry height
- `audio_core/renderer/voice/voice_info.h`: a voice reaches the renderer with only per-channel
  `mix_volumes` (max 6 output channels). By then the game has already panned it, and no 3D
  position ever reaches the renderer.
- `sink/cubeb_sink.cpp:235`: host output is clamped to 2 or 6 channels.
- So any 7.1.4 built from this output would be upmixing. Real positions have to come from the
  game itself.

### Where the emulator can intercept per-voice audio
- `audio_core/renderer/command/command_generator.cpp`, `GenerateVoiceCommand()`: after
  `GenerateVolumeRampCommand`, each voice channel's **dry, unpanned PCM** is in mix buffer
  `mix_buffer_count + channel`, with the game's volume (distance attenuation) applied. The next
  step (`GenerateVoiceMixCommand` with `mix_volumes`) is where the game's pan is applied.
- That's the tap point. For a spatialised voice, we copy the buffer to an audio object, drop
  only its **dry main-bus** pan, and keep its sends to reverb/aux submixes. Reverb then stays in
  the bed instead of being faked.

### How the game plugin can reach the emulator
- `core/file_sys/patch_manager.cpp:40`: mods can add `subsdk0..9` NSOs under `exefs/`. So a C++
  plugin (exlaunch-style) loads into the game process.
- `core/hle/service/services.cpp`: HLE services are registered through `ServerManager`. A new
  service (`spatial:u`) gives the plugin a cheap IPC channel to send position metadata to the
  emulator every frame.

### Environment
- Installed: VS 2022 Community, VS Build Tools 2019, git, ninja, Python 3.13.
- Missing: standalone CMake (VS 2022 ships one if the "C++ CMake tools" component is
  installed), devkitPro / devkitA64 (for the in-game plugin), Ghidra plus a Switch NSO loader.
- The game image is under `C:/Users/AFTMP/Documents/2Games/...`, not in this folder. Reverse
  engineering needs ExeFS dumped from your copy. In yuzu: right-click the game → Dump → ExeFS.
  This gives you `main` (stripped game code) and `sdk` (Nintendo SDK, with **exported symbols**).

## 2. Architecture

```
 ┌──────────────── Switch guest (TotK 1.1.0) ────────────────┐
 │  TotK sound engine (main NSO, stripped)                   │
 │    emitter world pos + listener/camera matrix ── hook ──┐ │
 │  nn::audio SDK (sdk NSO, has symbols)                   │ │
 │    AcquireVoiceSlot / SetVoiceMixVolume / Destination ──┤ │
 │                                                         ▼ │
 │  subsdk9: spatial plugin                                  │
 │    maps VoiceType* → renderer voice id                     │
 │    per frame: {voice_id, pos(listener-space), spread,     │
 │                flags} ──── IPC "spatial:u" ───────────────┼──┐
 └───────────────────────────────────────────────────────────┘  │
 ┌──────────────── yuzu-vanced fork (host) ──────────────────┐  │
 │  Service::Spatial  ◄── latest metadata per voice ─────────┼──┘
 │  CommandGenerator::GenerateVoiceCommand                   │
 │    if voice has metadata: ObjectTap(dry mono buffer)      │
 │    keep reverb/aux sends; skip dry main-bus pan           │
 │  final mix (music, UI, reverb returns) → bed              │
 │  SpatialSink (ISpatialAudioClient)                        │
 │    static bed: 7.1.4 channel mask (no upmix: 5.1 content  │
 │                lands only on its native channels)         │
 │    dynamic objects: SetPosition / SetVolume per voice     │
 │    overflow voices: rendered into 7.1.4 bed by VBAP       │
 │                     using their real 3D positions          │
 └───────────────────────────────────────────────────────────┘
        │
        ▼  Windows Spatial Audio → Dolby Atmos HT (HDMI, 7.1.4)
                                  → Dolby Atmos for Headphones
                                  → DTS:X / DTS Headphone:X
```

Key details:
- **Coordinates:** convert TotK world space (Y-up, meters) into listener space with the camera
  or listener matrix. Windows spatial-audio axes are +x right, +y up, −z forward, in meters.
- **Timing:** the renderer runs 5 ms frames (240 samples at 48 kHz). ISpatialAudioClient
  callbacks are usually 10 ms. Each object gets a small ring buffer, and metadata is sampled at
  the same renderer frame as its audio.
- **Object budget:** read `MaxDynamicObjectCount` at runtime (it differs per renderer, roughly
  16–32). Rank voices by loudness × proximity. The rest go through VBAP into the 7.1.4 bed,
  which still uses real positions, height included.
- **Multichannel voices** (stereo ambience, music): sent to the bed on their native channels. No
  fake height.
- **One API covers every endpoint.** Switching between home theater and headphones in Dolby
  Access, or switching to DTS Sound Unbound, needs no code change.

## 3. Build phases

1. **Baseline emulator build.** Build yuzu-vanced unmodified (VS 2022 + CMake + vcpkg from
   scratch). Confirm TotK 1.1.0 runs as well as on EA 3592.
2. **SpatialSink with test signals.** Add the ISpatialAudioClient sink and a debug mode that
   moves test tones in a circle at ear level, then overhead, then below. This proves real
   Atmos/DTS:X object output on your 7.1.4 system and headphones before touching the game.
3. **Voice inspector.** Log and solo voices: id, format, channel count, mix routing and
   splitter destinations. Map TotK's mix graph (dry SFX bus vs reverb/aux sends).
4. **Game plugin, SDK side.** exlaunch subsdk9 hooks the `nn::audio` exports, then sends voice
   ids to `spatial:u`. With no positions yet, place voices with a debug overlay to verify the
   plumbing.
5. **Game plugin, engine side.** Reverse engineer TotK 1.1.0 `main` in Ghidra. Find the
   listener update and the emitter → voice pan routine (the caller of SetVoiceMixVolume with
   computed gains), and hook it to capture positions.
6. **Integration.** Object tap, budget and priority, VBAP overflow, then listening tests on
   7.1.4 and on headphones.

Phases 1–3 only touch emulator code. Phases 4–5 need devkitPro, Ghidra and your ExeFS dump.

## 4. RE findings: TotK 1.0.0 `main` (build 082CE09B…)

Ghidra 12.1.2 + SwitchLoader, full auto-analysis (~72 min). `tools/ghidra/FindAudioCallers.java`
finds 546 imported `nn::audio` functions (named `<EXTERNAL>::nn::audio::X`), called from 85
functions in `main`.

**TotK pans through splitters, not `SetVoiceMixVolume`.** Each voice is routed into a splitter
(`AcquireSplitter` + `SetVoiceDestination`), and per-channel gains are written with
`SetSplitterMixVolume`. So the game's 3D panner is one of the two callers of
`SetSplitterMixVolume`. Hook candidates:

| Address | Calls | Likely role |
|---|---|---|
| `710095a160` | SetSplitterMixVolume | panner / gain writer (candidate 1) |
| `71012707d4` | SetSplitterMixVolume | panner / gain writer (candidate 2) |
| `71029e181c` | AcquireSplitter, SetVoiceDestination | voice -> splitter routing |
| `71029e1658` | SetVoiceDestination | voice routing |
| `71012332a4`, `71012333c8`, `71029dd458` | SetSplitterDestination | splitter -> submix routing (dry bus vs effect sends) |
| `7100f89150` | AcquireVoiceSlot | voice creation (VoiceType* -> renderer voice id) |
| `7100c9d5f4` | SetVoiceVolume | voice volume / distance attenuation |

Next: decompile the two SetSplitterMixVolume callers, walk up to the emitter/listener position
inputs, and confirm with a runtime trace.

### Decompiled (1.0.0)

- `710095a160` **applies precomputed gains.** For each channel of a sound it atomically loads
  0x18 bytes (6 floats, the 5.1 gains) from `obj + 0x1f8`, scales them by a volume
  (`param_1`), and writes them through `7100c1e4d8` into the voice's splitter with
  `SetSplitterMixVolume`. **The 3D panner is the code that writes `obj + 0x1f8`.** Finding
  that writer, and the position/listener inputs it reads, is the next step.
- `71012707d4` is **bus routing, not panning**: it sends channel N of a submix or splitter to
  channel N of its destination at one gain (min -128 dB).
- Plugin hook options: (a) hook the `+0x1f8` writer to capture position before panning;
  (b) as a fallback, intercept at `710095a160` and zero the dry gains for spatialised voices
  (the emulator already skips their pan).

### Runtime trace: Eden GDB stub + LLDB write watchpoint (1.0.0)

`tools/lldb/watch_gains.py` breaks in the gain applier, finds live channel objects, and
watches `obj+0x1f8` for writes. In Eden, `main` loads at `0x800dd000`; Ghidra uses
`0x7100000000`. Every write comes from one place:

1. **`7100c1d868`: gain-command handler** (audio thread, reached through a vtable, so not
   found by auto-analysis; created by hand). The command carries 6 gains at `+0x8`, the
   channel-object handle at `+0x20` and the channel index at `+0x24`. It stores the gains at
   channel `+0x1f8` with `__atomic_store` (an SDK routine, outside `main`, which is why static
   search missed it). Its vtable is `71044f4730` (slot 10).
2. **`71009c67b8`: per-sound panner / gain builder** (sound thread). For each output channel
   it fills a 6-float gain row in `DAT_710463e9a0`:
   - if `sound+0x148` holds a **panner object**, through its virtual `+0x10`
     `(panner, out_gains[6], sound, src_channel, idx)`. This is the 3D path;
   - otherwise through `FUN_71009b3520` (static layout table from `sound+0x140`).
   It then scales by the per-channel volume and posts a gain command only if the gains changed.
3. **`71009c5300`: per-sound update.** It calls `FUN_71009c5d70(*(sound+0x140)+0x68,
   sound+0x40, sound+0x80)` (likely the emitter → listener-space transform), then volume curves,
   then `71009c67b8`.

Observed live gains: a moving source went `L/R 0.241 → 0.349 → 0.500 → 0.567`, with the
surrounds fading. A stereo source showed (+g, −g) pairs (mid/side-style encoding).

**Plugin hook plan:** hook `71009c67b8`. For positional sounds (`sound+0x148 != 0`), read the
listener-space position the panner consumes, map the channel object (`+0x124` handle → channel
`+0x80` = `nn::audio::VoiceType`) to the renderer voice id, and send {voice id, position} to
`spatial:u`. Still to confirm: which of `sound+0x40` / `+0x80` holds the listener-relative
position (check with a live trace while moving the camera).

## 5. Emulator-side hooks (implemented)

Two `svc` traps, patched in by `mod/SpatialAudio` and handled in
`emulator/src/core/hle/kernel/svc/svc_totk_spatial.cpp`:

| Version | Point hook (svc) | Sound hook (svc) | Entry reg | Emitter / listener on stack | Prologue |
|---|---|---|---|---|---|
| 1.0.0 `082CE09B` | `main+0xA5CE9C` (0xE0) | `main+0x9C67B8` (0xE1) | x27 | `[x29-0x88]` / `[x29-0xd8]` | `sub sp,#0xd0` |
| 1.1.0 `D5AD6AC7` | `main+0x98B010` (0xE2) | `main+0x9D586C` (0xE3) | x26 | `[x29-0x98]` / `[x29-0xc8]` | `sub sp,#0xe0` |

The 1.1.0 functions were found by register-agnostic instruction fingerprints (`FuncSig.java`,
0.907 / 0.775 similarity). The struct offsets are identical, and the SDK is the same build
(`B9046C31`).

Listener matrix `x24` is row-major 3x4. Listener-local = `R^T (E - L)`, which already matches
Windows Spatial Audio axes (+x right, +y up, -z forward). Each object's volume is the game's own
dry gain, `sqrt(sum mix_volume^2)`.

Measured in game: about 18 active 3D sounds, about 55% positioned through the hook, and 7–10
simultaneous Atmos objects. The rest stay on TotK's own 5.1 pan, probably shape/area sounds whose
points take another path. Next target.

Demo switches: `EDEN_SPATIAL_SOLO=1` (mute the bed) and `EDEN_SPATIAL_HEIGHT=n` (scale elevation).

## 6. Positioning coverage and reverb (implemented)

- **Listener-2-only sounds** (blacksmith, impacts, broom, many one-shots) never reach the point
  hook. They are positioned from the transform they follow (`sound+0x168`, a 3x4 world matrix),
  placed relative to the cached camera. Transforms more than 100 m away are zone anchors, not
  emitters, so those sounds stay in TotK's own surround spread. Measured: 97–100% of sounds with
  position data become objects, 8–15 at once.
- **Object distance** is capped at 10 m with exact direction; volume already carries TotK's
  attenuation.
- **Reverb:** TotK 1.1.0 mix graph (logged by `LogMixGraphOccasionally`):

  | Mix | Ch | Effects | Dst | Role |
  |---|---|---|---|---|
  | 0 | 6 | LightLimiter | out | master |
  | 1 | 2 | – | 0 | stereo (music/UI) |
  | 3 | 6 | – | 0 | dry 3D bus |
  | 4 | 6 | I3dl2Reverb, Aux | 8 | reverb send |
  | 5, 6, 7 | 6 | Aux (7 toggled per area) | 8 | effect sends |
  | 8 | 6 | – | 0 | effect return |

  For object voices, sends to buses carrying Aux/Delay/Reverb/I3dl2Reverb (enabled or not) are
  kept exactly as the game set them. Only the dry bus is replaced by the object, whose volume is
  the dry destination's `sqrt(sum gain^2)`.


## How TotK spreads sounds (FUN_71009c9268, 1.0.0)

The bin builder walks the entry's occupied angular bins (entry+0x28 mask, entry+1 bin count;
bins are listener-relative azimuth slices, bin = azimuth / (360 / count), confirmed from logs).
For each bin it asks the 5.1 panner (vtable +0x10) for gains at the bin's angle with a spread of
`clamp(max(1 - min(d, R) / R, entry+0x1c) + param_1, 0, 1)`, where d is the bin's distance
(+0x34 within the bin record) and R a per-listener radius from a global config chain. Bin gains
(+0x30 times entry+4) are combined per channel with max. So near sounds and ambience are played
wide on purpose. The spatial build reads the result of this, the voice's dry 5.1 mix volumes, in
the command generator, measures its spread (how much less concentrated it is than a pairwise
point at the same azimuth) and gives the spread part of the bed pan that same 5.1 shape.
