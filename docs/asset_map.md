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
- `Area00` = whole-island overview map.
- **`Area01` = first playable beach (basecamp).** It holds 72 entries: ZMB terrain/props (entry 0 is the main mesh, 46 textures named `*.tga`), large TPL atlases, ZAB animations (`COL_water01_*` and others).
- The game-flow state machine that picks the area and scene is `FUN_8002947c`.

## Characters
`Character/chr.bin` (models), `chr_mot_12.bin` / `chr_mot_34.bin` (motions), `toon.tpl`, `shadow.tpl`. Strings at 0x802c2130... Engine model class is `CzanModel`; ZMB/ZAB have no magic check in code, so the parsers must be found by structure.

## Audio
`sound/lib.brsar` + `lib_ENG.brsar` etc. (NW4R sound archive, ~41 MB), loaded via strings at 0x802c4e94. Named entries include `UI_OK`, `UI_CANCEL`, `UI_SELECT`, `UI_WINDOW_OPEN`, `AREA01_*` ambience, and the title BGM. Sound manager: `CzanSoundManager` / `CzanSndStrmObj`.
