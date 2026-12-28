/* Title screen + main menu (Wii CSelect, select/select_ENG.bin), played from the original CAE keyframes.
 * Layout data: tools/convert.py title_sheet() -> romfs:/ui/title.lay + title.t3x.
 * Wii canvas is 640x480. Top screen shows the title group at 400x240 (16:9 stretch as on the Wii);
 * the menu items move to the touch screen at 0.75 scale. */
#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { LAYOUT_TITLE = 0, LAYOUT_ITEM_OFF = 1, LAYOUT_ITEM_ON = 5, MENU_ITEMS = 4, LAYOUT_SUB_OFF = 9, LAYOUT_SUB_ON = 13,
       LAYOUT_COUNT = 17 };
/* Survivor Mode submenu (select_ENG.bin groups 14/8/10/20 and their ON art), top to bottom as on the Wii:
 * Load Game, New as Aidan, New as Lucy, Back */
enum { SUB_LOAD, SUB_AIDAN, SUB_LUCY, SUB_BACK, SUB_ITEMS };
static bool in_sub;
static float t_sub; /* time since the submenu opened (its entries slide in like the main ones) */
static int sub_sel, chosen;
#define CAE_KEYS_PER_SEC 60.0f  /* CAE animation block field: 60 */
#define FADE_STEP        8      /* FUN_8002d158: screen fade alpha +-8 per frame (short at +0x2204) */
/* Bottom-screen placement of the menu column (3DS layout choice, not Wii data). */
#define MENU_SCALE       0.75f
#define MENU_OX          (140.0f - 518.0f * MENU_SCALE) /* puts Survivor Mode's resting x (518) at 140 */
#define MENU_OY          (30.0f - 250.0f * MENU_SCALE)  /* first row (y 250) at 30 */

typedef struct { float cx, cy, hw, hh, alpha; } Key;
typedef struct { u32 sprite, prio, blend, nkeys; Key *keys; } Elem;
typedef struct { u32 n; Elem *e; } Layout;

static Layout lay[LAYOUT_COUNT];
static u8 *lay_data;
static C2D_SpriteSheet sheet;
static float t_title, t_on;
static int sel, fade, state; /* state: 0 running, 1 fading out, 2 done */
static bool in_options;
static int opt_sel;


/* Title 3D backdrop (select_ENG.bin top entry 1; Wii main.dol: 0x8002e6c8 loads it, 0x8002eb30 draws it):
 * model 0 beach/sky/ocean, model 1 palm, model 2 camera rig; GXPerspective 45 deg, near 1, far 10000;
 * view from node cam6:4 to cam6:4.Target. All three animations loop. */
#define TITLE_FOVY 45.0f
#define TITLE_NEAR 1.0f
#define TITLE_FAR  10000.0f
enum { TM_BG, TM_PALM, TM_CAM, TM_COUNT };
static Skel *tmodel[TM_COUNT];

/* Menu audio (tools/convert.py audio()): BGM id 0xd = B_TITLE started by CSelect (Wii main.dol: 0x8002d158);
 * UI ids from the cursor handler 0x8002fc38: 0 UI_OK confirm, 1 UI_CANCEL back, 2 UI_SELECT move, 3 UI_NO locked. */
enum { CH_UI = 0, CH_AMB = 22, CH_BGM = 23 };
/* 3DS presentation: the game's sea loop (EV_ALL_SEA) plays quietly under the title theme, then rises once the
 * theme (one pass, no loop in its RSEQ) has finished, so the menu never falls silent or cuts in abruptly. */
#define AMB_QUIET 0.0625f /* user request: a quarter of the earlier 0.25 / 0.70 */
#define AMB_FULL  0.175f
#define AMB_RISE  0.0025f /* volume per frame once the theme starts fading out (~1.5 s) */
/* shortcut: 3DS mix levels chosen by ear (user: title theme too loud, its end too abrupt); not from main.dol */
#define BGM_VOL  0.6f
#define BGM_FADE 3.0f /* seconds faded out before the theme ends */
static float t_bgm;
static Sound *amb;
static float amb_vol;
enum { UI_OK, UI_CANCEL, UI_SELECT, UI_NO, UI_COUNT };
static Sound *bgm, *ui_snd[UI_COUNT];
static void ui_play(int id) { sound_play(ui_snd[id], CH_UI, false, 1.0f); }
void ui_sound(int id) { if (id >= 0 && id < UI_COUNT) ui_play(id); } /* shared with the pause menu */
static Anim *tanim[TM_COUNT];

static int cmp_prio(const void *a, const void *b) /* higher CAE priority is drawn first (further back) */
{
	return (int)((const Elem *)b)->prio - (int)((const Elem *)a)->prio;
}

bool menu_load(void)
{
	sheet = C2D_SpriteSheetLoad("romfs:/ui/title.t3x");
	size_t size;
	lay_data = read_file("romfs:/ui/title.lay", &size);
	if (!sheet || !lay_data || memcmp(lay_data, "CLAY", 4)) return false;
	/* bilinear: sprites are scaled (0.625 top, 0.75 menu, 2x for halved wide art); default sampling is nearest */
	for (size_t i = 0; i < C2D_SpriteSheetCount(sheet); i++)
		C3D_TexSetFilter(C2D_SpriteSheetGetImage(sheet, i).tex, GPU_LINEAR, GPU_LINEAR);
	static const char *names[TM_COUNT] = { "bg", "palm", "cam" };
	for (int i = 0; i < TM_COUNT; i++) {
		char mp[64], tp[64], ap[64];
		snprintf(mp, sizeof(mp), "romfs:/title/%s.cskn", names[i]);
		snprintf(tp, sizeof(tp), "romfs:/title/%s", names[i]);
		snprintf(ap, sizeof(ap), "romfs:/title/%s.canm", names[i]);
		if (!(tmodel[i] = skel_load(mp, tp)) || !(tanim[i] = anim_load(ap))) return false;
	}
	static const char *ui_names[UI_COUNT] = { "ui_ok", "ui_cancel", "ui_select", "ui_no" };
	for (int i = 0; i < UI_COUNT; i++) {
		char sp[48];
		snprintf(sp, sizeof(sp), "romfs:/snd/%s.cdsp", ui_names[i]);
		if (!(ui_snd[i] = sound_load(sp))) return false;
	}
	if (!(bgm = sound_load("romfs:/bgm/b_title.cpcm")) || !(amb = sound_load("romfs:/snd/amb_sea.cdsp"))) return false;
	u8 *p = lay_data + 4;
	u32 n;
	memcpy(&n, p, 4); p += 4;
	if (n != LAYOUT_COUNT) return false;
	for (u32 l = 0; l < n; l++) {
		memcpy(&lay[l].n, p, 4); p += 4;
		lay[l].e = calloc(lay[l].n, sizeof(Elem));
		for (u32 i = 0; i < lay[l].n; i++) {
			Elem *e = &lay[l].e[i];
			memcpy(e, p, 16); p += 16;
			e->keys = (Key *)p; /* 4-byte aligned: every record before is a multiple of 4 */
			p += e->nkeys * sizeof(Key);
		}
		qsort(lay[l].e, lay[l].n, sizeof(Elem), cmp_prio);
	}
	return true;
}

static float lay_alpha = 1.0f; /* the title art fades with the Load list's cross-fade */
static void layout_draw(int l, float t, float sx, float sy, float ox, float oy)
{
	int k = (int)(t * CAE_KEYS_PER_SEC);
	for (u32 i = 0; i < lay[l].n; i++) {
		const Elem *e = &lay[l].e[i];
		const Key *key = &e->keys[k < (int)e->nkeys ? k : (int)e->nkeys - 1];
		if (key->hw <= 0.0f || key->hh <= 0.0f || key->alpha <= 0.0f) continue;
		C2D_Image img = C2D_SpriteSheetGetImage(sheet, e->sprite);
		C2D_ImageTint tint;
		C2D_AlphaImageTint(&tint, key->alpha / 255.0f * lay_alpha);
		if (e->blend) { /* TIT_LIGHT: additive, so only its rays brighten what is behind it */
			C2D_Flush();
			C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE, GPU_SRC_ALPHA, GPU_ONE);
		}
		C2D_DrawImageAt(img, (key->cx - key->hw) * sx + ox, (key->cy - key->hh) * sy + oy, 0.5f, &tint,
		                2.0f * key->hw * sx / img.subtex->width, 2.0f * key->hh * sy / img.subtex->height);
		if (e->blend) {
			C2D_Flush();
			C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
		}
	}
}

static float title_length(void)
{
	u32 m = 0;
	for (u32 i = 0; i < lay[LAYOUT_TITLE].n; i++)
		if (lay[LAYOUT_TITLE].e[i].nkeys > m) m = lay[LAYOUT_TITLE].e[i].nkeys;
	return m / CAE_KEYS_PER_SEC;
}

/* Row centre of a menu entry's layout on the touch screen, from its unselected text element's resting key. */
static float layout_y(int l)
{
	const Elem *best = NULL;
	for (u32 k = 0; k < lay[l].n; k++) {
		const Elem *e = &lay[l].e[k];
		if (!best || e->prio < best->prio) best = e; /* the text sits in front of its bars */
	}
	return best->keys[best->nkeys - 1].cy * MENU_SCALE + MENU_OY;
}
static float item_y(int i) { return layout_y(LAYOUT_ITEM_OFF + i); }

/* Load list over the title (3DS presentation): the logo and menu fade out while the list fades in over the island;
 * the title music and scene carry on. list_k 0 = title, 1 = list. */
#define LIST_FADE_SECONDS 0.3f
static bool listing;
static float list_k;
void menu_list(bool on) { listing = on; }
float menu_list_k(void) { return list_k; }

void menu_start(void)
{
	listing = false; list_k = 0.0f;
	t_title = t_on = 0.0f;
	sel = 0;
	in_sub = false;
#ifdef AUTOSTART_SUBMENU /* debug: open on the Survivor Mode submenu */
	in_sub = true; t_title = 99.0f;
#endif
	fade = 0;
	state = 0;
	in_options = false;
	t_bgm = 0.0f;
	sound_play(bgm, CH_BGM, false, BGM_VOL); /* B_TITLE plays once (its RSEQ has no loop) */
	amb_vol = AMB_QUIET;
	sound_play(amb, CH_AMB, true, amb_vol);
#ifdef AUTOSTART_OPTIONS /* debug only: open on the Options screen */
	t_title = 99.0f;
	in_options = true;
#endif
}

/* Options (3DS settings). Rows: camera sensitivity, invert camera, volume, subtitles, back. */
enum { OPT_SENS, OPT_INVERT, OPT_VOLUME, OPT_SUBS, OPT_BACK, OPT_COUNT };
#define OPT_Y0   34.0f
#define OPT_ROW  36.0f

static void options_change(int row, int dir)
{
	switch (row) {
	case OPT_SENS:   settings.cam_sens = settings.cam_sens + dir < 1 ? 1 : settings.cam_sens + dir > 10 ? 10 : settings.cam_sens + dir; break;
	case OPT_INVERT: settings.invert_x ^= 1; break;
	case OPT_VOLUME: settings.volume = (int)settings.volume + dir < 0 ? 0 : settings.volume + dir > 10 ? 10 : settings.volume + dir;
	                 settings_apply(); break;
	case OPT_SUBS:   settings.subtitles ^= 1; break;
	}
}

static void options_leave(void)
{
	ui_play(UI_CANCEL);
	settings_save();
	in_options = false;
	t_on = 0.0f;
}

static void options_update(u32 down)
{
	int prev = opt_sel;
	if (down & (KEY_DUP | KEY_CPAD_UP)) opt_sel = (opt_sel + OPT_COUNT - 1) % OPT_COUNT;
	if (down & (KEY_DDOWN | KEY_CPAD_DOWN)) opt_sel = (opt_sel + 1) % OPT_COUNT;
	if (down & (KEY_DLEFT | KEY_CPAD_LEFT | KEY_DRIGHT | KEY_CPAD_RIGHT)) ui_play(UI_SELECT);
	if (down & (KEY_DLEFT | KEY_CPAD_LEFT)) options_change(opt_sel, -1);
	if (down & (KEY_DRIGHT | KEY_CPAD_RIGHT)) options_change(opt_sel, +1);
	if (down & KEY_A) { if (opt_sel == OPT_BACK) options_leave(); else options_change(opt_sel, +1); }
	if (down & KEY_B) options_leave();
	if (down & KEY_TOUCH) {
		touchPosition tp;
		hidTouchRead(&tp);
		int row = (int)((tp.py - OPT_Y0) / OPT_ROW);
		if (tp.py >= OPT_Y0 && row >= 0 && row < OPT_COUNT) {
			opt_sel = row;
			if (row == OPT_BACK) options_leave();
			else { options_change(row, tp.px < 160 ? -1 : +1); ui_play(UI_SELECT); } /* left half lowers, right raises */
		}
	}
	if (opt_sel != prev && in_options) ui_play(UI_SELECT);
}

#define OPT_TEXT 0.7f /* game font scale (20 px glyphs) */
static void options_draw(void)
{
	static const char *labels[OPT_COUNT] = { "Camera Speed (C-Stick)", "Invert Camera", "Volume", "Subtitles", "Back" };
	char value[16];
	for (int i = 0; i < OPT_COUNT; i++) {
		float y = OPT_Y0 + i * OPT_ROW;
		bool on = i == opt_sel;
		ui_bar(12, y, 296, OPT_ROW - 6, on);
		switch (i) {
		case OPT_SENS:   snprintf(value, sizeof(value), "< %d >", settings.cam_sens); break;
		case OPT_INVERT: snprintf(value, sizeof(value), "%s", settings.invert_x ? "On" : "Off"); break;
		case OPT_VOLUME: snprintf(value, sizeof(value), "< %d >", settings.volume); break;
		case OPT_SUBS:   snprintf(value, sizeof(value), "%s", settings.subtitles ? "On" : "Off"); break;
		default: value[0] = 0;
		}
		u32 ink = on ? C2D_Color32(255, 255, 255, 255) : C2D_Color32(0x3a, 0x2c, 0x1e, 255); /* white on orange, brown on grey */
		font_draw(labels[i], 24, y + 6, 0.5f, OPT_TEXT, ink);
		if (value[0]) font_draw(value, 296 - font_width(value, OPT_TEXT), y + 6, 0.5f, OPT_TEXT, ink);
	}
	ui_panel(100, 3, 120, 26, 0.3f);
	font_draw("Options", 160 - font_width("Options", 0.8f) / 2, 7, 0.5f, 0.8f, C2D_Color32(255, 255, 255, 255));
}

/* Returns the chosen item once the fade-out finishes, -1 otherwise. Only Survivor Mode (0) is selectable
 * for now; Treasure Hunt / Mini-Games highlight but have no mode behind them yet. Options opens 3DS settings. */
/* Title theme level: BGM_VOL, easing to 0 over its last BGM_FADE seconds. */
static float bgm_level(void)
{
	float left = sound_seconds(bgm) - t_bgm;
	return left >= BGM_FADE ? BGM_VOL : left <= 0.0f ? 0.0f : BGM_VOL * left / BGM_FADE;
}

int menu_update(u32 down, float dt)
{
	list_k += (listing ? dt : -dt) / LIST_FADE_SECONDS;
	list_k = list_k < 0.0f ? 0.0f : list_k > 1.0f ? 1.0f : list_k;
	if (listing) down = 0; /* the list has the input */
	t_title += dt;
	t_on += dt;
	if (state == 1) {
		fade += FADE_STEP;
		if (fade >= 255) { fade = 255; state = 2; sound_stop(CH_BGM); sound_stop(CH_AMB); }
		else { /* music and ambience fade with the screen */
			sound_volume(CH_BGM, bgm_level() * (255 - fade) / 255.0f);
			sound_volume(CH_AMB, amb_vol * (255 - fade) / 255.0f);
		}
		return state == 2 ? chosen : -1;
	}
	t_bgm += dt;
	if (sound_active(CH_BGM)) sound_volume(CH_BGM, bgm_level());
	if ((!sound_active(CH_BGM) || bgm_level() < BGM_VOL) && amb_vol < AMB_FULL) { /* theme ending: bring the sea up */
		amb_vol = amb_vol + AMB_RISE > AMB_FULL ? AMB_FULL : amb_vol + AMB_RISE;
		sound_volume(CH_AMB, amb_vol);
	}
	if (t_title < title_length()) return -1; /* menu slides in once the logo has faded up */
	if (in_options) { options_update(down); return -1; }
	if (in_sub) { /* Survivor Mode submenu */
		t_sub += dt;
		int prev = sub_sel;
		if (down & (KEY_DUP | KEY_CPAD_UP)) sub_sel = (sub_sel + SUB_ITEMS - 1) % SUB_ITEMS;
		if (down & (KEY_DDOWN | KEY_CPAD_DOWN)) sub_sel = (sub_sel + 1) % SUB_ITEMS;
		bool ok = down & KEY_A;
		if (down & KEY_TOUCH) {
			touchPosition tp;
			hidTouchRead(&tp);
			float half = (layout_y(LAYOUT_SUB_OFF + 1) - layout_y(LAYOUT_SUB_OFF)) / 2.0f;
			for (int i = 0; i < SUB_ITEMS; i++)
				if (tp.py >= layout_y(LAYOUT_SUB_OFF + i) - half && tp.py < layout_y(LAYOUT_SUB_OFF + i) + half) { sub_sel = i; ok = true; }
		}
		if (sub_sel != prev) { t_on = 0.0f; ui_play(UI_SELECT); }
		if ((down & KEY_B) || (ok && sub_sel == SUB_BACK)) { in_sub = false; t_on = 0.0f; ui_play(UI_CANCEL); return -1; }
		if (ok && sub_sel == SUB_AIDAN) { chosen = 0; state = 1; ui_play(UI_OK); }
		if (ok && sub_sel == SUB_LUCY) ui_play(UI_NO); /* Lucy's story is not ported yet */
		if (ok && sub_sel == SUB_LOAD && !listing) { if (game_save_exists()) { listing = true; ui_play(UI_OK); return MENU_LOAD; } else ui_play(UI_NO); }
		return -1;
	}
	int prev = sel;
	if (down & (KEY_DUP | KEY_CPAD_UP)) sel = (sel + MENU_ITEMS - 1) % MENU_ITEMS;
	if (down & (KEY_DDOWN | KEY_CPAD_DOWN)) sel = (sel + 1) % MENU_ITEMS;
	bool confirm = down & KEY_A;
	if (down & KEY_TOUCH) {
		touchPosition tp;
		hidTouchRead(&tp);
		float half = (item_y(1) - item_y(0)) / 2.0f;
		for (int i = 0; i < MENU_ITEMS; i++)
			if (tp.py >= item_y(i) - half && tp.py < item_y(i) + half) { sel = i; confirm = true; }
	}
	if (sel != prev) { t_on = 0.0f; ui_play(UI_SELECT); }
	if (confirm && sel == 0) { in_sub = true; sub_sel = game_save_exists() ? SUB_LOAD : SUB_AIDAN; t_sub = 0.0f; t_on = 0.0f; ui_play(UI_OK); } /* opens the Survivor Mode submenu */
	if (confirm && (sel == 1 || sel == 2)) ui_play(UI_NO); /* modes not ported yet: locked-item sound */
	if (confirm && sel == 3) { in_options = true; opt_sel = 0; ui_play(UI_OK); }
	return -1;
}

void menu_draw(C3D_RenderTarget *top, C3D_RenderTarget *bottom)
{
	for (int i = 0; i < TM_COUNT; i++) skel_pose(tmodel[i], tanim[i], t_title, true);
	skel_tex_anim(tmodel[TM_BG], t_title);
	float eye[3], at[3];
	C3D_Mtx proj, view;
	Mtx_PerspTilt(&proj, C3D_AngleFromDegrees(TITLE_FOVY), C3D_AspectRatioTop, TITLE_NEAR, TITLE_FAR, false);
	if (skel_bone_pos(tmodel[TM_CAM], "cam6:4", eye) && skel_bone_pos(tmodel[TM_CAM], "cam6:4.Target", at))
		Mtx_LookAt(&view, FVec3_New(eye[0], eye[1], eye[2]), FVec3_New(at[0], at[1], at[2]), FVec3_New(0, 1, 0), false);
	else Mtx_Identity(&view);
	C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
	C3D_FrameDrawOn(top);
	render_begin3d(&proj);
	render_mesh(skel_mesh(tmodel[TM_BG]), &view);
	render_mesh(skel_mesh(tmodel[TM_PALM]), &view);

	C2D_Prepare();
	C2D_SceneBegin(top);
	lay_alpha = 1.0f - list_k;
	if (list_k < 1.0f) layout_draw(LAYOUT_TITLE, t_title, 400.0f / 640.0f, 240.0f / 480.0f, 0.0f, 0.0f);
	lay_alpha = 1.0f;
	if (fade) C2D_DrawRectSolid(0, 0, 0.9f, 400, 240, C2D_Color32(0, 0, 0, fade));

	C2D_TargetClear(bottom, C2D_Color32(0, 0, 0, 255));
	C2D_SceneBegin(bottom);
	ui_sand(320, 240);
	float tm = t_title - title_length();
	if (!audio_available()) { /* ndspInit failed: the DSP firmware dump is missing from the SD card */
		static const char *msg = "No sound: copy dspfirm.cdc to sdmc:/3ds/";
		C2D_DrawRectSolid(0, 222, 0.85f, 320, 18, C2D_Color32(0, 0, 0, 180));
		font_draw(msg, 160 - font_width(msg, 0.5f) / 2, 225, 0.9f, 0.5f, C2D_Color32(255, 220, 120, 255));
	}
	if (in_options) options_draw();
	else if (list_k > 0.5f) {} /* the list is up: just the sand */
	else if (in_sub)
		for (int i = 0; i < SUB_ITEMS; i++) {
			if (i == sub_sel) layout_draw(LAYOUT_SUB_ON + i, t_on, MENU_SCALE, MENU_SCALE, MENU_OX, MENU_OY);
			else layout_draw(LAYOUT_SUB_OFF + i, t_sub, MENU_SCALE, MENU_SCALE, MENU_OX, MENU_OY);
		}
	else if (tm >= 0.0f)
		for (int i = 0; i < MENU_ITEMS; i++) {
			if (i == sel) layout_draw(LAYOUT_ITEM_ON + i, t_on, MENU_SCALE, MENU_SCALE, MENU_OX, MENU_OY);
			else layout_draw(LAYOUT_ITEM_OFF + i, tm, MENU_SCALE, MENU_SCALE, MENU_OX, MENU_OY);
		}

	if (fade) C2D_DrawRectSolid(0, 0, 0.9f, 320, 240, C2D_Color32(0, 0, 0, fade));
}

/* The title's music and ambience off (a slot is loading straight from the Load list). */
void menu_quiet(void) { sound_stop(CH_BGM); sound_stop(CH_AMB); }
