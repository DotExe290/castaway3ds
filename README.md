<div align="center">

# 🏝️ Castaway3DS

**A clean-room New Nintendo 3DS port of *Lost in Blue: Shipwrecked* (Wii, 2008)**

Every system is rebuilt from the decompiled Wii `main.dol` in Ghidra — no guessed gameplay, no guessed constants.

![platform](https://img.shields.io/badge/platform-New%203DS-d12228?style=for-the-badge)
![language](https://img.shields.io/badge/C-libctru%20%7C%20citro3d%20%7C%20citro2d-00599c?style=for-the-badge)
![tools](https://img.shields.io/badge/tools-Python%203-3776ab?style=for-the-badge)
![status](https://img.shields.io/badge/status-vertical%20slice-f0a020?style=for-the-badge)

</div>

---

## ✨ What it is

Castaway3DS is a compatibility engine that runs the original game's data on a New 3DS. The game's own files are converted offline into 3DS-friendly formats; the engine code mirrors the Wii engine (Konami's *zan* engine) function by function, citing the Wii address it was ported from.

> **No game data lives in this repository.** You need your own copy of the game. The converter reads it from `original_assets/` and writes everything the 3DS needs into `romfs/` (both git-ignored).

## 🎯 Goals

| Milestone | Scope | Status |
|---|---|---|
| **1 · Vertical slice** | Title screen, main menu, ship opening, first beach, 3DS controls, dual screens, music + sound | 🟡 In progress |
| **2 · Starting area** | HUD, survival stats, day clock, items, Hobo, tutorials, first minigames | 🔜 Next |
| **3 · Full game** | All areas, Lucy, story chapters, saving, extra modes | ⏳ Later |

### Milestone 1 checklist

- [x] Title screen with the original 3D beach backdrop, logo and CAE menu animations
- [x] Main menu on the touch screen, Options screen (camera speed, invert, volume, subtitles)
- [x] Title music and menu sounds from the original sound archive
- [x] In-engine ship opening (scenes 7100–7105) with faces, expressions, voices and sound effects
- [x] Dialogue box with speaker name plates on the touch screen, skip-intro button
- [x] Beach scene (title card, waking up) on the real island stage
- [x] Island sky dome and clouds, animated sea layer
- [x] Player movement, ground collision and camera from the Wii code
- [x] Status display on the touch screen (Strength, Hydration, Fullness, Stamina) with the original art
- [x] Survival stats draining at the Wii rates, game clock (24 real minutes per day) and day/night sky blending
- [x] Round minimap with Aidan's direction marker
- [x] Trees, bushes, palms and their ground shadows placed from the stage layout; soft shadow under Aidan
- [x] Items on the beach from the original spawn tables; pick up with A, shake coconuts off palms, bag on the touch screen
- [x] Hobo the monkey follows Aidan (stand-in follow AI)
- [x] Aidan's backpack; trees, palms and bushes block movement (their own collision hulls)
- [x] Pause menu on the top screen from the original layouts: Items (21-slot bag with item icons) and Make Tools (all 74 crafting recipes)
- [ ] Tutorials, tree sway, Hobo's original AI and coconut fetching, Rest / Save / Key Items pages, original-style Options

## 🎮 Controls

| 3DS | Action |
|---|---|
| Circle Pad | Move |
| C-Stick | Camera |
| L | Re-centre camera |
| ZL | Toggle first-person view (look around with the sticks) |
| A / touch | Confirm; in game: pick up an item, or shake a palm/tree to drop what hangs on it |
| B | Back |
| START | Next cutscene; in game: pause menu (Items, Make Tools, ...) |
| SELECT (in the pause menu) | Back to the title screen |
| SELECT or tap the bottom strip | Skip the whole intro |

## 🛠️ Building

**Requirements:** [devkitPro](https://devkitpro.org/) (devkitARM, libctru, citro2d, citro3d, tex3ds), Python 3 with `numpy`, your own extracted game files in `original_assets/extracted/DATA/files/`.

```sh
python tools/convert.py   # converts the original files into romfs/ (~2 minutes)
make                      # builds castaway3ds.3dsx
```

Run `castaway3ds.3dsx` on a New 3DS (Homebrew Launcher) or in [Azahar](https://azahar-emu.org/). Sound needs `sdmc:/3ds/dspfirm.cdc` (dump it from your console with DSP1).

<details>
<summary><b>Debug builds</b></summary>

```sh
make EXTRA_CFLAGS=-DDEBUG_HUD                                   # CPU/GPU frame times on the touch screen
make EXTRA_CFLAGS='-DAUTOSTART_SCENE=2 -DAUTOSTART_T=4.0f'      # jump to opening scene 2 at 4 s
make EXTRA_CFLAGS='-DAUTOSTART_SCENE=0 -DAUTOSTART_T=14.8f -DAUTOSTART_FREEZE'   # freeze a frame
make EXTRA_CFLAGS=-DAUTOSTART_GAME                              # start on the beach
```
</details>

## 🗂️ Project layout

```
source/        3DS engine (C): render, skinning, cutscenes, menu, audio, sky, UI
tools/         Offline converters (Python): containers, textures, models, animations,
               scenes, 2D layouts, sound archive + sequenced-music renderer
docs/          Reverse-engineering notes (asset_map.md: formats, flow, Wii addresses)
romfs/         Converted data (generated, git-ignored)
```

## 📜 Update log

### 2026-12-29 (session 5, the second island)
- **Sea crossing:** after "We're off!" Aidan paddles the suitcase raft on the touch screen: swipe down on the left or right
  half to pull that oar, steer for the far shore, 60 seconds. Physics, time limit, models and music are the Wii's.
- **Rocky Shoreline:** the second area, with its own ground, items, bushes and map, and its two landing scenes. Lucy runs
  ahead to Eastern Beach, which is not in the port yet. Saves remember the area.
- **Dialogue:** Aidan's short lines moved to the top screen.
- **Fixed:** the suitcase scene did not start after sleeping until the game was saved and loaded; tapping the lower touch
  screen during the building and cooking minigames could open the menu.

### 2026-12-29 (session 4, building the raft)
- **Building minigame:** with a stage's materials in the bag, press A at the suitcase to build it on the touch screen, in
  80 seconds: saw the wood (rub), then tie eight knots the way their arrows point, or drive in three pegs (strike down).
  Two stages finish the raft; each takes 40 minutes, and a failed try costs the materials, as on the Wii.
- **Finished raft:** at night Aidan says it's too dangerous to leave; by day he sets off (scene 0009). The crossing
  itself is not in yet.
- **As on the Wii:** the suitcase lies on the beach from the start, and the island on the horizon only shows from the
  "Land, ho!" scene.

### 2026-12-29 (session 4, the suitcase)
- **Next story scene:** after the first night at camp, walk east along the beach and Aidan finds the suitcase (scene
  0007) and decides to build a raft.
- **Suitcase raft site:** the suitcase stays on the beach with a mallet prompt; A lists what the next stage needs and
  how much of it is in the bag. Building it (the Wii's saw / tie / join / hammer minigame) is not in yet.
- **Items come back:** beach items return after the Wii's own number of days (sticks and driftwood 1, vines 1-2;
  water bottles never). Driftwood first washes up on day 2.

### 2026-12-28 (session 4, grilling)
- **Grilling minigame:** 1-4 foods become 4-8 pieces on the Wii's hot slab. Each browns at its own speed; swipe a piece
  to turn it over, swipe it again to take it off on a leaf. A "!" warns when a side is about to burn, burnt pieces
  shrink and cost points, and the Time bar runs out after 40-85 s. Then the result plate and Aidan's reaction, as with
  the Cutting Board. Browning speeds, grading, time limits and stars are the Wii's.

### 2026-12-01 (session 3, cooking part 3)
- **Dish result:** after "Completed" the Wii's result plate: the dish's own 3D model on its leaf, the dish name and
  1-5 stars (A or a tap to go on).
- **Eating it:** Aidan's eat scene at the beach camp (scenes 0001c-0005c) by the stars, as the Wii picks it: 5 "Mmm! This is great!", 4 "This is pretty good!",
  3 "Hey, not bad.", 2 "Meh, I guess it's food, at least.", 1 "Definitely leaves something to be desired."
  The ingredients are used up (a Water Bottle leaves its Glass Bottle) and the dish fills water and food: the
  ingredients' values, raised by the stars times the recipe's own factor (the Wii's eating code).
- Recipes: every Wii dish for the method (51 named + the generic ??? / Veggie / Fruit / Meat / Seafood ones), and
  seasonings (Rock Salt, Yellow Seeds, Chili, Herbs: one per dish) count toward recipes like Potato Salad.
- Knife: faster swing so markers can be hit; drawn over the food.

### 2026-12-01 (session 3, cooking part 2)
- **Cutting Board minigame** (Cutting Board method, Cook): the tutorial on the top screen, then on the touch screen
  the Wii's rock board, knife, gauge and each ingredient's picture. The cursor runs along the gauge; swipe across the
  food as it passes a marker to cut there (hit +2, miss -1, the Wii's sounds and music). Pieces split off where you
  cut. After the last ingredient, "Completed" and the Wii's star rating; the ingredients are used up and the dish is
  eaten (water and food from its ingredients).
- Not yet: the dish plate with name and stars, Aidan's eat scene, the other methods' minigames (Grilling next).

### 2026-12-01 (session 3, cooking part 1)
- **Cooking menu at the kitchen rock:** press A there to open Cooking. First the Cooking Method screen (Cutting Board
  always, Grilling only while the campfire has fuel; the two kitchen upgrades show as not built yet), then the bag with
  the Ingredients row and the Cook button, all from the Wii's own art. Usable ingredients are highlighted; A puts one
  on the row, Up moves into the row (A takes an ingredient back, or presses Cook).
- **Wii cooking rules:** which ingredients each method takes, at most four foods and one seasoning, the Wii's recipe
  list per method, and the generic dish when nothing matches (??? / Veggie / Fruit / Meat / Seafood ...).
- Not yet: the cooking minigames (Cutting Board first), the dish result with stars, eating it, the dish's effects.

### 2026-12-01 (session 2, started 2026-11-30 late)
- **ZR sprint:** hold ZR to run faster (stamina, water and food drain a little quicker while sprinting); a "ZR > runner" tab in the top-right mirrors the ZL tab.
- **Square minimap** with a slim brown border and drop shadow, as on the Wii; the tap-to-enlarge big map is gone.
- **Touch screen:** the Menu button no longer has a white box behind "Menu"; tapping anywhere on the touch screen closes the pause menu; the Menu and ZL tabs darken in place when pressed (no more gap at the screen edge); ZL tab text, arrow and eye share one centre line.
- **Cutscene sound:** the beach and waves ambience keeps playing (at 60%) under the beach cutscenes.
- **Smoother start to running** (longer stand/run blend).
- **First person:** the hand and "Coconut Tree" plate sit on the tree on screen and follow it a little past the aim before letting go.
- **Cutscene mouths:** Aidan's last mouth frame now loads (it drew untextured, which flickered on his face).
- **Climbing:** ledge climbs and drops always land past the edge (no more sliding back down after a far climb, or standing stuck in the ground after a drop); the climb prompt also shows right up against a ledge.
- **Walk-through plants:** the bush-height small trees (minitree01-04) now pass through and sway like the bushes; the rustle is at half volume.
- **Hobo up a palm:** climbs along the (leaning) trunk, pressed against it, instead of straight up beside it.
- **High ledge drops:** the camera rises over the cliff top and tilts down instead of being blocked by the wall.
- **ZR tab** laid out exactly like the ZL tab on the mirrored art.
- **Delete saves:** press X on a slot in the Save or Load list; "OK to delete data?" (No pre-selected) removes it.
- **Load Game** plays one click instead of 3-4 stacked sounds.
- **Hobo rides on Aidan's back** (on the same back bone and pose the cutscenes use); he jumps off to fetch a coconut, or where a cutscene leaves him, then runs back and jumps up onto Aidan again. On a palm his body hugs the trunk.
- **Menu hint bar:** "A OK" is text like the other buttons (no lone A icon).
- **Faster rendering:** the island and its trees are split into chunks (606 + 108) and only the chunks in view are drawn; off-screen bushes are skipped too. Nothing changes on screen. Debug builds can show CPU / GPU time per frame (DEBUG_PERF).
- **Campfire from any side:** the fire answers A from all around the pit, not only inside the Wii's rectangular event box. The prompt shows the game's own campfire icon at the fire and its "Zz" icon at the bed (the cooking-pot icon is ready for cooking).
- **Menus open without the hitch:** music now streams from the file in small slices instead of loading the whole track (up to 4 MB) first; this also frees several MB of graphics memory.
- **Stability:** a sound freed while still playing is stopped first (the audio system wrote into reused memory), and the GPU command buffer and 2D draw limit are larger. Aimed at the garbled "Coconut Tree" label and the menu failing after long play.
- **New touch-screen layout** (all Wii art): Aidan's status block with a slot under it for Lucy's (her block appears there once she joins), the square minimap, Current Location and Day / time from the pause menu, and four shortcut buttons (Items, Make Tools, Save, Menu) that open the menu straight on that page. At night only the sand darkens, fading with the time of day. `tools/hud_preview.py` renders the layout to PNGs for review.

### 2026-11-30 (03:00)
- **Pause menu as on the Wii:** the island map under drifting clouds, Current Location / Aidan's Island, Day and clock, the status block (faces, Life bar, Water / Food / Stamina), the button-hint bar and the menu music.
- **Save / Survival:** ten save slots on a wheel; the selected slot shows Aidan, the time, the day, his stats and the location; "OK to save / overwrite data?" and the "Saving." window. Continue loads the newest slot.
- **Cutscenes in play fade** to and from black, and use the island's time of day for sky and light.
- **After the log falls:** the clock jumps 4 hours (as the game does), scene 0005 plays at nightfall, then scene 0006 at the campfire under the rock, and play resumes there with the sleeping tutorial.
- The low shot of Aidan's face in scene 0005 no longer shows the sand from below.
- Aidan holds the coconut in scene 0002.
- **Scene 0010** (the log falling) now plays before 0005, straight after the push, as the game's story step does.
- **Story triggers from the game's own event boxes:** scene 0001 starts when you leave the start area, and scene 0004 ("Land, ho!" / "Heeeeey! Can you hear me?!" / the camp spot) plays when you reach the eastern part of the island.

### 2026-11-30 (00:45)
- **Buried-item digging** on the touch screen (Lost in Blue 2 style): the island's four dig spots and their clam chances from the Wii item tables, the Wii's sand, dig stamp, bag art and dig music. Rub to shove the sand aside (it piles up and sprays), drag clams into the bag; Aidan kneels while digging.
- **Log push**: mash A with Aidan's two-hand push clips, the log slides with each push, rolls off the cliff, and the log scene plays once you're on the beach; the cliff opens for climbing and it's saved.
- **Hobo coconut fetch**: aim in first person at a palm ("Coconut Tree"), A sends Hobo up to knock the coconut down.
- **Night lighting** from the Wii's time-of-day light tables, also on the touch-screen sand; **big map** on a minimap tap; **whitewash** washing in and out (the sea's texture scroll).
- Fixes: menu memory, climb prompts and camera, mouth flicker, coconut held in scene 0002, ZL hold, many more.

### 2026-11-29 (evening)
- **Tutorials** open in the Wii's brown window, type out, and show an animated **Next / Confirm** button; the first tutorial now has all four of its pages (moving, picking up, food going bad, hydration / fullness).
- **"You got a bag!" / Lighter** use the Wii's blue banner sliding in, with the item jingle.
- **Scene 0001** (Aidan is hungry) plays after you walk off from the start, then the **tree-shaking tutorial**.
- **Tree shaking** shows a close-up of the palm's base on the touch screen; the trunk bends as you swipe.
- **Climbing** follows each Wii motion's own root movement: no more floating over the vine top or sinking through the map on small drops; small and high ledges use their own climb / drop motions.
- **Camera** swings behind Aidan and locks while climbing walls and high ledges, follows him smoothly through the pull-over, and watches from the front on high drops.
- **Beach whitewash** animates (the stage's 12-frame texture flipbook).
- Spoken lines use the Wii's rounded speech window; "Game saved." shows on the top screen; save / load verified.

### 2026-11-29 (later)
- **Konami splash** at startup (skip with A); the intro fades in from black, START skips it, bigger skip hint, quicker typing tick.
- **Saving and loading:** Save in the pause menu, **Load Game** on the title menu (one save slot on the SD card).
- **Climbing** uses Aidan's grab, left / right arm strokes and pull-over motions; the A icon presses in and out to show you keep pressing A. Aidan-height ledges can be climbed up and dropped down.
- **Feel:** tighter turning, easier reach for items and trees, walkable drops, faster pick-up that ends as soon as he's upright, bushes no longer snag, Aidan stops at walls instead of clipping in, survival gauges drain at 60% of the Wii rate.
- Tutorial text centred in its box.

### 2026-11-29
- **Climbing:** at the scalable cliff on the first beach, A grabs the wall, each A press climbs a step, and Aidan pulls himself over the top; on the top edge, A drops him back down. Uses his own climbing motions and sounds from the game files, with the game's climbing icon as the prompt. Cliffs can no longer be walked straight up.

### 2026-11-28 (23:40)
- **New touch-screen layout:** a smaller status display top-left (with room for Lucy's later), a bigger round map top-right set straight into the sand, and Items / Make Tools / Save buttons along the bottom made from the pause menu's own icons.

### 2026-11-28 (23:20)
- **Footsteps match the ground:** each of the island's surface codes picks the game's own walking sound (sand on the beach, a softer step on grass and in the jungle, and so on), with no more doubled or spammed steps.
- **Touch Items button** next to the minimap, made from the pause menu's own Items art; tapping it opens the bag.

### 2026-11-28 (22:30)
- **Footsteps** land on each foot as Aidan runs (instead of once per stride), and are quieter.
- **Subtitles type out** like the original's message window, with the game's soft text-tick sound kept below the voices.

### 2026-11-28 (21:55)
- **Start of gameplay** (after the intro or a skip): the island fades in from black with the game's first tutorials (moving and the A button, first-person view) written for the 3DS buttons, then "You got a bag!" and "You got Key Item: Lighter!". A steps through them.

### 2026-11-28 (21:50)
- **Item sounds:** the game's own pick-up jingle, tree-shake rustle, and the fall/land sounds when a coconut drops.
- **Aidan's item lines** from the game text: "My bag is full. I'd better organize it.", "I can't eat this like it is." and "I can't drink this. It's empty." appear in his dialogue box on the touch screen.

### 2026-11-28 (21:45)
- **Fixed black intro scenes and flashing white water:** the 3DS ran out of GPU memory once the trees, items, Hobo and menus were loaded. GPU memory is now 64 MB, and the pause menu's art loads only while it is open.
- **Tree and palm shadows follow the sun** using the game's own shadow animations: long in the morning, short under the trees at noon, long the other way at sunset, fading out at night.

### 2026-11-28 (21:20)
- **The game's own font:** all menu, options, dialogue, name-plate and pause-menu text now uses the original typewriter font from the game files (Cmn2D.bin, 224 glyphs) instead of the 3DS system font.

### 2026-11-28 (19:20)
- **Eat and drink:** press A on an item in the pause menu's Items page. Values come from the game's item table (a coconut gives +4 hydration and +4 fullness, a water bottle +50 hydration and leaves an empty bottle, Red and Yellow Medicine +50 strength or stamina). Only things the game lets you eat raw can be eaten.
- **Status display fix:** the fullness and stamina gauges were swapped; they now show the right stats.
- **Hobo's shadow** now sits under his body.

### 2026-11-28 (18:30)
- **Pause menu (START)** on the top screen, built from the game's own layouts: the book background, Menu title and the Items / Make Tools / Rest / Save / Key Items / Back tabs.
- **Items:** the original 3 x 7 bag with every item's real icon; items stack only as far as the game allows (arrows by 10, most things one per slot).
- **Make Tools:** the ten crafting categories with all 74 recipes from the game data (bows, spears, tools, rods, traps, arrows, lures, fire starters, instruments, jewellery, medicine, materials); materials you have are bright, missing ones dim; Make uses them up and puts the new item in your bag.
- The touch-screen bag button and pick-up note are gone; the touch screen is back to the original status display and map.
- **Shadows** under Aidan and Hobo are much smaller and lighter, right under their feet.

### 2026-11-28 (17:40)
- **Items on the beach:** the 70 pick-ups of the first area come straight from the game's own spawn tables, with their real models and names: water bottle, twigs, driftwood, sticks, vines, seaweed, red fruit and coconuts.
- **Pick up with A.** Coconuts, sticks and vines hang in the palms and trees; press A underneath to shake one loose, then pick it up.
- **Bag:** a round vine-ringed bag button left of the minimap (or Y) opens your inventory; a short "Got ..." note shows each pick-up.
- **Hobo** the monkey follows Aidan around the island with his own animations and a shadow.
- **Aidan's backpack** now shows on his back (the game's own bag texture, switched on as after he picks it up).
- **Trees, palms and bushes are solid:** each uses its collision hull from the game files.
- The bag panel draws above the status display.

### 2026-11-28 (17:10)
- **Trees and shadows:** all 180+ palms, bushes, small trees, jungle tree walls and vines are placed from the island's own layout markers, with their painted ground shadows, in gameplay and in the beach scene.
- **Aidan's shadow:** the game's soft shadow disc under his feet.
- **Audio mix:** beach ambience at a quarter of its old level (menu and gameplay); title music a little quieter and now fades out over its last 3 seconds while the sea rises in.
- **First-person zoom** hides Aidan in the first moments of the glide, so his face never fills the screen.

### 2026-11-28 (16:45)
- **Sea fixed:** water materials now blend additively like on the Wii, so the sea is bright turquoise with white surf where the waves meet the beach.
- **Beach ambience** in gameplay (the game's own day-beach and waves loops).
- **Title music** plays once; the sea ambience plays quietly underneath and rises when the music ends.
- **Options screen** restyled with the game's menu bars and dialogue panel; menu sprites no longer show a thin line at their edges.
- **Camera** no longer pushes through cliffs or past the edge of the map; Aidan fades out when the camera is pressed right behind him.
- **First-person view on ZL** from Aidan's head: a quick zoom into his head, the game's own camera on/off sounds, and a slim vine-edged ZL tab in the corner that presses in.

### 2026-11-28 (12:40)
- **Status display** on the touch screen using the game's own art: Aidan and Hobo portraits, the Strength bar and the Hydration / Fullness / Stamina gauges with their numbers.
- **Survival stats** now drain exactly as on the Wii (per game hour: Hydration −5, Stamina −4, Fullness −3; Strength only drops when Hydration or Fullness is empty).
- **Game clock**: one day lasts 24 real minutes; the sky blends between dawn, day, evening and night.
- **Redesigned minimap** in the bottom-right corner: the game's vine wreath as the base with a clean bevelled rim, so no vine covers the map, and a soft inner shadow.
- **More detailed map**, generated from the game's own files: the original island map keeps its shapes and colours, with the in-game sand, grass, rock and water textures as surface detail, raised-looking cliffs, shoreline foam and deeper water further out.

### 2026-11-28 (12:20)
- **Audio fixed:** title music now streams in small slices (one big buffer slowed the emulator to ~40% and distorted it); fixed a crash when the intro started.
- **Faces fixed:** lossless character skins and decal colours kept through conversion — no more outlines around eyes and mouths.
- **Speaker name plates** in the dialogue box, with the original per-speaker colours.
- Aidan's bag no longer flashes; per-material transparency now follows the Wii rules.
- Sea layer on the beach; skinning only recomputes moving parts (faster).
- Debug builds: frame-time overlay and jump-to-scene/gameplay switches.

### 2026-11-27
- Main menu driven by the original layouts, Options screen, dialogue subtitles.
- Full in-engine ship opening (7100–7105) and the beach scene, with faces and expressions.
- Wii 3D beach behind the title, island sky dome and clouds, skip-intro button.
- Sound archive tools: menu sounds plus the title theme rendered from its note sequence.
- Cutscenes keep time with the real clock so voices stay in sync.

### 2026-11-26
- Project start: Makefile, project rules and asset converters (containers, textures, models, animations).
- First runnable slice: title screen and the beach with an animated, controllable Aidan.
- Collision, spawn point and display fixes; title-flow and opening research.

## ⚖️ Legal

This is a non-commercial fan project for preservation and research. *Lost in Blue* is © Konami Digital Entertainment. No copyrighted game data is included or distributed; you must own the game to use this project.
