# Castaway3DS – handoff (read this first)

New 3DS port of *Lost in Blue: Shipwrecked* (Wii). Repo `C:\dev\castaway3ds` → GitHub `DotExe290/castaway3ds` (main).
Last updated 2026-12-28.

## Rules (from the user – always)
- **Wii files only.** Logic/content comes from the Wii decomp / data / reference video `C:\dev\LIBSRefvid.mp4`. Never
  invent. Only 3DS presentation (screens, controls, layout) is redesigned. If unsure: say so, ask, or check the video.
- **Azahar:** ask before opening it, unless told "test it". Only run debug builds that spawn straight into gameplay
  (AUTOSTART_* flags). Close it after, rebuild the normal build. Tell the user when you rebuild while they play
  (they must restart Azahar: it reads romfs from the .3dsx on demand, so a running game reads garbage after a rebuild -
  menu errors, garbled labels, dig not starting).
- **Screenshots:** ask before reading captures/screenshots. Video frames only when told to look at the video.
- **Tokens:** batch work, grep the decomp (don't dump whole functions), read line ranges, check REFERENCE.md
  "Dead ends" before tracing. Commit + push after each goal; add a README update-log entry for user-visible changes.
- **Subagents:** only deliberate spawns. Simple subagent tasks (search, sweeps, mechanical edits) run on a cheaper
  model (`model: haiku`, or `sonnet`) with the same outcome; Opus only for design-heavy work.
- **Minigames:** every minigame follows the existing ones (tree shake, dig, fire starting): tutorial on the top
  screen, the game paused behind it, the interaction on the touch screen. Only a minigame that truly needs both
  screens may use the top one for play. Wii Remote motions are remade for touch: e.g. cooking flips come from swiping
  on the item itself, not from turning a remote. The minigame's rules / numbers still come from the Wii code.
- **Dates:** take them from `date` / the commit dates, never guess (session 1 wrote future dates into the README log;
  fixed from git history). README update log: newest first, one section per session or day.
- **C:\dev\Changelist.txt** is the user's list: remove a line only when fixed AND the user confirmed; add unfixed
  issues they mention in chat, in their words; never add your own findings.

## Build / test
- Build: `/c/devkitPro/msys2/usr/bin/bash.exe -lc "cd /c/dev/castaway3ds && make"` (debug: `make EXTRA_CFLAGS='-D...'`;
  after changing flags `touch source/*.c` first). Romfs changes need a rebuild (repack happens on link).
- Converter: `tools/convert.py` (Python at `C:\Users\nicwi\AppData\Local\Python\pythoncore-3.14-64\python.exe`).
  Run single steps: `python -c "import convert; convert.pause_assets()"`. Heredoc python patches mangle `\0` / `\n`:
  write patch scripts with the Write tool, check for NUL bytes after.
- Decomp dump: `decomp/` (funcs/<addr>_<name>.c, index.tsv, calls.tsv, strings.tsv, data_refs.tsv). Ghidra MCP may be
  offline. DOL helper: `tools/dol.py` (`Dol(path).u32/read`), r2 base 0x80397d60.
- Azahar capture: scratchpad `seq.ps1` (launches 3dsx, PrintWindow captures) – ask first.
- Debug flags (main.c): AUTOSTART_GAME (skip title; required with the others), AUTOSTART_LOG (+_AUTO: auto-push the
  log → 0010/0005/0006), AUTOSTART_CAMP (+AUTOSTART_FIRE_AUTO: camp, Kindling, minigame, sleep), AUTOSTART_EV4
  (scene 0004 box), AUTOSTART_FIRE=0/1 (minigame), AUTOSTART_COOK (kitchen rock, lit fire, food in the bag), AUTOSTART_RAIN, AUTOSTART_PAUSE=N, AUTOSTART_DIG(_AUTO),
  MAKE_CAMP_SAVE (writes slot 1 at the camp). In-game: SELECT skips in-game cutscenes (debug, for now).

## What's built (state)
Confirmed by the user ✔, built but not confirmed ○.
- Title, opening scenes, beach, climbing, items, Hobo fetch, tree shake, dig minigame, log push ✔.
- Pause menu (island + drifting clouds bg, Day/time/location/status, hint bar, B_MENU01 music) ✔ look;
  10-slot Save/Survival ✔; **title Load list** cross-fades over the title island ○ (latest change).
- Menu art loaded per screen + linear heap 80 MB (fixes the error buzz after the log chain) ○.
- Story triggers from stage `EVBOX_<id>`: 0001 (box 104), 0004 "Land, ho!" (box 103) ✔; log push → 0010 → 0005 →
  0006 chain ✔ (two-log bug fixed ○); play resumes where the scene last showed Aidan/Hobo ○.
- Distant island model on the horizon ○. 0005 low shot culls under-ground faces ✔.
- Rain after 0005: rain sky set, WEATHER_RAIN01, streak overlay; stops at the new day ○.
- Camp: rock after 0004, pit + bed once the log is down, flames + glow while lit, pit/rock collision ✔.
- Campfire fuel (Wii fire manager: 4 h at the log step, burns with game time, Firewood +8 h / Twigs +4 h, cap 48 h) ✔;
  Campfire (Kindling) screen with Time Left ✔; Lighter (key item) relights an out, fuelled fire with A ○;
  Key Items screen (Lighter) ○.
- Fire-starting minigame (CMiniGameHiokosi logic, the Wii's own 3D scene on the touch screen) ✔ look.
- Sleep at the bed (to 06:00, Wii sleep rates, fire burns overnight, "too cold" if out) ✔.
- Cooking + campfire tutorials on first visit ○.
- **TESTING.md** is the user's checklist of everything not yet confirmed; add to it, remove what they confirm.
- Session 5 (2026-12-29) ○: **sea crossing** (cross.c, minigame 0x10 MG_IkadaTrunk; swipe down left / right half),
  **Rocky Shoreline** (area index 4): `area_load(n)` / `area_file()` swap stage, collision, items, bushes, map; scenes 0400,
  0401; Lucy runs ahead to the Eastern Beach exit (lucy.c). Debug: AUTOSTART_CROSS, AUTOSTART_LAND. Save flags bits
  10-13 = area, the other areas' item states follow the camp fuel. Short lines (`ui_say`) are on the top screen.
- Session 4b (2026-12-29): scene 0007 at EVBOX_106 once slept, suitcase / raft (camp.c C_CASE / C_CASE2 / C_RAFT by
  raft_stage), materials page (pause.c SCR_RAFT), building minigame (carp.c), scenes 0008 / 0009 at the finished raft,
  item regrowth (items_new_day) ✔ (user, 2026-12-29; regrowth itself not mentioned). Debug: AUTOSTART_SUITCASE. Save flags bits 6 slept, 7 scene 0007, 8-9 raft stage.
- Session 4 (2026-12-28): **Grilling minigame** (cook01.c, swipe = turn over, second swipe = take off; ends in
  cook00.c's result plate via cook_result_open) ✔ (user, 2026-12-28).
- Session 3c (2026-12-01): result plate (dish model + name + stars), eat scene 0001c-0005c by stars and dish values
  by stars x recipe factor, both from FUN_8018e4dc; ingredients used (water -> glass bottle) ○.
- Session 3b (2026-12-01): **Cutting Board minigame** (cook00.c, swipe = swing; tutorial via ui_start_cut) ✔.
- Session 3 (2026-12-01): **Cooking menu** at the kitchen rock (EVBOX_002, A): Cooking Method (cut / grill) ->
  bag + Ingredients row + Cook, Wii rules and recipe/generic-dish matcher in cook.c (host self-test passes:
  `-DCOOK_SELFTEST`) ✔.
- Walk-through bushes that sway + PC_ACT_GRASS ○.

- Session 2 (2026-12-01), all ✔ unless noted: ZR sprint + mirrored tab, touch-screen HUD grid (Aidan block + Lucy
  slot via hud_draw(..., lucy), pause-art location/day row, Items/Make/Save/Menu shortcut buttons that also switch pages
  inside the menu), sand-only night tint, Hobo rides Aidan's back (bone 43) and climbs along the trunk, minitrees walk
  through, C-stick tilt, tree shake reach from the trunk, delete saves (X), frustum culling (chunk_cmsh + .box),
  music streamed from file, sounds stopped before free, C3D cmdbuf 1 MB / C2D 8192. Aim label garbage ○ (watch it).
- Tools: `tools/hud_preview.py` renders the touch-screen layout from the Wii art to preview/ (not committed) - show
  the user previews before changing the HUD. Debug flags: DEBUG_MEM (linear/heap readout, dig failure reason),
  DEBUG_PERF (cpu/gpu ms), DEBUG_GUARD (aim-label overwrite check). Baseline: ~50.7 MB linear free, ~2.2 MB heap used.

## Open / next (priority)
0. **Eastern Beach (area index 1, file Area01)**, where Lucy leads: convert it (`AREAS` in convert.py), open exit box 1001
   (`exits_update` in main.c), chapter step 202 on (FUN_80190ca8). Lucy's own play (stats block on the HUD, commands)
   starts there too.
1. **Cooking.** 3DS controls (user, 2026-12-01): Cutting Board = swipe across the food on the touch
   screen (replaces the Wiimote swing); Grilling = swipe on the items on the touch screen (replaces grab + twist).
   Cutting Board, Grilling, result plate and eat scene done (the last three need the user's test). Ingredient
   status effects are the eight mushrooms only (0x802d6d98), none on Area00: later. Open: keeping a dish instead of eating (FUN_800cab48, what picks it untraced).
2. Kitchen upgrades, then Pan-Frying / Boiling / Steaming / Deep-Frying (Cook03-06).
3. Fire Starter needs Tree Bark, which does not exist on Area00 (Wii data) – later areas.
4. (free)
5. Unknown in Wii code: game start hour on Area00 (port uses 07:00), what starts the story rain, field A-at-campfire
   handler.

## Where things are
- `REFERENCE.md`: formats, text/art groups, motions, lighting, story order, story triggers, fire/fuel, effects,
  cooking, **Dead ends** (functions that are NOT what they look like).
- Key source: main.c (game loop, story, saves, fades, camp fuel), pause.c (menus/save/load/Kindling/key items),
  scene.c, camp.c, bush.c, fire.c, rain.c, sky.c, dig.c, survival.c, menu.c (title).
- Saves: `sdmc:/3ds/castaway3ds/save.bin` (slot 1), `save02..10.bin`; flags u32 bits: 0 log down, 1 scene 0004,
  2 rain, 3 camp lit, 4/5 cook/campfire tutorials; then dig bytes, camp fuel u32.
