# In-game plugin (subsdk9)

Built with devkitA64. It hooks `nn::audio` (exported from the `sdk` module) and TotK's sound engine, and sends per-voice listener-relative positions to the emulator over the `spatial:u` HLE service. It targets main build ID `082CE09B06E33A123CB1E2770F5F9147709033DB` (TotK 1.0.0) only.
