# Project Rules: Castaway3DS (Clean-Room 3DS Compatibility Engine)

> Current state, rules from the user and next tasks: **HANDOFF.md** (read first), decoded formats and dead ends:
> **REFERENCE.md**. The vertical-slice milestone below is done; it stays for the hardware / RE rules context.

## Original Milestone (Vertical Slice, done)
Do NOT try to build the entire game at once. Tonight's goal is a compiling, playable New 3DS vertical slice (`make` in `C:\dev\castaway3ds`) containing ONLY:
1. **Intro Movie Playback:** Decoded/converted offline via `C:\ffmpeg\bin\ffmpeg.exe` to 400x240 for smooth Top Screen playback.
2. **Main Menu / Title Screen:** Real title screen assets, background music (BGM), and menu sound effects (SFX).
3. **Dual-Screen 3DS Layout:** Top Screen (`400x240`) for 3D world/cutscenes; Bottom Screen (`320x240`) for touch-enabled menu buttons, mini-map, and survival/status UI.
4. **First Playable Area (Starting Beach):** Full converted textures (`ETC1`/`ETC1A4` via `tex3ds`), lighting/fog, and skeletal character/environment animations.
5. **3DS Controls:** Real Wii movement, collision, and camera math mapped to Circle Pad (move), C-Stick / L+R (camera), A/B/X/Y buttons, and Bottom Touch Screen.

## Mandatory Reverse-Engineering Rules (Ghidra MCP)
1. **Never invent placeholder gameplay or rewrite systems from scratch.** Always inspect the decompiled Wii PowerPC binary (`main.dol` / `.rel`) via the connected `ghidra` MCP tools first so every subsystem mirrors the original logic, math, and state machines.
2. **NO STUBS OR SHORTCUTS:** Never write `// TODO`, `// simplified`, or guessed constants (`float speed = 5.0f`). Every movement speed, timer, gravity value, and state transition MUST come from the decompiled Wii binary or original data tables.
3. **Show Decompilation First & Cite Wii Addresses:** Before writing C code for any function, show the decompiled Ghidra function and list every global variable/struct offset it touches. Every C function MUST include a top comment citing the exact Wii virtual address(es) (e.g., `// Wii main.dol: 0x8004a210`).
4. **Handle Endianness Explicitly:** Wii (PowerPC) is **Big-Endian**; 3DS (ARM11) is **Little-Endian**. Every binary header, struct, float, and offset read from `C:\dev\castaway3ds\original_assets` MUST be byte-swapped (`__builtin_bswap32` / `__builtin_bswap16`).
5. **Keep Code and Copyrighted Assets Strictly Separate:** Never embed raw copyrighted assets or text dumps into source code. Write standalone Python/C converter tools that read from `C:\dev\castaway3ds\original_assets` and output 3DS-compatible assets into `romfs/` or `sdmc:/3ds/castaway3ds/`.

## Mandatory New 3DS Hardware Optimizations
- **Target Hardware:** New Nintendo 3DS (`256 MB` FCRAM, `804 MHz` CPU). Call `osSetSpeedupEnable(true)` at boot.
- **GPU Memory (`linearAlloc`):** All PICA200 textures, VBOs, and command buffers MUST use `linearAlloc()` / `linearFree()`. Never pass `malloc()` pointers to `citro3d`.
- **Offline Asset Optimization:** Downscale oversized Wii textures to max `256x256` (or `128x128` for UI/props), convert to `ETC1` / `ETC1A4` via `tex3ds`, and pre-convert meshes into Little-Endian interleaved VBOs so the 3DS loads them with a single `fread()`.
- **Framerate:** Use frustum culling, distance fog (`C3D_FogGasMode`), and material batching to hold a locked 30 FPS.

## Execution Order (Compile With `make` After Every Step)
- **Step 1 (Assets):** Inspect `original_assets` + `ghidra` DVD loader -> extract and convert ONLY the intro movie, title screen, BGM/SFX, and Area 1 models/textures/animations.
- **Step 2 (Menu + Video + Audio):** Build the dual-screen boot pipeline: Intro Movie -> Title Screen with BGM/SFX and Bottom Screen touch buttons. Compile with `make`.
- **Step 3 (Area 1 Visuals + Animations):** Load Area 1 mesh, converted textures, sky/fog, and skeletal animations on Top Screen + HUD on Bottom Screen. Compile with `make`.
- **Step 4 (3DS Controls + Physics):** Port Wii player movement, camera, and ground collision from Ghidra onto Circle Pad / C-Stick / buttons / Touch Screen. Compile with `make`.
