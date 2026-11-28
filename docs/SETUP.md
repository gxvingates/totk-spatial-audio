# Building and setting up

## Build the patched Eden

1. Clone Eden and check out the base commit:

   ```
   git clone https://git.eden-emu.dev/eden-emu/eden.git
   cd eden
   git checkout 1cd2ecd562c5679c3220129259b64d3f38b862cf
   git submodule update --init --recursive
   git apply path\to\totk-spatial-audio\emulator\patches\0001-spatial-audio-wiring.patch
   ```

2. Build with clang-cl against the Visual Studio 2026 (MSVC 14.52) libraries, from a
   "x64 Native Tools" prompt:

   ```
   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl
   cmake --build build
   ```

   Notes:
   - Eden's bundled Qt needs the MSVC 14.52 runtime. Linking against VS 2022 (14.43) fails with
     missing `__std_*` symbols.
   - MSVC's own compiler (cl 19.43) is not supported by Eden; use clang-cl.
   - CMake 3.x is too old; use CMake 4.

The result is `build\bin\eden.exe`.

## Configure

| Setting (Eden GUI) | Value | Why |
|---|---|---|
| Audio > Output engine | **Spatial** | The spatial audio output this patch adds |
| Audio > Output device | Your Atmos device | Any device with a Windows spatial sound format enabled |
| Graphics > Accuracy | Low | Better performance in TotK |
| Asynchronous shaders | On | Less shader stutter |

If you edit `qt-config.ini` by hand: `output_engine` is stored as a number, and Spatial is `4`.

Known crash: the community "VisualFixes" TotK mod (1.1.0 patches for dynamic resolution, FSR skip
and shadow resolution) made Eden's Vulkan texture cache fail with `VK_ERROR_INITIALIZATION_FAILED`
on an NVIDIA RTX GPU. Disable it if the game crashes after loading.

## Check it works

- Eden's log (`user/log/eden_log.txt`) shows `Spatial: render mode ...` on start and
  `TotK spatial 5s: ...` lines while you play. `positioned=` counts sounds being placed.
- `mod/demo-3d.bat` mutes everything except positioned sounds and exaggerates height 4x, which
  makes it easy to hear that positions are real.
- F3 in game switches modes and a voice names the mode.

## Diagnosing crashes without symbols

1. Windows writes `%LOCALAPPDATA%\CrashDumps\eden.exe.<pid>.dmp`.
2. Relink Eden with `/MAP`. Code layout is unchanged, so dump addresses map onto `eden.map`
   (preferred base `0x140000000`).
3. For an uncaught C++ exception (`0xc0000409`, subcode 7), scan the crashing thread's stack for
   the `0xE06D7363` exception record. It points to the ThrowInfo, whose type names can be read
   from `eden.exe`'s `.rdata` on disk.
