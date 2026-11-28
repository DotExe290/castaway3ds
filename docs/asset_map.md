# Asset map (from main.dol + original_assets)

All paths are relative to `original_assets/extracted/DATA/files/`. Addresses are Wii `main.dol` virtual addresses.

## Container format: `WII\0` (`tools/wiiarc.py`)
Big-endian. `magic "WII\0"`, `f32 1.0`, `u32 count`, `u32 named`, then `count × (u32 offset, u32 size)` (offsets relative to the container start, 0x20-aligned). If `named`, a table of 16-byte names follows. Containers nest.
Inner formats seen: `TPL` (0x0020AF30, standard Wii texture), `ZMB GC` (model), `ZAB GC` (animation), `CAE_WII` (2D layout/animation).
The file loader is `CzanFileManager`, request entry `FUN_801be5cc(mgr, path, 0)`, release `FUN_801beafc`.

## Boot / title
| What | Path | Loaded by |
|---|---|---|
| Logo screen (`CLogo`) | `logo/logo_ENG.tpl` (region-specific variants) | strings at 0x802af760.. |
| Title screen (`CSelect`) | `select/select` + language suffix + `.bin` (e.g. `select_ENG.bin`) | `FUN_8002cd80` (string 0x802af724) |

The title archive holds about 50 TPL+CAE pairs (`TIT_S_*` layout names).

## Intro movie: not referenced by main.dol
None of `main.dol` (DATA or UPDATE), the scene scripts or the archives contain a `.thp` name. `movie/` is a dev leftover (it still has CVS folders):
- `dolby.thp`: 640×480, ~29.97 fps, 5.0 s, THP ADPCM 32 kHz stereo (Dolby Pro Logic II splash).
- `ccheaa_L / ccsaca_L / cddana_L / jbaacn_L / jbzdda_L.thp`: 256×256, silent, 2.7–8 s.

The game's real story opening is the in-engine cutscene system (`CttScene*`): `Scene/<lang>AAss.bin` + `.TSB`, built in `FUN_80105624`. `<lang>` comes from `PTR_DAT_802edeb8` (`""`, `ENG/`, `GER/`, `FRA/`, `SPA/`, `ITA/`), `AA` = area number, `ss` = scene. A `C` suffix is used when arg4 == 1. The scene `.bin` is a named WII container (`AAssModel.bin`, `AAssSnd.bin`). `.TSB` is a `TSB\0` script (version float 1.04).

## Stages
`/Stage/Area%02d.bin`, `/Effect/ef_Area%02d.bin` and `Game2D/area%02d.tpl` (minimap) are loaded by `FUN_8003a9a8` through the area-index table at `0x802afa50` (`0,1,2,3,4,11,12,13,21,22,...`).
- **`Area00` = the starting island**: the opening cutscene `Scene/0000` (area index 0) plays here, and its minimap `Game2D/area00.tpl` is the island outline. 72 entries; entry 0 = main ZMB (48 textures, ~19k tris, 58 materials), entry 1 = its TPL (51 images), entry 2 = collision model; then sub-model ZMB+TPL pairs with counts from the per-area table `PTR_DAT_802edf70[area]` (stage init `FUN_80036014`).
- `Area01` = the next area (basecamp beach), same layout.
- The game-flow state machine that picks the area and scene is `FUN_8002947c`.

## Opening cutscene contents (`Scene/ENG/0000.bin`, English; the base `Scene/0000.bin` is Japanese)
`0000Model.bin`: `Model00` = 19 player ZABs (`e01_aomuke`, `e01_getup1`, `e01_stand`, `e01_shout1`, `e01_walk2`, ...), `Model01` = 6 monkey ZABs, `Model02` = `firstaid_bag.zmb/.tpl`, `Model03` = `L_002.zmb/.tpl`, `Model04` = `title_logo.zmb/.tpl` (512x256 RGBA8).
`0000Snd.bin`: 14 standard Nintendo DSP-ADPCM clips (`EV0000_WAKEUP`, `EV0000_FIND`, `PC_ACT_WALK09_k`, `PET_MONKEY_VOICE`, `V_STAS_AKIRA04`, ...).

## Formats decoded so far
- TPL: only formats 5 (RGB5A3), 6 (RGBA8), 14 (CMPR) occur. `tools/tpl.py`.
- ZMB: fully walked per `CzanModel::Bind` 0x801c4b7c, drawn as GX_TRIANGLESTRIP (GXBegin 0x80236efc with 0x98). `tools/zmb.py` documents the layout.
- ZAB: per loader `FUN_801c6828`; pose eval `FUN_801cb3a8`/`FUN_801cbaa0` (local = PSMTXQuat(rot) * scale, translation column = sampled T or bind T); samplers `FUN_801d3078` (T), `FUN_801d3218` (R, C_QUATSlerp `0x802157a4`, eps 0.99999), `FUN_801d33cc` (S); loop wraps last->first over (length - t_last). `tools/zab.py`.
- Skinning: CPU, `FUN_801c7c38`; skin matrix = world * inverse(bind world) (captured with PSMTXInverse `0x80214394` in `FUN_801ccc88`). Node translation lives at +0x60. Verified by posing chr_01 (lying / standing). `tools/zmb.py convert_skinned`.
- Player model = `Character/chr.bin` entry 0 (`chr_01`, 47 nodes, 1921 verts / 2170 tris); entries 3/6/9 = chr_02..04, 12 = monkey (`Saru01`), 15 = dog.
- TSB (scene script), parser `CttScene` vtable 0x802f4058, init `FUN_8010708c`:
  header +4 f32 version; sub-header at +0x10: +0 cut-table offset, +4 model-list offset, +8 u16 cut count, +0xa u16 model count (bound to `AAssModel.bin` via `FUN_8010a074`), +0xc u16 sound-bank count, +0xe u8 scene-sound flag (binds `AAssSnd.bin`), +0x10 colour block, +0x14 ...
  cut table: `{u32 offset, u8 track count}`; each cut (`FUN_8010b5b4`) = track entries `{u32 offset, u8, u8, u8 type, u8}`.
  track types: 0 `CttSceneRoot` (vt 0x802f4220), 1 `CttSceneMdl` (0x802f4140), 2 `CttSceneEff` (0x802f40c0), 3 `CttSceneMsg` (0x802f41c0), 4 `CttSceneCam` (0x802f4078), 5 `CttSceneFade` (0x802f4100), 6 `CttSceneSnd` (0x802f4260), 7 `CttSceneLight` (0x802f7370). Each object's vtable pointer is at +0xf8; slot +0xc = init(obj, scene, tsb, entry).
  The opening `0000.TSB` has 21 cuts; cut 0 = Root, Cam, Mdl x3, Msg, Fade.
- Still to do: each track class's key format and calc (Root, Mdl, Cam, Fade, Snd, Msg needed for the opening), BRSAR streams (BGM).
- SDA bases: r2 = 0x80397d60, r13 = 0x803962e0 (set at 0x8000630c).

## Characters
`Character/chr.bin` (models), `chr_mot_12.bin` / `chr_mot_34.bin` (motions), `toon.tpl`, `shadow.tpl`. Strings at 0x802c2130... Engine model class is `CzanModel`; ZMB/ZAB have no magic check in code, so the parsers must be found by structure.

## Audio
`sound/lib.brsar` + `lib_ENG.brsar` etc. (NW4R sound archive, ~41 MB), loaded via strings at 0x802c4e94. Named entries include `UI_OK`, `UI_CANCEL`, `UI_SELECT`, `UI_WINDOW_OPEN`, `AREA01_*` ambience, and the title BGM. Sound manager: `CzanSoundManager` / `CzanSndStrmObj`.

## Game flow: title -> new game -> ship opening
- Title state machine `FUN_8002d158` (CSelect object, state byte at +0x21ff). Fades step a 0..255 alpha by 8 per frame (short at +0x2204); menu SE ids 0xd / 0xe via `FUN_800a537c`.
- Case 9 = mode chosen: `FUN_80035564(game, mode 0/1/2)`, then current area index = 0x1a (= Area71, the cruise ship). Start-sequence global `*(r13-0x6e40)+4` stays -1.
- Game init `FUN_80026ae8`: start-sequence -1 -> queue command type 2 (enter current area); otherwise type 8 (scripted scene list).
- Command queue: 16 x 0x40-byte ring (`FUN_801029f0` push, `FUN_80102ba0` pop, `FUN_80102c20` peek), consumed by `FUN_8002947c`. Command +0x14 area index, +0x38 scene, +0x3c "C" variant flag.
- Scripted scene lists (type 8): table at 0x802d8910, 100 B each: u32 count, then 12-B entries {u32 area index, u8 scene, u8 flag bits, 2 pad, s32 param}. These are later story/flashback sequences (e.g. 3202 -> 7106 -> 7107).
- The ship opening is area 71's event flow (Stage/Area71.bin is only 10 KB: layout/events, no terrain). Scenes 7100-7108 hold it: 7100/7102 cabin + monkey, 7101 ocean + ship zoom (establishing shot), 7103 tender/stairs, 7104 player asleep -> wakes ("op01_*"), 7105 hatch, swim, fall ("op01_rakka02"), ship burning. Order confirmed from code below.

### Opening order (story system)
- Story dispatcher `FUN_80190590`: progress counter at `*(*(game+0x9c10))+0xd8` = chapter*100 + step; required-area table `PTR_PTR_802f6468[mode][chapter][step]`; chapter handlers per mode (chapter 0 = `FUN_801922b0` for all modes).
- `FUN_801922b0` step 0 queues scene commands (type 0, area = current = 0x1a/Area71) then type 2 "enter area 0" (Area00, start markers 1/1):
  - mode 0 (Akira, chr_01): 7100, 7101, 7102, 7103, 7104, 7105 -> Area00 (whose event 0 then plays 0000, the beach wake-up)
  - mode 1: 7130, 7131, 7132, 7133, 7134 -> Area 1
  - mode 2: 7160, 7161, 7103, 7104, 7105
- Command +0x04 = 1 with +0x0c top 6 bits = clock hour set before the scene (`FUN_800c94e8`): 10 before 7100, 15 before 7102 (mode 0).
- Area event classes `CGmEvNN` (`FUN_801061cc` picks by area index; vtable at obj+0x1e8, slot +0x10 = area handler). `CGmEv71` has only stubs; the ship opening comes from the story system above.

## TSB tracks (opening uses Root, Cam, Mdl, Msg, Fade, Snd; Eff in 7101/7104/7105)
- Class vtables: init = slot +0xc, calc = slot +0x10. Root 0x8010c688/0x8010c6ac, Mdl 0x80109060/0x80109084, Msg 0x8010b078/0x8010b0bc, Cam 0x801086cc/0x801086f0, Fade 0x80108c0c/0x80108c50, Snd 0x8010c900/0x8010c93c.
- Transform-track init (Root/Cam/Mdl): obj+0x1c = track entry, obj+0xfc (Mdl +0x100) = tsb + entry.offset; segment count byte at data+8 (Cam) / +0xa (Root) / +0xc (Mdl); segments at tsb + data[4]; common init `FUN_8010d00c`: obj+0x10 tsb base, +0x14 count, +0x18 segments, +0x20 first start, +0x24 last end (duration).
- Segment (20 B): u32 key count, u32 key offset (from tsb start), f32 t_start, f32 t_end, u8 interp (0 linear, 1 Hermite), u8 parent bone (0xff none), 2 pad. Times in seconds.
- Key (32 B): f32 t, pos xyz, quat xyzw (all-zero quat = identity).
- Evaluator `FUN_8010d03c`: Hermite basis h00=2t^3-3t^2+1, h01=3t^2-2t^3, h10=t^3-2t^2+t, h11=t^3-t^2 with Catmull-Rom tangents scaled by key spacing ((p2-p0)*(t1-t0)/(t2-t0)); end segments use p1-p0. Translation scaled by 10.0 (r2-0x5ec4). World = parent track world * local, or parent model bone * 0.1/0.01 (r2-0x5ec0/-0x5ebc).
- Time step `FUN_8010d784`: time += dt while playing (flag bit31), clamp at duration then event 0x1b/0x1c.
- Cam calc `FUN_801086f0`: evaluator + `FUN_8010d89c` (normalise matrix axes).
- Mdl calc `FUN_80109084`: model slot = s8 at data+0xe; on segment change reads record (20 B; 12 B for TSB ver < r2-0x5f4c) at tsb + data[8] + seg*20: +5 s8 animation index (-1 -> 0), +7/+8/+9 u8, +0xa u16 -> `FUN_8010ab68(models, slot, anim, ...)`; record +0xc/+0x10 = optional (t, value) float curve -> obj+0x134. Model placed with `FUN_801cbf08(model, 0, world)`; character slots scaled via `FUN_8010d82c`.
- Still to decode: model list (slot -> Model0N.bin / character), FUN_8010ab68 argument meaning, Msg (subtitles from ZMS text), Fade, Snd trigger records, how the scene applies the Cam matrix (view convention + FOV), Eff.

## Sound (lib_ENG.brsar)
- Every sound is an RSEQ (DataRef data_type 1 at SoundInfo +0x18). SeqSoundInfo: u32 command offset, u32 bank id.
- BGM ids -> sound index table 0x802c4a18 (resolver FUN_800a50d0, play FUN_800a537c). Title: id 0xd = 519 `B_TITLE`
  (CSelect FUN_8002d158), submenu id 0xe = 520 `B_MENU01`. B_TITLE uses bank 101 (BANK_INST01), ends after ~32.6 s (no loop).
- UI ids 0-3 = sounds 0-3 (UI_OK/CANCEL/SELECT/NO); CSelect cursor handler FUN_8002fc38 plays 2 on move, 0 on confirm,
  1 on back, 3 on a locked item. Each UI sound is one note (key 60) on BANK_SYS_COMMON (bank 0).
- Sky: Stage/bg.bin, table 0x802c31e0 (16 entries), loader FUN_80081870, draw FUN_80081ca8 / FUN_80081d7c.

## Survival stats, clock, status display, minimap
- Stats object gamedata+0x9c08: per character 0x8c B, floats [0] Hydration [1] Stamina [2] Fullness [3] Strength,
  init 100 (FUN_800c147c). Update FUN_8006ab9c runs FUN_8006ae24 once per elapsed game second: rate (table 0x802c1b60,
  Aidan -5/-4/-3/0 per game hour) + Strength -6 per empty Hydration/Fullness + condition table 0x802c1b80, x motion
  factor 0x802c1c70 (player+0x374) or action table 0x802c1df0, x weather 0x802c1e20 (clock+0x7c >> 28), / 3600.
- Clock gamedata+0x9c00: N = 24 real minutes per day (FUN_800c7b20), tick FUN_800c7d98, ms FUN_800c8e88, sky weights
  dawn/day/evening/night FUN_800c8170; hour 6 / 18 play BGM ids 0x5a / 0x5b. Start time of Area00 not traced yet.
- Status display Game2D/ENG/Game2D.bin group 69, update FUN_80055d5c (bar width v*0.94+22, icon fill v*0.32+8 of 48).
- Minimap CysMiniMap (vtable 0x802eeb68), layout Cond2D.bin group 4, update FUN_80057ef0: area origin table 0x802eea40,
  window 0.25 of 512 px, world/2600 per UV, markers (world-centre)/5, rotation 180 - yaw degrees.
