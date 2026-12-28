# Castaway3DS reference — what's already decoded

Read this before tracing anything again. Wii addresses are `main.dol` (Ghidra). Asset paths are under
`original_assets/extracted/DATA/files/`. Reference video: `C:\dev\LIBSRefvid.mp4` (640x360, 80 min).

## Formats (tools/)
- **WII archive**: `wiiarc.parse(buf, off)` -> [(name, off, size)]. Nested.
- **TPL**: `tpl.images(buf, off)` -> (w, h, fmt, rgba). IA4 = fmt 2.
- **CAE_WII layout**: `cae.parse(buf, off)`. Key ids: 6/7 pivot (half w/h), 8/9 centre x/y (640x480 canvas),
  12 priority, 14/15 scale, 16 rotation, 24 alpha, 21 key end. Keys run at 60/s.
- **ZMB model / ZAB anim**: `zmb.py`, `zab.py` (frames / 60). Model node `trans` (parent of `scale` -> `Bip01`)
  carries root motion: the pose already shows the move (see climb.c).
- **ZMS text** (TextLink.bin sections): `item_names(section)` = page 0; `text_pages(section, entry)` = all pages
  (page tables at +0x40, 8 B apart). item_names index = entry + 4.
- **Material flipbooks**: `zmb.Zmb.mat_anim[mat] = (channel, tex frames, end ticks @60/s)` (FUN_801ccee8).

## Text — Text/ENG/TextLink.bin
- Section 0: tutorials (item_names 4 = move/pick-up/food/hydration, 4 pages; 5 = tree shaking; 6 = ZL + Hobo, 2 pages).
- Section 1: Aidan's lines (#177 "Still has some fuel..."); item lines 65/73/74.
- Section 2: got-item (#0 "You got Key Item: %s!", #21 "You got a bag!").
- Section 3: encyclopedia. Section 5: item names.
- Codes: `#cf`..`#cz` highlight (green), `#ba` A, `#bd` ZL/Z, `#bg` +, `#bj`/`#bl` stick, `#bk` pointer.
- Cmn2D.bin string list: speaker names "???", "---", "Aidan"... "Gorilla", then Yes, No, Next, Confirm.
- Not found anywhere readable: "Coconut Tree" first-person label, "You got a coconut!" pick-up line.

## 2D art
- **Cmn2D.bin** g0 font (224 IA4 20x20 glyphs), g1 dialogue banner p_ber_serif01-03 + p_t_waku_on (Next/Confirm bar,
  308x48, grows on x over 10 keys), g2 context icons (0 A, 11 monkey, 13 hand, 17 climb, 19 palm), g3 got-item
  banner P_WAKU01 (slides x 1200->320, height scale 0->2 over 21 keys), g4 Wiimote button glyphs.
- **Cond2D.bin** 0/2 lock-on reticle COM_I_LOCKON; 0/3 COM_BER_MSG; 0/5 speech window COM_BER_SERIF (1024x128,
  box in the middle, crop alpha) + name tab; 0/6-8 COM_BER_ITEM01-03 (item popup pieces, layout untraced);
  0/10 tutorial window 9-slice com_serif_select (fill/edge/corner); 1/1 face speech bubble com_ber_serif01-06.
- **Game2D.bin** g69 status HUD (FUN_80055d5c); 0/2 COM_B_A + P_T_WAKU bar; pause screens (convert PAUSE_SCREENS).
- select/select_ENG.bin: title; submenu groups 14/8/10/20 (+1 = ON). logo_ENG.tpl image 4 = Konami.
- 3DS rule: mirrored draws (negative scale) are dropped — use rotations.

## Characters / motions
- Character/chr_mot_12.bin set 0 = Aidan. Clip = motion id + 1. Motion dispatcher FUN_8004e66c (player state -> motion):
  states 38-40 -> pick-up 9/10/11; 28-30 -> wall grab 12, strokes 13/14 (trans +5 each); 25 -> vine pull-over 15
  (trans +20 up, +8 in); 0xd -> drop 6. Ledges: up 10 = clip 3, up 20 = clip 5, down 10 = clip 4, down 20 = clip 6.
  Climb-down set: clips 19-22 (not ported). Clip 8 = sitting, 2 = idle fidget.
- Aidan clip catalogue (chr_mot_12 set 0 archive index; seen in game unless noted):
  3 ledge climb up 10, 4 ledge drop 10, 5 ledge climb up 20, 6 ledge drop 20, 8 sitting, 9/10/11 crouch pick-up
  (down/hold/up), 12 wall grab, 13/14 climb strokes, 15 vine pull-over, 19-22 vine climb-down set (by root motion,
  not ported), 74-76 tree chopping (user-confirmed; NOT the push), 68-81 also not the push (user watched).
  28/29/30 = log push (two-hand struggle: going into it, pushing, standing up).
  Player state machine FUN_80043348 plays motion ids directly (FUN_8003df58 with iVar23), but its push ids
  0x49-0x4b did not map to the push directly. Push = clips 28 (going into it), 29 (pushing, per press), 30 (standing up), found
  with the viewer.
- chr_mot_pet.bin set 000 = Hobo (monkey Saru01, kind2), 20 clips, no root motion (clip = motion id, FUN_8003e360).
  Filmed: 0-2 / 14-19 standing variants, 3 walk, 6/8/10 lying or curled, 7/16 jumps, 11 leap onto a trunk,
  12 hang/climb on the trunk (loop), 13 come down off the trunk. Set 001 = dog (unused).
- Hobo on Aidan's back (scenes 0004/0005/7105 Mdl tracks): attached to Aidan bone 43 chr_01_Bone01 (bone 16 = Bip01
  Head in 7105 cut 3), identity local keys, pet clip 0, scale 1. Aidan's chr01/kind0: 24 texture names but the last
  mouth frame is texture 24 (25 files) - load the max frame index + 1.
- Coconut thrown by Hobo: FUN_8014ee70 (gravity, monkey voice sound 71), slots managed by FUN_8014fad4 (10).
  Hobo climb state code: not found yet (try FUN_801519e0 / FUN_80153680). FUN_801500ac = generic animal AI.

## World / time
- Time object: FUN_800c8170 sky weights at +0x28..+0x34 (dawn, day, evening, night) from the clock.
- Light colours FUN_800c8958: per light i, colour = sum w[k] * table[i][k]; area mode 0 tables 0x802d6a48 /
  0x802d6a78 / 0x802d6aa8 (list 0x802f2dd0). Day white, night ~(0.35, 0.43, 0.55). Which GX light draws what: untraced.
  Fog colours/ranges also set there (mode >= 2).
- Scene draw FUN_800d438c: clippingDraw, makeShadow, skyDraw (FUN_8008a1fc/214), BG_draw, sheepDraw.
- Stage/Area00.bin: entry 0 stage, 1 TPL, 2 layout (COL_base, CHR_, OBJSET_, LIGS), 3 sea, 4 sea TPL, objects 11-32
  (+28 = TPL). Material 35 = beach whitewash flipbook (tex 20-31). Ground codes 9 sand, 4 grass -> PC_ACT_WALK.
- Item table 0x802b0af0, recipes 0x802b5f08, area event list 0x802d4d18 (untraced; real scene triggers live here).
- Eat: FUN_8006f6e8 -> 8006e6bc -> 8006e904 (row field 8 fullness, 9 hydration, 11 edible).

## Story order (reference video)
5:50 wake on beach -> 6:00 tutorial pages -> got bag / lighter -> 6:50 scene 0001 (famished, Hobo runs to palm)
-> tree tutorial -> shake tree -> coconut -> scene 0002 ("Monkeys CLIMB trees!") -> 8:00 ZL tutorial (2 pages)
-> 8:20 first person: hand cursor, "Coconut Tree" plate on palms, A sends Hobo up -> coconut thrown down
-> ~12:40 buried treasure dig minigame -> ~17:20 scalable wall tutorial.
-> ~17:58 scene 0004 (beach "Heeeeey! Can you hear me?!", then the rock overhang "This is a good spot... camp here")
-> log push -> scenes 0010 (log falls), 0005 (night, "nobody on this island but us") -> 0006 (campfire under the
rock, "Lucky I had this lighter!") -> camp gameplay at night in rain -> sleep tutorial (TextLink 0 #15, 2 pages)
-> cooking tutorial (0 #14) at the kitchen area -> campfire tutorial (0 #53, 2 pages) -> fire-starting minigame.

## Story triggers (main.dol)
- Chapter 0 step function FUN_8018cab4: steps are bits (FUN_8018daf0 test / FUN_8018db2c set); a scene is queued by
  writing its number to byte +0x78 and calling FUN_801029f0. Step 1: scene 1 on trigger 0x68; step 2: scene 2 when an
  object of group 0x14 is taken (the coconut); step 3: scene 3 (0003 = sound only) on trigger 0x66; step 4: scene 4 on
  trigger 0x67; step 5: object 0xf (the log) state 2 -> camp fire 0 gets 4 h of fuel (FUN_800ca758(fire mgr, 4, 0);
  FUN_801a6024 is a register-save helper, the int arg is hours) and scenes 10, 5, 6 back to back; step 6: the player
  has slept (state 2 = asleep); step 7 (needs 6): scene 7 on trigger 0x6a, then project 10 opens (FUN_801041a4).
  Raft done (bit 0x1a) + A at it (action 0x1b): 18:00-05:59 scene 8 "too dangerous", 06:00-17:59 scene 9 "We're
  off!" then minigame 0x10 (MG_IkadaTrunk, paddling); area 4 follows (param 0x6f = 4).
- Building projects: state words gamedata +0x9ae8 + id * 4 (bit 0x1b open, 0x1a done, top nibble = stages built,
  FUN_80035634 adds one). Table 0x802b0188 + id * 0x68: u8 stages, then per stage (0xc B at +8) {list of 4 x {u8 count,
  s32 item}, u8 minigame data set, u32 minigame id}. Names TextLink section 7 (0-9 camp: shelves, beds, kitchen, racks;
  10 Suitcase Raft, 11 Small Raft, 12 Large Raft, 13-15 Signal Fire, ..). Projects 0-9 unlock the camp facilities,
  incl. the kitchen levels (FUN_8002b2d8). Building runs minigame 9 = MG_CarpMix (saw / bind / insert / hammer
  parts CMinigameCarpMix00-03, data MG_CarpMix/%02d/%02d.bin); after it lines 0xa3 / 0xa4 (one stage left) / 0xa5
  (failed). Minigame ids: pointer table 0x802f04b8 + 4 * id (0 = MG_Search, 9 = MG_CarpMix, 0x13 = MG_Cook00).
- MG_CarpMix ported for the suitcase raft (source/carp.c, header has the addresses). Job table 0x802d6fa0 (16 B per data
  set: s8 tool[5], s8 file[5], f32 seconds at 12); tools 0 saw, 1 tie, 2 pegs, 3 insert (hozo joints, not needed yet);
  files MG_CarpMix/<tool>/<file>.bin; tie patterns 0x802f5530[0x802da834[file - 1]] = {rope anim, way} pairs; peg hits
  0x802da8f4[0x802da900[file - 1] * 2]; cameras 0, 1, 3, 2 for tools 0-3 (r2-0x51f0). Minutes a minigame takes: u16
  0x802c3b3a + id * 0x18 (carpentry 40, digging 20, cooking 0). Sound ids there are 3 past the brsar order
  (0x138 = G10_NOKO_UP).
- Object states (per placed object, +0x24 table): 0 normal, -1 / 7 hidden, 9 shown but no action (FUN_8007a9d0). A new
  game's setup is FUN_8007dc20: area 0 hides groups 0x19, 0x1b (raft) and 0xd (the horizon island), suitcase 0x18 = 9.
  Area 0 object groups by index: 9 bed, 10 pit, 11 rock, 12 fire, 13 island, 15 the log, 24 suitcase, 25 raft, 27 half raft.
- In-game scene keys are in stage units / 10.
- Item regrowth: event record +0x10 days to first appearance, +0x12 days to return after taking (0 = never), +0x14 /
  +0x15 season / weather conditions (0 = always); daily FUN_800c42f4 -> FUN_800c743c.
- Fires: manager gamedata +0x9c0c, fuel per fire (7 slots, slot by fire id FUN_800ca610: area 0 -> 0) in game ms at
  +0x8dc, burnt by elapsed game seconds x 1000 (FUN_800c9ca4), added in hours capped at 48 h (0xa4cb800); hours left
  ms / 3600000 (+1 below 48) (FUN_800ca66c). Fuel menu FUN_8015525c: Firewood (68) +8 h, Twigs (63) +4 h.
- Fire starting minigame CMiniGameHiokosi (vtable 0x802f21dc, update FUN_800aa508): see source/fire.c.
- Trigger test FUN_8018dba4(p, id) -> FUN_8006e588(p[0x130], 2, id, area): per-area list at +area*0x44+0x1e0 of
  {type, id} pairs (type table 0x802c2114). Where the region pairs are filled from is not traced yet.
- Scene files: Scene/ENG/AAss[C].bin/.TSB, the C variant chosen by FUN_80105624's 4th argument.
- Effects: Effect/ef_Cmn.bin + ef_Area%02d.bin are 'TEB' banks (WII archive, 20 emitters in Cmn) for the CzanEff*
  particle system (Root/Part/Mdl/Time/KeyList); scene Eff tracks (type 2) reference them. Not decoded yet (rain).
- Trigger volumes = stage layout nodes EVBOX_<id> (romfs:/stage/area00_evbox.bin, tools/convert.py evboxes): 104 is a
  ring of 3 boxes around the start (scene 0001), 103 three boxes east (scene 0004, which begins with the "Land, ho!"
  beach pan), 102 north-east (scene 0003, sound only), 106 (scene 0007), 105 by the cliff; 000-002 sit on the camp's
  OBJSET_basebed / basecamp(+basefire) / baserock. Camp objects bed/camp/rock are parked at y -300 in the layout
  (shown by object state; step 4 sets group 0xd state 5 via FUN_8003a25c — not ported).
- Character collision hits (0x34-B records, FUN_800a5dbc) carry attribute (+0x1a) and id (+0x1b); FUN_8004a580 copies
  {attr, id} pairs to char +0xf30, FUN_80042e70 into the per-area list FUN_8006e588 tests (attr table 0x802c2114:
  index 2 -> 4 = event box). Messages/tutorials: FUN_8005aee0(mgr, char, msg id, mode).
- Effects: rain streak texture = ef_Cmn TPL image 2 (32x32 alpha streak). Part draw FUN_801f9d90 (texture index from
  the part descriptor +0x17c, table at r13-0x6d30 +0x1e8); part calc steps named by strings 0x802e1fd8.. (interval,
  move, whole rot, gravity circle, follow, gravity, billboard, rot, scale, fade, scrpos, texanim, colour).

## Cooking (partly traced)
- Ported (source/cook.c, item/cook.bin): per-method recipe lists (count table 0x802b8638, list pointers 0x802edf30;
  methods = minigames 0x13 Cook00, 0x14 Cook01, 0x16-0x19 Cook03-06; there is no Cook02), ingredient groups
  1000-1008 at 0x802ecf40 + id*4. Matcher FUN_8017cbb8 (first recipe whose ingredient count = chosen count and every
  chosen kind takes a slot). No match -> FUN_8017e8a0 switch: generic recipe 125 + 5*method + {0,1,3,2,4}[class],
  class from FUN_8017f408 (1 = 0x71-0x78 / 0x7a-0x8b veg + mushrooms, 2 = 0x8c-0x99 fruit, 3 = 0x9f-0xb4 meat + egg,
  4 = 0x119-0x140 seafood, mixed or other = 0). Quirk kept: for salads class 3 gives "Fruit Salad" (recipe 127),
  class 2 "Seafood Salad" (the dish names run ??? / Veggie / Fruit / Seafood / Meat for salads and for Pan-Frying).
- Dish item for a recipe = the category 9 row whose field 3 is the recipe index. Model: cook/Cooking_%03d.bin by the
  recipe's sub (FUN_80153a74), e.g. Cooking_001 = ??? Salad.
- Add rule FUN_8017beb0 (cooking case): <= 4 foods (categories 6/8/10), <= 1 seasoning (7); row byte +0x30 bit
  1 << method; plus one Oil (0x5b) for Deep-Frying, one Water Bottle (0x144) for Boiling / Steaming.
- Method screen FUN_80186604 (CysPauseMakeCookMethod, group 55): slot 0 cut always, 1 grill needs fire hours >= 1
  (FUN_800ca66c), 2/3 need the kitchen level FUN_800ca98c(mgr, 8 or 9) (frame 4 = not built) and water / oil + fire;
  +0x72 picks Boil/Steam (frames 0/1) vs Fry/Deep-Fry (2/3) art. Unavailable = colour 0x80 grey.
- Cooking screen art: bag (group 30) at its own keys, title CO_TITLE_COOKIN (group 6 TPL 0), Ingredients row group 48
  (PM_TITLE_GOSEI frame 2), Cook = group 49 PM_MAKE frame 2. Matches the reference video at 28:00 / 29:08.
- Eaten dishes (kinds 0xb5-0x105) use the dish INSTANCE's own fullness (+0x10), hydration (+0x11), status (+0x12)
  (FUN_8006f6e8), not the row. Cooking class FUN_800d6e8c: stars at +0x136f4 (0-5), sums the ingredients' row
  fields 8/9 into FUN_800883a8; stars set in FUN_800d1494 (score vs table 0x802d6e15 + id*7, multiplier table
  0x802d6e44). Not traced yet: how stars scale the sums into the dish values.
- Eating the dish FUN_8018e4dc (ported in cook.c / main.c): fullness / hydration = ingredient row fields 8 / 9
  summed in a byte, then v + v x stars x factor[recipe] (0x802b09a8, per recipe 74..), divided by the eaters; named
  recipes (< 0x7d) drop the ingredients' status bits (FUN_800cf0ec), generic dishes keep them. Eat scene: area's
  folder + number {5,4,3,2,1}[stars] (r2-0x4bbc), C variant (piVar5[0x79]); +10 when cooking with Lucy (Aidan's
  side), Lucy alone +5. Area 0: 0001c "Mmm! This is great!" .. 0005c "Definitely leaves something to be desired".
  piVar5[0x36] != 0 keeps the dish instead (FUN_800cab48 into the bag); piVar5[0x42] (with Lucy) adds mood effects
  FUN_800c3708 (5 stars +1, < 3 stars -3, fullness > 29 +0.5). No minigame (piVar5[0x42] == 0 path): stars rolled
  from 0x802db960.
- Scene names "Scene/%s%02d%02d[C]" (FUN_80105624): group = area code from 0x802afa50 (index 21 = 61: 61xx are a
  later area's scenes, e.g. 6106C-6110C its own eat scenes).
- After cooking FUN_800a8650 removes the ingredients; a Water Bottle (0x144) becomes a Glass Bottle (0x143).
- Grilling ported (source/cook01.c, header has every address): CMiniGameCook01 update FUN_80125208, pieces
  FUN_80126c0c (flag bits of the 0x4c records at +0x207d0: 0 lift, 1 drop, 2 turning, 3 turned, 4 burnt, 6 leaf in,
  7 / 8 leaf away, 9 gone, 10 move finished), browning FUN_800dbce0, grade table r13-0x7970 / 0x802f4780, limits
  0x802d96d0, places 0x802d96e0, stars 0x802d9860. Pan-Frying (0x16) uses the same base class with 6 / 6 / 8 / 10
  pieces (FUN_800d7e24). Food pieces MG_Cooking/a (Grill, Fry, Deep-Fry) or /b (Boil, Steam), item -> file
  FUN_800da5e8. Minigame sound ids run on from 0x160 = G20_COOKING_CUT_OK (0x162 grill fire .. 0x167 danger).
  r13 = 0x803962e0 (r2 = 0x80397d60).
- Result plate: MG_Cook00 cooking_completion (mg_cookcomp_cam, result_data: name box + G_C_STAR x5), leaf L_001;
  other methods' bases MG_Cooking/c (Cookbase_Coco / Kushi / Plate).
- Cutting Board ported (source/cook00.c, header has the addresses): sweep 4 s (r2-0x5548), 5 markers (ctor
  FUN_8013f768), hit window 5 px (r2-0x5520), +2 / -1 (FUN_80140658), knife 0.767 s (r2-0x5a78), rest 0.2 s, pieces
  move 10 px, gauge start/len 0x802da2c0 / 0x802da2cc, size by kind in FUN_80121bdc, stars table 0x802d9508.
  Ingredient pictures MG_Cooking/k/<model>.bin are 640 x 480 TPLs drawn screen-space and cut into vertical strips;
  the knife stands where the cursor's screen x meets y = 5.5 (0x802d9538, FUN_801c011c). Sounds G20_COOKING_CUT_OK /
  CUT_MISS (minigame ids 0x160 / 0x161), music B_M20_COOKING. Banners: lang title_cook00 / order, MG_common 004/010
  G_F_KANSEI "Completed", 004/000 G_F_START. Instructions: MG_common "1. Swing the #bk to cut the ingredients."
  Reaction for the eat scene: +0x1bb78 = 0 (3-5 stars), 1 (2), 2 (1) (FUN_800da3d8); dish values = minigame +0xa6
  shorts (hydration, fullness sums, FUN_800883a8).
- Cutting Board assets: minigame/MG_Cook00.bin (BG_yuka rock board, mg20_cam01 camera, knife + knife_cut01-03,
  gauge CAEs gage250/350/500, cut text, TEB effect). Ingredient models: MG_Cooking/k/%sG_0.. by item (FUN_80123458),
  cut stages MG_Cooking/a/. Cook00 vtable 0x802f46dc (FUN_80121ad8 ctor, 80121bdc init, 80122408 update).
- Minigames (minigame/MG_CookNN.bin + Eng/_lang titles): 00 Cutting Board, 01 Grilling, 03 Pan-Frying, 04 Boiling,
  05 Steaming, 06 Deep-Frying; one class CMiniGameCooking (RTTI 0x802d6f54, code ~0x800d0000-0x800d3000, data
  minigame/MG_Cooking/). Music / sounds not mapped yet.
- Recipes 0x802b5f08 records 74+: {12, dish sub, -1, ingredient[5]}; ingredient ids 1000-1007 are groups
  (FUN_8018be24 maps them to a representative item: 1000->50, 1001->114, 1002->162, 1003->169, 1004->177, ...).
- Dishes are items with row field 0 = 9 and field 1 = the dish sub (e.g. 181 "??? Salad" sub 1, 196 "??? Roast" sub 21;
  named recipes follow: Potato Salad = sub 6). Item row field 0 = category (6 veg/fruit, 10 seafood, 4 material),
  field 12 bits 24-29 = which cooking methods the ingredient allows.

## Areas and the sea crossing
- Area record 0x802edf70[n]; stage file number is not the area index (0x802afa50): index 0 = Area00, 1 = Area01 (Eastern
  Beach), 4 = Area04 (Rocky Shoreline), 6 = Area12 (Mountain Path). STGBOX / LDBOX / MAPSTART_<nn> use the FILE number.
- Chapter step 200 FUN_80190ca8: scenes 0400, 0401, then Aidan at CHR_01, Lucy at CHR_02. Step 201 FUN_8019030c with row
  0x802db7f8: guide goes along ROOTMOVE_00, beckons (motion 0x26), only area 1's exit is open; others: TextLink 1 #300.
- Character/chr_mot_12.bin set 1 = Lucy, same clip numbers as Aidan's set 0.
- MG_IkadaTrunk (class ctor 800b22b4): physics and addresses in the head of source/cross.c. Entries: 0 camera, 1 water TPL,
  2 / 3 sea bed, 4 / 5 far shore, 6 / 7 raft, 8 / 9 paddle, 10 Aidan's motions, 13 Hobo's, 14-16 fish, 17 / 18 bag, 19 effects.
- Minigame sounds and music go through FUN_800a0e34(minigame id, sound id): id 0xfb = the minigame's music, 0xfc-0x1d4 depend
  on the minigame. brsar index out. Look sounds up there, not by counting from another minigame's id.

## Dead ends (checked: NOT what they first looked like - don't re-trace)
- MG_IkadaLake (0x11) = the later crossing with crocodiles, MG_IkadaEscape (0x12) = the escape; the first crossing is 0x10.
- FUN_800ca758(mgr 0x9c0c, hours, fire id): campfire FUEL add (+0x8dc, cap 48 h), not a clock jump.
- FUN_8015525c: the shared camp-facility menu (campfire / water barrel / ...), cases by facility type byte +0x104c;
  items 0x141-0x144 (Plastic / Water / Glass bottles) there fill or use the WATER BARREL (+0xba0, cap 50,
  FUN_800ca900 / FUN_800ca928), nothing to do with lighting the fire. Fuel branch: Firewood 0x44 +8 h, Twigs 0x3f +4 h.
- FUN_800cbb64: equip / unequip (item rows type 0 / 1), not item use on a facility.
- FUN_800ca968: reads and clears a result code at +0x36f4.
- FUN_80178fa4 / FUN_8017955c: draw a recipe's ingredients in the Make/Cook menu (UI only).
- FUN_8002baf0 cases 9 / 10: launch the cooking minigame (alone / with Lucy), not the eat scene; the field scene
  dispatcher FUN_8002947c / CMGScene (music minigame) are not it either - the eat scene is FUN_8018e4dc.
- FUN_80153b9c: counts a recipe's ingredients. FUN_80134ef0 / 80136224 / 80136578 / 80136818: encyclopedia /
  recipe-book UI (trap models, recipe pages), not cooking logic.
- FUN_8018be24: maps an ingredient id / group (1000-1007) to the item whose icon represents it (UI only).
- FUN_800cecc8 / FUN_800cedf4: set "recipe discovered" flags (+0x8f8 / +0xa96), not recipe matching.
- FUN_80180380 / 80180e30 / 801814c8 / 80181880: Make (crafting) menu code using recipe rows.
- FUN_800c987c: true for area ids 7, 15-20 (not a rain query).
- FUN_8018dba4(id): "is the player in event box EVBOX_<id>" (via FUN_8006e588), not a general flag test.
- FUN_8003a25c / FUN_8003a558: switch map objects on (+0x98) by group / the +0x210 object, not item spawns.
- Searches with no hit: literal 21600000 / 0x1499700 (06:00), 'Time Left' / 'Kindling' strings (they are images),
  weather class names (weather is clock +0x7c bits 28-31, rolled daily by FUN_800c7e90).
- Still unknown (tried, not found): the field A-at-campfire handler (action boxes attr 6 -> FUN_8003b6dc), what
  starts the story rain after 0005, the game's start hour on Area00.
