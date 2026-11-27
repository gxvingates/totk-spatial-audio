# TotK Spatial Audio

Object-based spatial audio for *The Legend of Zelda: Tears of the Kingdom* running in a yuzu-based
emulator. Each positional sound becomes a real Windows Spatial Audio object with its true 3D
position (height included), rendered by Dolby Atmos (home theater over HDMI or Atmos for
Headphones) or DTS:X. There is no upmixing and no virtual-channel tricks.

**Status:** early development. See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## How it works

| Part | Where | Job |
|---|---|---|
| In-game plugin | `plugin/` (subsdk9, devkitA64) | Hooks the game's sound engine and `nn::audio`, and sends each voice's listener-relative position to the emulator |
| Emulator changes | `emulator/` (patches for yuzu-vanced) | Adds a `spatial:u` HLE service, taps each voice's dry audio before panning, and adds an ISpatialAudioClient output sink (7.1.4 bed plus dynamic objects) |
| RE tooling | `tools/ghidra/` | Ghidra scripts used to find the hook points in the game |

## Targets

- Game: TotK **1.0.0**, main build ID `082CE09B06E33A123CB1E2770F5F9147709033DB`. This is the
  build yuzu actually boots on the dev machine.
- Emulator base: yuzu-vanced (yuzu EA 4176 source).
- Output: Windows 10/11 Spatial Audio with Dolby Access or DTS Sound Unbound.

## Not in this repo

No game code, keys, dumps or Ghidra databases are committed. You need your own game dump.
