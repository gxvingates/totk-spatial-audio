# Dev machine setup (known-good)

## Emulator: Eden + this repo's patches

- Source: `C:\Tools\eden` (Eden `1cd2ecd5`, local branch `totk-spatial`), built with
  clang-cl 23.1.6 against the VS 2026 (MSVC 14.52) libraries. Eden's bundled Qt needs the 14.52
  runtime. Linking against VS 2022 (14.43) fails with missing `__std_*` symbols.
- Build: `C:\Tools\eden-make.bat configure` / `build`. Output: `C:\Tools\eden\build\bin\eden.exe`.
- Portable user dir: `C:\Tools\eden\build\bin\user` (keys, save, mods, config).

## Config that works for TotK (qt-config.ini)

| Setting | Value | Why |
|---|---|---|
| `output_engine` | `4` (spatial) | Stored as the enum index, not the name |
| `output_device` | `Game (BEACN Mix Create)` | Atmos for Headphones endpoint. Use `AV Receiver (4- NVIDIA High Definition Audio)` for 7.1.4 |
| `gpu_accuracy` | `0` (Low) | High was heavier, and not the crash cause |
| `use_asynchronous_shaders` | `true` | Less shader-compile stutter |
| DisabledAddOns | `VisualFixes` | **Crash cause.** Its 1.1.0 patches (dynamic res / FSR skip / shadow res) make Eden's texture cache blit fail with `VK_ERROR_INITIALIZATION_FAILED` (thrown as `Vulkan::vk::Exception`) on RTX 4070 / driver 610.88 |
| player 0 | DualSense, BT GUID `050057564c050000e60c000000006800` | Positional layout: A=Circle, B=Cross, X=Triangle, Y=Square; SDL motion for gyro |

The Eden GUI boots TotK as **1.1.0** (main build `D5AD6AC71EF53E3E52417C1B81DBC9B4142AA3B3`).
yuzu and `eden-cli` booted 1.0.0 from the same XCI. The plugin targets 1.1.0.

## Diagnosing crashes without symbols

1. Windows writes `%LOCALAPPDATA%\CrashDumps\eden.exe.<pid>.dmp`.
2. Relink Eden with `/MAP` (`C:\Tools\eden-map.bat`). Code layout is unchanged, so dump addresses
   map onto `build\bin\eden.map` (preferred base `0x140000000`).
3. For an uncaught C++ exception (`0xc0000409`, subcode 7), scan the crashing thread's stack for
   the `0xE06D7363` exception record. It points to the ThrowInfo, whose type names can be read
   from `eden.exe`'s `.rdata` on disk.
