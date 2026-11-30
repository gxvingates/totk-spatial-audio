# Complete Setup Guide (Start to Finish)

This guide walks you step-by-step from a fresh Windows PC to hearing genuine 3D Dolby Atmos / DTS:X in *The Legend of Zelda: Tears of the Kingdom*. No prior compiling or modding experience required.

---

## Before You Start — Checklist

Make sure you have:

- **Windows 10 or Windows 11** (64-bit)
- **Your own legally dumped copy of Tears of the Kingdom**, version **1.0.0** or **1.1.0** (`.xci` or `.nsp`)
  - > **Important:** Only **1.0.0** and **1.1.0** are supported right now. Versions **1.1.1, 1.1.2, and 1.2.x** will crash on boot if the SpatialAudio mod is enabled.
- **Your Switch `prod.keys`** file
- **An Atmos / DTS:X / Spatial Sound capable output:**
  - **Headphones:** Any stereo headphones + **Dolby Access** (*Dolby Atmos for Headphones*), **DTS Sound Unbound** (*DTS Headphone:X*), or Windows' free built-in **Windows Sonic for Headphones**
  - **Home Theater / AVR:** HDMI connection from your GPU to an Atmos or DTS:X AV Receiver (5.1.2, 5.1.4, 7.1.2, 7.1.4, or Atmos soundbar) + **Dolby Access** (*Dolby Atmos for Home Theater* — free!) or **DTS Sound Unbound**
- **~15 GB of free disk space** (if building patched Eden from source)

---

## Part 1: Enable Spatial Sound in Windows - Ignore if you have Atmos/DTS:X already set up.

Windows Spatial Audio must be turned on **before** launching the game, or Eden's Spatial audio engine will not activate.

### Option A: Headphones
1. Open the **Microsoft Store** and install **Dolby Access** (or **DTS Sound Unbound**, or skip to step 3 for free **Windows Sonic**).
2. If using **Dolby Access**, open it and activate **Dolby Atmos for Headphones** (7-day free trial or one-time license).
3. Right-click the **Speaker icon** in your Windows taskbar → **Sound settings**.
4. Click your **headphones output device** under *Output*.
5. Scroll down to **Spatial audio** and select **Dolby Atmos for Headphones** (or **DTS Headphone:X** / **Windows Sonic for Headphones**).

### Option B: Home Theater / AV Receiver (HDMI)
1. Connect your PC's GPU to your AV Receiver via **HDMI** (or eARC if your TV supports full Atmos MAT passthrough).
2. Open the **Microsoft Store**, install **Dolby Access**, and open it.
3. Inside Dolby Access, click **Products → Dolby Atmos for Home Theater → Setup / Configure** *(Dolby Atmos for Home Theater is **free** — you do not need to buy a license for speakers)*.
4. Open **Windows Sound Settings** (right-click taskbar Speaker icon → **Sound settings**):
   - Set your **AV Receiver (HDMI)** as the Windows **Default Output Device**.
   - Click into your AV Receiver device → set **Spatial audio** to **Dolby Atmos for Home Theater** (or **DTS:X for Home Theater**).
5. **Virtual audio mixer warning:** If you use stereo-only virtual routing software (like GoXLR, Voicemeeter, or USB broadcast mixers), close it or make sure your HDMI AV Receiver is selected directly as the Windows default output — stereo virtual devices cannot pass multi-channel Home Theater Atmos.

---

## Part 2: Get Patched Eden (Option A: Prebuilt Download — Recommended!)

### Option A: Download the Prebuilt Portable Zip (Easiest — 2 Minutes, No Compiling!)

1. Go to **[GitHub Releases](https://github.com/gxvingates/totk-spatial-audio/releases/latest)** and download **`totk-spatial-audio-*-win64.zip`**.
2. Extract the zip to a clean folder (for example `C:\TotK-Spatial\`).
   - It already includes the patched **`eden.exe`**, **`totk-spatial-launcher.exe`**, **`setup.bat`**, the TotK **1.0.0 & 1.1.0** ExeFS patches, and a clean portable **`user\`** folder with Eden's Spatial audio pre-configured!
   - Because `user\` sits right next to `eden.exe`, this install runs in **100% isolated Portable Mode** and will never touch saves, mods, or settings from any other emulator you already have.
3. Make sure you have the latest **[Microsoft Visual C++ Redistributable (x64)](https://aka.ms/vs/17/release/vc_redist.x64.exe)** installed (most Windows gaming PCs already have it; install it if Windows ever complains about a missing `MSVCP140` DLL).
4. Copy your Switch **`prod.keys`** into **`user\keys\prod.keys`** (you'll see a `PLACE_PROD_KEYS_HERE.txt` note in that exact folder).
5. **Skip straight to [Part 4, Step 3](#3-configure-eden-once--verify-your-totk-version)** to verify your TotK version (1.0.0 or 1.1.0) and configure your controller, then jump to **[Part 6](#part-6-pick-your-preset--launch-tears-of-the-kingdom)** to launch!
   - *(Note: Because the binaries aren't signed with a paid certificate, Windows SmartScreen may show "Windows protected your PC" on first run — click **More info → Run anyway**.)*

---

### Option B: Building from Source

*(Skip Option B if you used the prebuilt download above!)*

Because this mod requires a patched build of the **Eden** Switch emulator (which adds the Windows Spatial Audio backend and TotK 3D position hooks), follow these steps if you prefer to compile everything yourself.

Install these 5 free tools (defaults are fine unless noted):

1. **Git for Windows** — https://git-scm.com/download/win
2. **Visual Studio Build Tools 2026** (MSVC 14.52 runtime) — https://visualstudio.microsoft.com/downloads/ *(scroll to "Tools for Visual Studio" → Build Tools)*
   - In the Visual Studio Installer, check **Desktop development with C++**.
   - Under *Installation details* on the right, make sure **C++ CMake tools for Windows** (this includes **Ninja**) and a **Windows 11 SDK** are checked.
   - > **Why 2026 (MSVC 14.52)?** Eden's bundled Qt requires the MSVC 14.52 runtime. Building against older VS 2022 (14.43) fails at link time with missing `__std_*` symbols.
3. **LLVM / Clang (`clang-cl`)** — https://github.com/llvm/llvm-project/releases *(download `LLVM-*-win64.exe`)*
   - During setup, select **"Add LLVM to the system PATH for all users"** (or current user).
   - > **Why Clang?** Eden does not support MSVC's `cl.exe` compiler — it builds with `clang-cl` linked against Visual Studio's libraries.
4. **CMake 4.0 or newer** — https://cmake.org/download/ *(download the Windows x64 `.msi`)*
   - During setup, select **"Add CMake to the system PATH"**.
   - > **Note:** CMake 3.x is too old for Eden; use CMake 4+.
5. **Rust (`rustup`)** — https://rustup.rs/ *(download `rustup-init.exe` and press Enter for defaults)*
   - Used to automatically build the **TotK Spatial Audio** GUI configurator & launcher app (`totk-spatial-launcher.exe`).

---

## Part 3: Download This Repo & Build Patched Eden

Pick a clean folder with no spaces if possible (for example `C:\TotK-Spatial\`).

### 1. Open the Visual Studio Native Tools Command Prompt
Press the **Windows key**, type **`x64 Native Tools Command Prompt`**, and open **x64 Native Tools Command Prompt for VS**.

### 2. Clone this repository and Eden, then apply the spatial audio patch
Copy and paste these commands one block at a time:

```bat
mkdir C:\TotK-Spatial
cd /d C:\TotK-Spatial

git clone https://github.com/gxvingates/totk-spatial-audio.git
git clone https://git.eden-emu.dev/eden-emu/eden.git

cd /d C:\TotK-Spatial\eden
git checkout 1cd2ecd562c5679c3220129259b64d3f38b862cf
git submodule update --init --recursive
git apply C:\TotK-Spatial\totk-spatial-audio\emulator\patches\0001-spatial-audio-wiring.patch
```

If `git apply` prints nothing (or only line-ending warnings), the patch applied cleanly!

### 3. Configure and build Eden
Still inside the **x64 Native Tools Command Prompt**:

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DYUZU_TESTS=OFF -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl
cmake --build build
```

*(The first build takes ~10–25 minutes depending on your CPU. When it finishes, you will see `Linking CXX executable bin\eden.exe`.)*

Verify that **`C:\TotK-Spatial\eden\build\bin\eden.exe`** exists!

---

## Part 4: First-Time Eden Setup (Keys, Controller & Version Check)

### 1. Enable Portable Mode (Recommended — Keeps Everything Isolated!)
Create a new empty folder named **`user`** right next to `eden.exe`:
```text
C:\TotK-Spatial\eden\build\bin\user\
```
> **Why?** Putting a `user` folder next to `eden.exe` turns on Eden's portable mode. All saves, mods, keys, and settings stay inside this folder — **100% separate** from any other Switch emulator or stock Eden installation you already have.

### 2. Add your Switch keys
Copy your `prod.keys` file into:
```text
C:\TotK-Spatial\eden\build\bin\user\keys\prod.keys
```

### 3. Configure Eden once & verify your TotK version
1. Double-click **`eden.exe`** to open Eden.
2. Add the folder containing your Tears of the Kingdom `.xci` / `.nsp` file.
3. **Check your game version:** Look at the version column next to *The Legend of Zelda: Tears of the Kingdom* (or right-click it → **Properties**).
   - Confirm it says **`1.0.0`** or **`1.1.0`**!
   - *(If you have a 1.1.1+ / 1.2.x update installed, disable/remove that update in Properties so the game runs on 1.0.0 or 1.1.0.)*
4. Go to **Emulation → Configure**:
   - **Controls:** Configure your controller as usual.
   - **Graphics → Advanced:** Recommended for TotK — **Accuracy Level: Low**, **Use asynchronous shader building: On**.
   - *(Leave Audio alone for now — `setup.bat` configures it for you in the next step!)*
5. Click **OK** and **completely close Eden**.
   - > **Important:** Always close Eden before running setup, because Eden overwrites its config file when it exits.

---

## Part 5: Run One-Click Setup (`setup.bat`)

1. Open the `totk-spatial-audio` folder you cloned (`C:\TotK-Spatial\totk-spatial-audio\`).
2. Double-click **`setup.bat`**.
3. Read the short summary & safety notes, type **`Y`**, and press **Enter**.
4. When it asks for your **Eden folder**, drag and drop **`C:\TotK-Spatial\eden\build\bin`** into the window (or paste the path) and press **Enter**.

`setup.bat` automatically:
1. Installs the TotK `SpatialAudio` ExeFS patches (`1.0.0` & `1.1.0`) into `user\load\0100F2C0115B6000\SpatialAudio\exefs\`.
2. Backs up your `qt-config.ini` to `qt-config.ini.bak` and sets **Audio Output Engine = Spatial** and **Output Device = Auto**.
3. Builds **`totk-spatial-launcher.exe`** (using Rust) and copies it right next to `eden.exe`.
4. Opens **`totk-spatial-launcher.exe`** automatically!

*(From now on, you can pin or create a Desktop shortcut to `totk-spatial-launcher.exe` and use it every time you play!)*

---

## Part 6: Pick Your Preset & Launch Tears of the Kingdom

Inside **`totk-spatial-launcher.exe`**:

1. Check the top-right **Setup** tab if you want to double-check status — all three items should show green **`[OK]`**:
   - `[OK]` Patched Eden binary (`eden.exe`) selected
   - `[OK]` TotK SpatialAudio ExeFS mod (1.0.0 & 1.1.0) installed
   - `[OK]` Eden audio configured (Spatial engine, Auto device)
2. Switch to the **Simple** tab:
   - Click **Headphones** or **Home Theater / Speakers** at the top.
   - Next to **TotK Game File**, click **Browse...** and select your Tears of the Kingdom `.xci` or `.nsp` file *(saved automatically to `totk-spatial-config.json` so you only do this once)*.
   - Optional tweaks you can adjust anytime:
     - **Hearing / Falloff Range (`1.75x` default):** Stretches TotK's distance fade-out so world sounds stay audible further away (`1.0x` = vanilla).
     - **Atmos Music:** `All Music (1,009 tracks)`, `Stems & Highlights`, or `Vanilla 5.1 Bed`.
     - **Overhead Reverb (`45%` default):** Cave, shrine, and canyon ceiling reverb.
     - **Rain & Trees Style:** Automatically set by preset (`Full Ceiling (Speakers)` or `Layered (Balanced)` for Headphones, plus `Ear-Level Pure (Headphones)` if you want zero headphone HRTF coloration on steady rain/leaves).
3. Click the big blue **Launch Tears of the Kingdom** button at the bottom right!

---

## Part 7: Verify Spatial Audio Is Working In-Game

Once you load into Hyrule:

1. **Test the F3 A/B toggle:** Press **`F3`** on your keyboard while the Eden window is focused.
   - You should hear a spoken voice say **"Vanilla"** (stock Switch 5.1 mix) and pressing **`F3`** again says **"Spatial"** (full 3D Atmos).
2. **Test the F7 Atmos Solo toggle:** Press **`F7`** to hear **"Spatial only"** — this mutes the vanilla 5.1 bed so you hear *only* sounds placed in 3D Atmos (point objects, overhead rain/thunder/reverb, skydiving, Depths, and Atmos music). Press **`F7`** again to return to **"Full mix"**.
3. **Test 3D movement & height:** Stand next to a crackling campfire, brazier, or waterfall and slowly spin the camera 360° and look up and down — the sound should stay locked in 3D space around and above/below you!
4. **Optional log check:** Open `user\log\eden_log.txt` and search for:
   - `Spatial: '<your device>' active` (shows `max dynamic objects 128` on Headphones or `20` on HDMI Home Theater)
   - `TotK spatial assets 10s:` (lists active 3D objects `[3d]`, Atmos domes `[dome-st]`/`[dome-bed]`, etc.)

---

## Part 8: Troubleshooting & FAQ

### No sound at all when switching to Home Theater / HDMI AV Receiver
1. Make sure you opened **Dolby Access** and completed **Dolby Atmos for Home Theater** setup (not just selecting it in Windows Sound Settings).
2. Close any stereo-only virtual audio mixer software and set your **AV Receiver** as the Windows default output device.
3. Make sure Eden's **Output Device** is set to **`auto`** (not pinned to an old headset or virtual mixer!). Close any running game first (Eden greys out Output Device while a game is running), go to **Emulation → Configure → Audio**, set **Output Device = `auto`**, click OK, and relaunch.
4. Or simply close Eden, open `totk-spatial-launcher.exe` → **Setup** tab → click **Install Mod & Configure Eden** (it resets Eden's Output Device to `auto` safely).

### TotK crashes immediately on boot
Check these three causes in order:
1. **Unsupported TotK version:** Make sure your game is **1.0.0** or **1.1.0** (not 1.1.1+ or 1.2.x).
2. **Running on stock/unpatched Eden:** The `SpatialAudio` ExeFS mod only works with this patched `eden.exe`. If you switch back to stock Eden, disable or uninstall the mod first.
3. **Conflicting graphics mods:** Some versions of the community *VisualFixes* mod (dynamic resolution / FSR skip / shadow resolution patches) can cause Vulkan `VK_ERROR_INITIALIZATION_FAILED` crashes on NVIDIA GPUs. Try disabling other mods temporarily to isolate it.

### Log says `Spatial: no spatial format enabled`
Windows Spatial Sound is turned off on the active audio device. Follow **Part 1** above to enable Dolby Atmos, DTS:X, or Windows Sonic in Windows Sound Settings, then relaunch.

### Rain or tree leaves sound slightly compressed on headphones
That's a known physics limitation of headphone elevation HRTF on continuous broadband white noise. In `totk-spatial-launcher.exe` (**Simple** tab), change **Rain & Trees Style** to **Ear-Level Pure (Headphones)** — rain and tree leaves will sound 100% identical to lossless Vanilla while thunder, overhead reverb, skydiving, teleports, music, and 3D world objects stay in full Atmos. *(On real Home Theater speakers, physical ceiling speakers don't have this issue, so **Full Ceiling (Speakers)** sounds crystal clear!)*

### Does this affect other Switch games I play on Eden?
**No.** The ExeFS mod only loads for TotK's Title ID (`0100F2C0115B6000`), and other games never trigger the custom hooks. Other games continue playing normally through Eden's audio output — or if you used **Portable Mode** (Part 4), this install is 100% isolated from your main emulator anyway.

### How do I completely uninstall or revert?
1. Close Eden.
2. Open `totk-spatial-launcher.exe` → **Setup** tab → click **Uninstall / Revert Eden Audio**.
3. This deletes the `SpatialAudio` mod folder and resets Eden's audio engine back to Auto (your original backup is also kept at `user\config\qt-config.ini.bak`).

---

## Developer Note: Diagnosing Crashes Without Symbols

1. Windows writes crash dumps to `%LOCALAPPDATA%\CrashDumps\eden.exe.<pid>.dmp`.
2. Relink Eden with `/MAP`. Code layout is unchanged, so dump addresses map onto `eden.map` (preferred base `0x140000000`).
3. For an uncaught C++ exception (`0xc0000409`, subcode 7), scan the crashing thread's stack for the `0xE06D7363` exception record to locate `ThrowInfo` and read the C++ exception type name from `.rdata`.
