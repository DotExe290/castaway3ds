/* Pause menu on the top screen (CysPauseMenu / CysPauseItem / CysPauseMake): the Wii's own 2D layouts
 * (Game2D/ENG/Game2D.bin groups, tools/convert.py pause_assets) shown at half size, the 640x480 canvas centred.
 * MENU: Item / Make / Break / Save / Treasure / Return tabs (groups 9-14, ON art for the selected one).
 * ITEM: the 3 x 7 bag slots (group 30) with each item's icon (group 35 TPL 0, by kind) and stack count.
 * MAKE: the ten make categories (group 44); a category lists its recipes (0x802b5f08) in the list frame (group 46)
 *       with the selected recipe's ingredients beside it; MAKE (group 49) crafts it.
 * Every screen sits on the island map under its clouds (group 0 P_BG TPL 0 + group 3 P_CLOUD01/02, at their layout
 * keys); MENU adds Current Location + area name (group 8) and Day / time (group 7) and the status block (group 69).
 * SAVE: Save / Survival (groups 62-68): ten slots on a wheel (the selected one opened up with its day, time, stats
 * and location), "OK to save / overwrite data?" Yes / No, then the "Saving." window. Music B_MENU01 while open.
 * shortcut: the status block's offsets on MENU / in a slot are read off the reference video (the CysPause* code
 * placing them is not traced); the Saving window shows for SAVING_FRAMES before writing.
 * shortcut: Break / Treasure are not ported yet (they answer with the locked sound), the per-screen element
 * choice (which groups show together) and the cursor placement are read off the layouts, not from the Cys* code. */
#include "common.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char name[16]; s32 image; u16 frames, visible, group, keys; float x, y, px, py, sx, sy, a, rot, x0; } El;
typedef struct { C2D_SpriteSheet sheet; El *el; int n; } Lay;

#define OX 40.0f /* (400 - 640 / 2) / 2: canvas centred on the top screen */
enum { SCR_MAIN, SCR_ITEM, SCR_MAKE_CAT, SCR_MAKE_LIST, SCR_SAVE, SCR_SAVE_ASK, SCR_SAVING, SCR_FIRE, SCR_KEY, SCR_COOK_METHOD, SCR_COOK, SCR_RAFT };
#define SAVING_FRAMES 45
#define BGM_CH 23
#define WHITE C2D_Color32(255, 255, 255, 255)
enum { TAB_ITEM, TAB_MAKE, TAB_BREAK, TAB_SAVE, TAB_TREASURE, TAB_RETURN, TAB_COUNT };
#define MAKE_CATS 10 /* + Return */
#define LIST_ROWS 5
#define INK     C2D_Color32(0x4a, 0x30, 0x18, 255) /* page text */
#define INK_DIM C2D_Color32(0x4a, 0x30, 0x18, 110)  /* PI_IWAKU_USUALL frames in group 46 */

static Lay lmain, litem, lmake, lbg, lsave;
static bool sheets_for(int s);
static Sound *bgm;
static int sslot, ask_yes, saving_t, fire_req = -1; /* save list: selected slot 0..9, Yes highlighted, Saving window timer */
static struct { bool has; u32 ms; int day; float st[4]; } info[SAVE_SLOTS];
static char stext[15][64]; /* ui/save.txt */
static bool load_mode; static int load_slot;
static bool ask_del; /* the Yes / No window is asking to delete the slot (3DS: X on the list) */
static float fade_a = 1.0f; /* overall alpha (title Load list cross-fade) */
void pause_set_fade(float a) { fade_a = a; } /* the title screen's Load (same list, "Load" title, loads a slot) */
enum { ST_NODATA, ST_DAY, ST_SELECT, ST_SLOTFMT, ST_AIDAN, ST_ASK_SAVE, ST_ASK_OVER, ST_SAVING, ST_YES, ST_NO, ST_OK, ST_BACK, ST_CLOSE, ST_ASK_LOAD, ST_LOADING };
static C2D_SpriteSheet icons;
static Lay lhud; /* touch-screen HUD art (ui/p_hud: groups 8, 7, 9, 10, 12), always loaded: small */
static int scr, tab, slot, cat, row, top_row;
static float depth;
static const El *slot_el[32];
static int n_slots;
static const char *cat_icon[MAKE_CATS + 1] = { "PM_I_HARPOON", "PM_I_FISH", "DA_I_RUA", "PM_I_BOW", "PM_I_ARROW",
	"PM_I_TARAP", "PM_I_OTHER", "PM_I_TOY", "PM_I_DRUG", "PM_I_SOZAI", "PM_I_RETURN" };

/* Layout tables stay loaded; the sprite sheets (several MB of linear memory) are loaded only while the menu is open,
 * so cutscenes and the stage keep the memory they need. */
static bool lay_load(Lay *l, const char *base)
{
	char path[48];
	snprintf(path, sizeof(path), "romfs:/ui/%s.lay", base);
	size_t n;
	u8 *d = read_file(path, &n);
	if (!d || n < 8 || memcmp(d, "CLAY", 4)) { free(d); return false; }
	u32 c;
	memcpy(&c, d + 4, 4);
	if (8 + (size_t)c * sizeof(El) > n || !(l->el = malloc(c * sizeof(El)))) { free(d); return false; }
	memcpy(l->el, d + 8, c * sizeof(El));
	l->n = c;
	free(d);
	return true;
}

static C2D_SpriteSheet sheet_load(const char *base)
{
	char path[48];
	snprintf(path, sizeof(path), "romfs:/ui/%s.t3x", base);
	C2D_SpriteSheet s = C2D_SpriteSheetLoad(path);
	for (size_t i = 0; s && i < C2D_SpriteSheetCount(s); i++)
		C3D_TexSetFilter(C2D_SpriteSheetGetImage(s, i).tex, GPU_LINEAR, GPU_LINEAR);
	return s;
}

/* Per-screen sheets: free what the screen doesn't use first (lower peak), then load what it does. */
static bool sheets_for(int s)
{
	bool make = s == SCR_MAKE_CAT || s == SCR_MAKE_LIST || s == SCR_COOK_METHOD || s == SCR_COOK || s == SCR_RAFT;
	bool item = make || s == SCR_ITEM || s == SCR_FIRE || s == SCR_KEY;
	bool save = s == SCR_MAIN || (s >= SCR_SAVE && s < SCR_FIRE);
	struct { C2D_SpriteSheet *sh; bool want; const char *name; } t[] = {
		{ &lmain.sheet, s == SCR_MAIN, "p_main" }, { &litem.sheet, item, "p_item" },
		{ &lmake.sheet, make, "p_make" }, { &lsave.sheet, save, "p_save" } };
	for (unsigned i = 0; i < 4; i++) if (!t[i].want && *t[i].sh) { C2D_SpriteSheetFree(*t[i].sh); *t[i].sh = NULL; }
	for (unsigned i = 0; i < 4; i++) if (t[i].want && !*t[i].sh && !(*t[i].sh = sheet_load(t[i].name))) return false;
	return true;
}

static void sheets_free(void)
{
	C2D_SpriteSheet *all[] = { &lmain.sheet, &litem.sheet, &lmake.sheet, &lbg.sheet, &lsave.sheet, &icons };
	for (unsigned i = 0; i < sizeof(all) / sizeof(all[0]); i++) if (*all[i]) { C2D_SpriteSheetFree(*all[i]); *all[i] = NULL; }
}

/* nth element of a group (in file = draw order), optionally only names starting with prefix */
static const El *find(const Lay *l, int group, const char *prefix, int nth)
{
	for (int i = 0; i < l->n; i++)
		if (l->el[i].group == group && (!prefix || !strncmp(l->el[i].name, prefix, strlen(prefix))) && nth-- == 0)
			return &l->el[i];
	return NULL;
}

/* One image at canvas/2 position (x, y) with pivot (px, py) inside it, scale, rotation (degrees, about the pivot). */
static bool dim; /* FUN_80186604 greys out (colour 0x80) a Cooking Method that can't be used */
static void draw_img(C2D_SpriteSheet sh, int image, float x, float y, float px, float py, float sx, float sy,
                     float rot, float alpha)
{
	if (!sh || image < 0 || image >= (int)C2D_SpriteSheetCount(sh)) return;
	C2D_Image im = C2D_SpriteSheetGetImage(sh, image);
	C2D_ImageTint t;
	if (dim) C2D_PlainImageTint(&t, C2D_Color32f(0, 0, 0, alpha * fade_a), 0.5f); /* colour 0x80 0x80 0x80 */
	else C2D_AlphaImageTint(&t, alpha * fade_a);
	depth += 0.0005f;
	if (rot == 0.0f) { /* citro2d draws a mirrored image rightward of its corner: shift by the (negative) width */
		float l = OX + x - px * sx + (sx < 0 ? im.subtex->width * sx : 0), tp = y - py * sy + (sy < 0 ? im.subtex->height * sy : 0);
		C2D_DrawImageAt(im, l, tp, depth, &t, sx, sy);
		return;
	}
	float r = rot * (float)M_PI / 180.0f, c = cosf(r), s = sinf(r);
	float cx = (im.subtex->width / 2.0f - px) * sx, cy = (im.subtex->height / 2.0f - py) * sy;
	C2D_DrawImageAtRotated(im, OX + x + cx * c - cy * s, y + cx * s + cy * c, depth, r, &t, sx, sy);
}

static void draw_el(const Lay *l, const El *e, int frame, float alpha)
{
	if (e) draw_img(l->sheet, e->image + frame, e->x, e->y, e->px, e->py, e->sx, e->sy, e->rot, alpha * e->a / 255.0f);
}

static void draw_groups(const Lay *l, const int *groups, int ng)
{
	for (int i = 0; i < l->n; i++)
		for (int g = 0; g < ng; g++)
			if (l->el[i].group == groups[g] && l->el[i].visible) {
				const El *e = &l->el[i];
				if (e->keys > 60 && e->x0 != e->x) { /* a long track (the drifting clouds): one key per 60 Hz frame, looping */
					float t = (float)(osGetTime() * 60 / 1000 % e->keys) / (e->keys - 1);
					draw_img(l->sheet, e->image, e->x0 + (e->x - e->x0) * t, e->y, e->px, e->py, e->sx, e->sy, e->rot, e->a / 255.0f);
				} else draw_el(l, e, !strcmp(e->name, "P_T_MAP01") ? area_now() : 0, 1.0f); /* the area name: a frame per area index */
			}
}

/* text on the book page (dark ink, no shadow) */
static void text(const char *s, float x, float y, float scale, u32 color)
{
	depth += 0.0005f;
	color = (color & 0x00ffffff) | ((u32)((color >> 24) * fade_a) << 24);
	font_draw(s, OX + x, y, depth, scale * 1.2f, color); /* scales were set for the 3DS system font */
}

static void icon(int kind, float x, float y, float alpha, float scale) /* item icon (32 px at 1) centred on a point */
{
	if (kind >= 0 && kind < (int)C2D_SpriteSheetCount(icons)) draw_img(icons, kind, x, y, 16, 16, scale, scale, 0, alpha);
}

bool pause_load(void)
{
	if (!lay_load(&lmain, "p_main") || !lay_load(&litem, "p_item") || !lay_load(&lmake, "p_make") ||
	    !lay_load(&lbg, "p_bg") || !lay_load(&lsave, "p_save") || !lay_load(&lhud, "p_hud")) return false;
	if (!(lhud.sheet = sheet_load("p_hud"))) return false;
	FILE *f = fopen("romfs:/ui/save.txt", "r");
	if (f) {
		for (int i = 0; i < 15 && fgets(stext[i], sizeof(stext[i]), f); i++) {
			stext[i][strcspn(stext[i], "\r\n")] = 0;
			for (char *c = stext[i]; *c; c++) if (*c == '|') *c = '\n';
		}
		fclose(f);
	}
	/* bag slots in reading order (rows top to bottom, left to right) */
	for (int i = 0; i < litem.n && n_slots < 32; i++)
		if (litem.el[i].group == 30 && !strcmp(litem.el[i].name, "PI_IWAKU_NON")) slot_el[n_slots++] = &litem.el[i];
	for (int i = 1; i < n_slots; i++)
		for (int j = i; j > 0 && (slot_el[j]->y < slot_el[j - 1]->y - 1 ||
		                          (fabsf(slot_el[j]->y - slot_el[j - 1]->y) <= 1 && slot_el[j]->x < slot_el[j - 1]->x)); j--) {
			const El *t = slot_el[j]; slot_el[j] = slot_el[j - 1]; slot_el[j - 1] = t;
		}
	return true;
}

/* music: false for the title's Load list (the title music carries on, and the title already played its OK sound) */
static bool open_menu(bool music)
{
	/* only the art a screen uses is in memory (several MB each): background + icons always, the rest per screen */
	lbg.sheet = sheet_load("p_bg"); icons = sheet_load("p_icons");
	if (!lbg.sheet || !icons || !sheets_for(SCR_MAIN)) { sheets_free(); ui_sound(3); return false; }
	scr = SCR_MAIN; tab = TAB_ITEM;
	if (!music) return true;
	ui_sound(0);
	if (!bgm) bgm = sound_load("romfs:/bgm/b_menu01.cpcm"); /* B_MENU01, the menu music */
	if (bgm) sound_play(bgm, BGM_CH, true, 0.6f);
	return true;
}
bool pause_open(void) { return open_menu(true); }

static void slots_read(void)
{
	for (int i = 0; i < SAVE_SLOTS; i++) info[i].has = game_slot_info(i + 1, &info[i].ms, &info[i].day, info[i].st);
}
static void save_open(void) { slots_read(); sslot = game_save_slot() - 1; scr = SCR_SAVE; }
/* Kindling (CysPauseFire): the bag with "Kindling" (group 6 F_TITLE_FIRE) and Time Left (group 51); A burns an
 * item (Firewood 8 h, Twigs 4 h, FUN_8015525c) or, with the fire out, lights it with the Lighter or a Fire Starter. */
bool pause_open_fire(void)
{
	if (!pause_open()) return false;
	scr = SCR_FIRE; slot = 0; fire_req = -1;
	if (!sheets_for(SCR_FIRE)) { sheets_free(); sound_stop(BGM_CH); ui_sound(3); return false; }
	return true;
}
int pause_fire_request(void) { int r = fire_req; fire_req = -1; return r; }
/* The suitcase raft (building project 10; FUN_8017fdd4 / FUN_80179250): the project and what its next stage needs, in the
 * Make list's frame with the projects' own title (DA_TITLE_DAIKU). A builds when everything is in the bag.
 * (carp.c runs the job; the materials go when it ends, FUN_800a8650, also when it failed). */
static int raft_need[2][4][2], raft_stage;
static bool raft_req;
bool pause_raft_request(void) { bool r = raft_req; raft_req = false; return r; }
void raft_use_materials(int stage)
{
	for (int i = 0; i < 4; i++) for (int c = 0; c < raft_need[stage][i][0]; c++) inv_take(raft_need[stage][i][1]);
}
static char raft_name[32];
bool pause_open_raft(int stage)
{
	size_t n;
	u8 *d = read_file("romfs:/item/raft.bin", &n);
	if (!d || n < 4 + sizeof(raft_need)) { free(d); ui_sound(3); return false; }
	memcpy(raft_need, d + 4, sizeof(raft_need));
	free(d);
	FILE *f = fopen("romfs:/ui/raft.txt", "r");
	if (f) { if (fgets(raft_name, sizeof(raft_name), f)) raft_name[strcspn(raft_name, "\r\n")] = 0; fclose(f); }
	if (!pause_open()) return false;
	scr = SCR_RAFT; raft_stage = stage;
	if (!sheets_for(scr)) { sheets_free(); sound_stop(BGM_CH); ui_sound(3); return false; }
	return true;
}
static bool raft_ready(void)
{
	for (int i = 0; i < 4; i++) if (raft_need[raft_stage][i][0] > 0 && inv_total(raft_need[raft_stage][i][1]) < raft_need[raft_stage][i][0]) return false;
	return true;
}
/* Cooking (A at the kitchen rock). Cooking Method (group 55, CysPauseMakeCookMethod, FUN_80186604): Cutting Board
 * always, Grilling with fuel in the campfire (FUN_800ca66c >= 1 h); the two lower buttons are the kitchen's
 * upgrades (FUN_800ca98c level, frame 4 = not built yet). Then the bag with "Cooking" (CO_TITLE_COOKIN where the
 * bag's title sits), the Ingredients row (group 48, title frame 2) and Cook (group 49 frame 2): A puts a bag item on
 * the row when FUN_8017beb0 allows it, A on a row slot takes it back, Cook makes the dish (cook_dish).
 * shortcut: kitchen level 0 (upgrades not ported) and the lower buttons' Boil/Steam vs Fry/Deep-Fry variant
 * (+0x72) not traced; the usable-item highlight (PI_IWAKU_ON under the icon) and Up into the row are read off the
 * reference video (28:00); 3DS: A adds directly (the Wii's Use / Close popup is skipped). */
static int cook_m, cook_sel[5], cook_n, cook_row = -1, cook_req = -1, cook_kind[5], cook_req_n, cook_req_m;
static const int cook_method[4] = { 0, 1, 3, 4 }; /* buttons -> Cook00 / 01 / 04 / 05 (level 0: only the first two) */
static bool cook_slot_ok(int b) { return b == 0 || (b == 1 && camp_hours() >= 1); }
bool pause_open_cook(void)
{
	if (!pause_open()) return false;
	scr = SCR_COOK_METHOD; cook_n = 0; cook_row = -1; cook_req = -1;
	if (!sheets_for(scr)) { sheets_free(); sound_stop(BGM_CH); ui_sound(3); return false; }
	return true;
}
int pause_cook_request(int kinds[5], int *n, int *method)
{
	int r = cook_req; cook_req = -1;
	if (r >= 0) { memcpy(kinds, cook_kind, sizeof(cook_kind)); *n = cook_req_n; *method = cook_req_m; }
	return r;
}
static int cook_kinds(int *k) { for (int i = 0; i < cook_n; i++) k[i] = inv_kind(cook_sel[i]); return cook_n; }
static bool cook_usable(int s) /* bag slot s may go on the row: Wii rule, and no more than the stack holds */
{
	if (s >= inv_count()) return false;
	int k[5], n = cook_kinds(k), used = 0;
	for (int i = 0; i < n; i++) used += cook_sel[i] == s;
	return used < inv_amount(s) && cook_can_add(cook_method[cook_m], inv_kind(s), k, n);
}
/* straight to a page: its art loaded like a move there from MENU (it drew blank without, user) */
static bool open_at(int s, int t)
{
	if (!pause_open()) return false;
	scr = s; tab = t; slot = 0; cat = 0; row = top_row = 0;
	if (!sheets_for(scr)) { sheets_free(); sound_stop(BGM_CH); ui_sound(3); return false; }
	return true;
}
bool pause_open_items(void) { return open_at(SCR_ITEM, TAB_ITEM); }
bool pause_open_make(void) { return open_at(SCR_MAKE_CAT, TAB_MAKE); }
/* Title screen Load (Load / Survival, group 62 LO_TITLE_SURVIV): pick a slot with data, "OK to load data?", then
 * "Loading." and pause_update returns PAUSE_LOAD (slot from pause_load_slot). No menu music (the title's plays on). */
bool pause_open_load(void)
{
	if (!open_menu(false)) return false;
	fade_a = 0.0f;
	load_mode = true;
	save_open(); /* one click in all (user: it played 3-4 times) */
	if (!sheets_for(scr)) { load_mode = false; sheets_free(); ui_sound(3); return false; }
	return true;
}
int pause_load_slot(void) { return load_slot; }
bool pause_open_save(void) { if (!open_menu(true)) return false; tab = TAB_SAVE; save_open(); if (!sheets_for(scr)) { sheets_free(); ui_sound(3); return false; } return true; }
void pause_debug_screen(int s) { scr = s; tab = s ? TAB_MAKE : TAB_ITEM; cat = 3; row = top_row = 0; slot = 0; } /* AUTOSTART_PAUSE */

static int dir(u32 down, u32 neg, u32 pos) { return (down & pos) ? 1 : (down & neg) ? -1 : 0; }

static int input(u32 down)
{
	int dy = dir(down, KEY_UP, KEY_DOWN), dx = dir(down, KEY_LEFT, KEY_RIGHT);
	if ((down & KEY_START) && scr != SCR_SAVING) { ui_sound(1); return PAUSE_CLOSED; } /* hint bar: START Close */
	if (scr == SCR_MAIN) {
		if (dy) { tab = (tab + dy + TAB_COUNT) % TAB_COUNT; ui_sound(2); }
		if (down & KEY_B) { ui_sound(1); return PAUSE_CLOSED; }
		if (down & KEY_SELECT) return PAUSE_QUIT; /* 3DS stand-in for quitting from Save (not ported yet) */
		if (down & KEY_A) {
			if (tab == TAB_ITEM) { scr = SCR_ITEM; slot = 0; ui_sound(0); }
			else if (tab == TAB_MAKE) { scr = SCR_MAKE_CAT; cat = 0; ui_sound(0); }
			else if (tab == TAB_RETURN) { ui_sound(1); return PAUSE_CLOSED; }
			else if (tab == TAB_SAVE) { save_open(); ui_sound(0); }
			else if (tab == TAB_TREASURE) { scr = SCR_KEY; slot = 0; ui_sound(0); } /* Key Items */
			else ui_sound(3);
		}
	} else if (scr == SCR_SAVE) {
		if (dy) { sslot = (sslot + dy + SAVE_SLOTS) % SAVE_SLOTS; ui_sound(2); }
		if (down & KEY_B) { ui_sound(1); if (load_mode) { load_mode = false; return PAUSE_CLOSED; } scr = SCR_MAIN; }
		if (down & KEY_A) {
			if (load_mode && !info[sslot].has) ui_sound(3);
			else { scr = SCR_SAVE_ASK; ask_yes = 1; ask_del = false; ui_sound(0); }
		}
		if (down & KEY_X) { /* delete: confirm first, No selected so a stray A keeps the data */
			if (!info[sslot].has) ui_sound(3);
			else { scr = SCR_SAVE_ASK; ask_yes = 0; ask_del = true; ui_sound(0); }
		}
	} else if (scr == SCR_SAVE_ASK) {
		if (dx || dy) { ask_yes ^= 1; ui_sound(2); }
		if (down & KEY_B) { scr = SCR_SAVE; ui_sound(1); }
		if (down & KEY_A) {
			if (ask_yes && ask_del) {
				bool ok = game_delete(sslot + 1);
				ui_sound(ok ? 0 : 3);
				if (!ok) ui_say_text("Couldn't delete the data.");
				slots_read();
				scr = SCR_SAVE;
			}
			else if (ask_yes) { scr = SCR_SAVING; saving_t = 0; ui_sound(0); }
			else { scr = SCR_SAVE; ui_sound(1); }
		}
	} else if (scr == SCR_SAVING) {
		if (++saving_t == SAVING_FRAMES && load_mode) { load_mode = false; load_slot = sslot + 1; return PAUSE_LOAD; }
		if (saving_t == SAVING_FRAMES) {
			bool ok = game_save(sslot + 1);
			ui_sound(ok ? 0 : 3);
			if (!ok) ui_say_text("Couldn't save to the SD card.");
			slots_read();
			scr = SCR_SAVE;
		}
	} else if (scr == SCR_KEY) { /* Key Items: the Lighter (from the start) */
		if (down & KEY_B) { scr = SCR_MAIN; ui_sound(1); }
	} else if (scr == SCR_FIRE) {
		int s = slot + dx + dy * 7;
		if ((dx || dy) && s >= 0 && s < n_slots) { slot = s; ui_sound(2); }
		if (down & KEY_B) { ui_sound(1); return PAUSE_CLOSED; }
		if ((down & KEY_A) && slot < inv_count()) {
			int r = camp_kindle(inv_kind(slot));
			if (r == KINDLE_DRILL || r == KINDLE_BOW) { fire_req = r == KINDLE_BOW; ui_sound(0); return PAUSE_CLOSED; }
			ui_sound(r == KINDLE_FUEL || r == KINDLE_LIT ? 0 : 3);
			if (slot >= inv_count() && slot) slot--;
		}
	} else if (scr == SCR_RAFT) {
		if (down & KEY_B) { ui_sound(1); return PAUSE_CLOSED; }
		if (down & KEY_A) {
			if (raft_ready()) { raft_req = true; ui_sound(0); return PAUSE_CLOSED; }
			ui_sound(3);
		}
	} else if (scr == SCR_COOK_METHOD) { /* 2 x 2 buttons, then Return (PM_COM_RE) = 4 */
		int b = cook_m;
		if (dx && b < 4) b ^= 1;
		if (dy > 0) b = b < 2 ? b + 2 : 4;
		if (dy < 0) b = b == 4 ? 3 : b >= 2 ? b - 2 : b;
		if (b != cook_m) { cook_m = b; ui_sound(2); }
		if (down & KEY_B) { ui_sound(1); return PAUSE_CLOSED; }
		if (down & KEY_A) {
			if (cook_m == 4) { ui_sound(1); return PAUSE_CLOSED; }
			if (cook_slot_ok(cook_m)) { scr = SCR_COOK; slot = 0; cook_n = 0; cook_row = -1; ui_sound(0); }
			else ui_sound(3);
		}
	} else if (scr == SCR_COOK) {
		if (cook_row < 0) {
			int s = slot + dx + dy * 7;
			if (dy < 0 && slot < 7) { cook_row = slot < 5 ? slot : 5; ui_sound(2); } /* up into the row: 5 slots + Cook */
			else if ((dx || dy) && s >= 0 && s < n_slots) { slot = s; ui_sound(2); }
			if ((down & KEY_A) && cook_row < 0) {
				if (cook_usable(slot)) { cook_sel[cook_n++] = slot; ui_sound(0); } else ui_sound(3);
			}
		} else {
			if (dx && cook_row + dx >= 0 && cook_row + dx <= 5) { cook_row += dx; ui_sound(2); }
			if (dy > 0) { slot = cook_row < 5 ? cook_row : 6; cook_row = -1; ui_sound(2); }
			else if ((down & KEY_A) && cook_row == 5) {
				if (!cook_n) ui_sound(3);
				else { /* Cook */
					cook_req_n = cook_kinds(cook_kind); cook_req_m = cook_method[cook_m];
					cook_req = cook_dish(cook_req_m, cook_kind, cook_req_n);
					ui_sound(0); return PAUSE_CLOSED;
				}
			} else if ((down & KEY_A) && cook_row < cook_n) { /* take it back off the row */
				memmove(&cook_sel[cook_row], &cook_sel[cook_row + 1], (cook_n - cook_row - 1) * sizeof(int)); cook_n--; ui_sound(1);
			}
		}
		if (down & KEY_B) { scr = SCR_COOK_METHOD; ui_sound(1); }
	} else if (scr == SCR_ITEM) {
		int s = slot + dx + dy * 7;
		if ((dx || dy) && s >= 0 && s < n_slots) { slot = s; ui_sound(2); }
		if (down & KEY_B) { scr = SCR_MAIN; ui_sound(1); }
		if ((down & KEY_A) && slot < inv_count()) { /* eat / drink; Aidan says why not */
			int r = item_use(slot);
			if (r == 1) ui_sound(0);
			else ui_say(r == 2 ? MSG_EMPTY : MSG_CANT_EAT);
		}
	} else if (scr == SCR_MAKE_CAT) {
		int c = cat + dx + dy * 4;
		if ((dx || dy) && c >= 0 && c <= MAKE_CATS) { cat = c; ui_sound(2); }
		if (down & KEY_B) { scr = SCR_MAIN; ui_sound(1); }
		if (down & KEY_A) {
			if (cat == MAKE_CATS) { scr = SCR_MAIN; ui_sound(1); }
			else if (make_tab_count(cat)) { scr = SCR_MAKE_LIST; row = top_row = 0; ui_sound(0); }
			else ui_sound(3);
		}
	} else {
		int n = make_tab_count(cat);
		if (dy && row + dy >= 0 && row + dy < n) { row += dy; ui_sound(2); }
		if (row < top_row) top_row = row;
		if (row >= top_row + LIST_ROWS) top_row = row - LIST_ROWS + 1;
		if (down & KEY_B) { scr = SCR_MAKE_CAT; ui_sound(1); }
		if (down & KEY_A) ui_sound(recipe_make(make_tab_recipe(cat, row)) ? 0 : 3);
	}
	return PAUSE_OPEN;
}

int pause_update(u32 down)
{
	int prev = scr;
	int r = input(down);
	if (r == PAUSE_OPEN && scr != prev && !sheets_for(scr)) { scr = prev; sheets_for(prev); ui_sound(3); } /* no room: stay */
	/* 3DS touch screen while the menu is open (user): a shortcut button jumps to that page (Items, Make Tools, Save,
	 * the MENU page); a tap anywhere above them goes back to the game. Not on the title's Load list or while saving. */
	if (r == PAUSE_OPEN && (down & KEY_TOUCH) && !load_mode && scr != SCR_SAVING) {
		touchPosition tp;
		hidTouchRead(&tp);
		static const int to_scr[4] = { SCR_ITEM, SCR_MAKE_CAT, SCR_SAVE, SCR_MAIN }, to_tab[4] = { TAB_ITEM, TAB_MAKE, TAB_SAVE, TAB_ITEM };
		int b = hud_button_hit(tp.px, tp.py);
		if (b < 0) { ui_sound(1); r = PAUSE_CLOSED; }
		else if (scr != to_scr[b]) {
			int was = scr;
			if (b == 2) save_open(); else { scr = to_scr[b]; slot = 0; cat = 0; row = top_row = 0; }
			tab = to_tab[b];
			if (sheets_for(scr)) ui_sound(0);
			else { scr = was; sheets_for(was); ui_sound(3); } /* no room: stay */
		}
	}
	if (r != PAUSE_OPEN) {
		fade_a = 1.0f;
		sheets_free();
		sound_stop(BGM_CH);
		if (bgm) { sound_free(bgm); bgm = NULL; }
	}
	return r;
}

static void draw_main(void)
{
	static const int g[] = { 6 };
	draw_groups(&lmain, g, 1);
	for (int t = 0; t < TAB_COUNT; t++) {
		int gi = 9 + t;
		const El *ic = find(&lmain, gi, NULL, 0), *tx = find(&lmain, gi, NULL, 1);
		const El *ion = find(&lmain, gi, NULL, 2), *ton = find(&lmain, gi, NULL, 3);
		if (!ic || !tx) continue;
		if (t == tab && ion && ton) { /* selected: the ON art in place of the OFF art */
			C2D_Image a = C2D_SpriteSheetGetImage(lmain.sheet, ion->image), b = C2D_SpriteSheetGetImage(lmain.sheet, ton->image);
			draw_img(lmain.sheet, ion->image, ic->x, ic->y, a.subtex->width / 2.0f, a.subtex->height / 2.0f, 1, 1, 0, 1);
			draw_img(lmain.sheet, ton->image, tx->x, tx->y, b.subtex->width, b.subtex->height / 2.0f, 1, 1, 0, 1);
		} else { draw_el(&lmain, ic, 0, 1); draw_el(&lmain, tx, 0, 1); }
	}
}

static void draw_item(void)
{
	static const int g[] = { 30 };
	for (int i = 0; i < litem.n; i++) /* group 29 frame; the title is the bag's or, Kindling, F_TITLE_FIRE */
		if (litem.el[i].group == 29 && litem.el[i].visible && !((scr == SCR_FIRE || scr == SCR_COOK) && !strcmp(litem.el[i].name, "PI_TITLE_ITEM")))
			draw_el(&litem, &litem.el[i], 0, 1.0f);
	if (scr == SCR_COOK) draw_el(&litem, find(&litem, 29, "CO_TITLE_COOKIN", 0), 0, 1.0f);
	if (scr == SCR_FIRE) {
		draw_el(&litem, find(&litem, 29, "F_TITLE_FIRE", 0), 0, 1.0f); /* placed where the bag's title sits (group 29) */
		for (int i = 0; i < litem.n; i++) /* Time Left box: frame, firewood, flame, label, slash, h */
			if (litem.el[i].group == 51 && litem.el[i].visible && strcmp(litem.el[i].name, "PI_NUMBER0")) draw_el(&litem, &litem.el[i], 0, 1.0f);
		const El *d[4];
		int n = 0, h = camp_hours(), v[4] = { h / 10, h % 10, 4, 8 };
		for (int k = 0; k < 4 && (d[n] = find(&litem, 51, "PI_NUMBER0", k)); k++) n++;
		for (int i = 1; i < n; i++) for (int j = i; j > 0 && d[j]->x < d[j - 1]->x; j--) { const El *t = d[j]; d[j] = d[j - 1]; d[j - 1] = t; }
		for (int k = 0; k < n; k++) draw_el(&litem, d[k], v[k], 1.0f); /* hh / 48, left to right */
	}
	draw_groups(&litem, g, 1);
	const El *num = find(&litem, 35, "PI_NUMBER0", 0), *on = find(&litem, 32, NULL, 0), *cur = find(&litem, 33, NULL, 0);
	for (int i = 0; i < n_slots && i < inv_capacity(); i++) {
		const El *s = slot_el[i];
		if (on && (scr == SCR_COOK ? cook_usable(i) : i == slot)) draw_img(litem.sheet, on->image, s->x, s->y, on->px, on->py, 1, 1, 0, 1);
		if (i >= inv_count()) continue;
		icon(inv_kind(i), s->x, s->y, 1.0f, 1.0f);
		int n = inv_amount(i);
		if (n > 1 && num) /* stack count, PI_NUMBER digits at the slot's lower right */
			for (int k = 0, v = n; v && k < 2; k++, v /= 10)
				draw_img(litem.sheet, num->image + v % 10, s->x + 12 - k * 6, s->y + 10, 6, 6, 1, 1, 0, 1);
	}
	if (slot < n_slots && cur && !(scr == SCR_COOK && cook_row >= 0)) draw_img(litem.sheet, cur->image, slot_el[slot]->x + 10, slot_el[slot]->y + 10, cur->px, cur->py, 1, 1, 0, 1);
	if (slot < inv_count()) text(item_name(inv_kind(slot)), 30, 210, 0.5f, INK); /* below the bag frame (bottom edge ~y 204) */
}

/* Key Items (PT_TITLE_TREASU title in the bag's frame): the Lighter.
 * shortcut: the key-item list is the Lighter only (the only key item before the camp); the Wii's key-item store is
 * not traced. */
#define KIND_LIGHTER 341
static void draw_key(void)
{
	for (int i = 0; i < litem.n; i++)
		if (litem.el[i].group == 29 && litem.el[i].visible && strcmp(litem.el[i].name, "PI_TITLE_ITEM")) draw_el(&litem, &litem.el[i], 0, 1.0f);
	draw_el(&litem, find(&litem, 29, "PT_TITLE_TREASU", 0), 0, 1.0f);
	static const int g[] = { 30 };
	draw_groups(&litem, g, 1);
	const El *on = find(&litem, 32, NULL, 0), *cur = find(&litem, 33, NULL, 0);
	if (n_slots) {
		const El *s = slot_el[0];
		if (on) draw_img(litem.sheet, on->image, s->x, s->y, on->px, on->py, 1, 1, 0, 1);
		icon(KIND_LIGHTER, s->x, s->y, 1.0f, 1.0f);
		if (cur) draw_img(litem.sheet, cur->image, s->x + 10, s->y + 10, cur->px, cur->py, 1, 1, 0, 1);
	}
	text(item_name(KIND_LIGHTER), 30, 210, 0.5f, INK);
}

static void draw_raft(void)
{
	static const int g[] = { 46 };
	for (int i = 0; i < lmake.n; i++)
		if (lmake.el[i].group == 42 && lmake.el[i].visible && strcmp(lmake.el[i].name, "PM_TITLE_MAKE")) draw_el(&lmake, &lmake.el[i], 0, 1.0f);
	draw_el(&lmake, find(&lmake, 42, "DA_TITLE_DAIKU", 0), 0, 1.0f);
	draw_groups(&lmake, g, 1);
	u32 white = C2D_Color32(255, 255, 255, 255), grey = C2D_Color32(255, 255, 255, 110);
	bool ok = raft_ready();
	const El *f = find(&lmake, 46, "PI_IWAKU_USUALL", 0);
	if (f) text(raft_name, f->x + 12, f->y - 7, 0.4f, ok ? white : grey);
	text("Materials", 172, 60, 0.42f, C2D_Color32(0xf4, 0xe4, 0xbc, 255));
	for (int i = 0; i < 4; i++) {
		int c = raft_need[raft_stage][i][0], k = raft_need[raft_stage][i][1];
		if (c <= 0) continue;
		bool have = inv_total(k) >= c;
		char b[48];
		snprintf(b, sizeof(b), "%s  %d / %d", item_name(k), inv_total(k), c);
		icon(k, 180, 82 + i * 15, have ? 1.0f : 0.4f, 0.5f);
		text(b, 192, 76 + i * 15, 0.38f, have ? white : grey);
	}
	const El *mk = find(&lmake, 49, NULL, 0), *mon = find(&lmake, 49, NULL, 1);
	if (mk) draw_img(lmake.sheet, (ok && mon) ? mon->image : mk->image, mk->x, mk->y, mk->px, mk->py, 1, 1, 0, 1);
}

static void draw_cook(void) /* the Ingredients row + Cook over the bag */
{
	draw_item();
	const El *cur = find(&litem, 33, NULL, 0);
	for (int i = 0; i < lmake.n; i++) {
		const El *e = &lmake.el[i];
		if (e->group != 48 || !e->visible || !strcmp(e->name, "PI_IWAKU_NON")) continue; /* slots: below, five */
		draw_el(&lmake, e, !strcmp(e->name, "PM_TITLE_GOSEI") ? 2 : 0, 1.0f); /* frame 2 = Ingredients */
	}
	for (int i = 0; i < 5; i++) {
		const El *s = find(&lmake, 48, "PI_IWAKU_NON", i);
		if (!s) break;
		draw_el(&lmake, s, 0, 1.0f);
		if (i < cook_n) icon(inv_kind(cook_sel[i]), s->x, s->y, 1.0f, 1.0f);
		if (cook_row == i && cur) draw_img(litem.sheet, cur->image, s->x + 10, s->y + 10, cur->px, cur->py, 1, 1, 0, 1);
	}
	const El *off = find(&lmake, 49, "PM_MAKE_OFF", 0), *on = find(&lmake, 49, "PM_MAKE_ON", 0);
	if (off && on && cook_row == 5) draw_img(lmake.sheet, on->image + 2, off->x, off->y, off->px, off->py, off->sx, off->sy, 0, 1);
	else draw_el(&lmake, off, 2, 1.0f); /* frame 2 = Cook */
	if (cook_row == 5 && cur && off) draw_img(litem.sheet, cur->image, off->x + 16, off->y + 10, cur->px, cur->py, 1, 1, 0, 1);
}

static void draw_cook_method(void)
{
	static const char *ic[4] = { "CO_I_SABA", "CO_I_YAKU", "CO_I_YUDE", "CO_I_MUSU" }, *tx[4] = { "CO_IT_SABA", "CO_IT_YAKU", "CO_IT_YUDE", "CO_IT_MUSU" };
	for (int i = 0; i < lmake.n; i++) { /* frames, subtitle, text bars; the buttons below */
		const El *e = &lmake.el[i];
		if (e->group == 55 && e->visible && strncmp(e->name, "CO_I", 4) && strcmp(e->name, "PM_COM_RE")) draw_el(&lmake, e, 0, 1.0f);
	}
	for (int b = 0; b < 4; b++) {
		int f = b >= 2 ? 4 : b == cook_m; /* FUN_801f2dec frames: 1 = selected, 4 = kitchen upgrade not built */
		dim = b < 2 && !cook_slot_ok(b);
		draw_el(&lmake, find(&lmake, 55, ic[b], 0), f, 1.0f);
		draw_el(&lmake, find(&lmake, 55, tx[b], 0), f, 1.0f);
		dim = false;
	}
	const El *re = find(&lmake, 55, "PM_COM_RE", 0), *cur = find(&litem, 33, NULL, 0);
	draw_el(&lmake, re, cook_m == 4, 1.0f);
	const El *at = cook_m == 4 ? re : find(&lmake, 55, ic[cook_m], 0);
	if (at && cur) draw_img(litem.sheet, cur->image, at->x + 16, at->y + 16, cur->px, cur->py, 1.5f, 1.5f, 0, 1);
}

static void draw_make_cat(void)
{
	static const int g[] = { 42, 43 };
	draw_groups(&lmake, g, 2);
	for (int c = 0; c <= MAKE_CATS; c++) {
		const El *ic = find(&lmake, 44, cat_icon[c], 0);
		if (!ic) continue;
		char tname[16];
		snprintf(tname, sizeof(tname), "%.4sT%s", cat_icon[c], cat_icon[c] + 4); /* PM_I_BOW -> PM_IT_BOW */
		bool sel = c == cat, empty = c < MAKE_CATS && !make_tab_count(c);
		draw_el(&lmake, ic, 0, empty ? 0.45f : 1.0f);
		draw_el(&lmake, find(&lmake, 44, tname, 0), 0, empty ? 0.45f : 1.0f);
		if (sel) {
			const El *cur = find(&litem, 33, NULL, 0);
			if (cur) draw_img(litem.sheet, cur->image, ic->x + 16, ic->y + 16, cur->px, cur->py, 1.5f, 1.5f, 0, 1);
		}
	}
}

static void draw_make_list(void)
{
	static const int g[] = { 42, 46 };
	draw_groups(&lmake, g, 2);
	int n = make_tab_count(cat);
	u32 white = C2D_Color32(255, 255, 255, 255), grey = C2D_Color32(255, 255, 255, 110); /* on the dark list panel */
	for (int i = 0; i < LIST_ROWS && top_row + i < n; i++) {
		const El *f = find(&lmake, 46, "PI_IWAKU_USUALL", i);
		if (!f) break;
		int r = make_tab_recipe(cat, top_row + i);
		bool ok = recipe_possible(r);
		icon(recipe_result(r), f->x, f->y, ok ? 1.0f : 0.5f, f->sx); /* the row frame is drawn at half size */
		text(item_name(recipe_result(r)), f->x + 12, f->y - 7, 0.4f, ok ? white : grey);
		if (top_row + i == row) {
			const El *cur = find(&litem, 33, NULL, 0);
			if (cur) draw_img(litem.sheet, cur->image, f->x + 6, f->y + 3, cur->px, cur->py, 0.75f, 0.75f, 0, 1);
		}
	}
	if (row < n) { /* ingredients of the selected recipe in the right half of the frame */
		int ing[5], k = recipe_ingredients(make_tab_recipe(cat, row), ing);
		text("Materials", 172, 60, 0.42f, C2D_Color32(0xf4, 0xe4, 0xbc, 255));
		for (int i = 0; i < k; i++) {
			int need = 0;
			for (int j = 0; j < k; j++) need += ing[j] == ing[i];
			bool have = inv_total(ing[i]) >= need;
			icon(ing[i], 180, 82 + i * 15, have ? 1.0f : 0.4f, 0.5f);
			text(item_name(ing[i]), 192, 76 + i * 15, 0.38f, have ? white : grey);
		}
		const El *mk = find(&lmake, 49, NULL, 0), *mon = find(&lmake, 49, NULL, 1);
		bool ok = recipe_possible(make_tab_recipe(cat, row));
		if (mk) draw_img(lmake.sheet, (ok && mon) ? mon->image : mk->image, mk->x, mk->y, mk->px, mk->py, 1, 1, 0, 1);
	}
}

static void draw_el_at(const Lay *l, const El *e, int frame, float dx, float dy)
{
	if (e) draw_img(l->sheet, e->image + frame, e->x + dx, e->y + dy, e->px, e->py, e->sx, e->sy, e->rot, e->a / 255.0f);
}

/* up to 3 digit elements named prefix (x < xmax, sorted left to right) show v, leading zeros hidden */
static void digits(const Lay *l, int group, const char *prefix, int v, float dx, float dy, float xmin, float xmax)
{
	const El *d[3];
	int n = 0;
	for (int k = 0; n < 3; k++) {
		const El *e = find(l, group, prefix, k);
		if (!e) break;
		if (e->frames == 10 && e->x >= xmin && e->x < xmax) d[n++] = e;
	}
	for (int i = 1; i < n; i++) for (int j = i; j > 0 && d[j]->x < d[j - 1]->x; j--) { const El *t = d[j]; d[j] = d[j - 1]; d[j - 1] = t; }
	v = v < 0 ? 0 : v > 999 ? 999 : v;
	static const int div[3] = { 100, 10, 1 };
	for (int i = 0; i < n; i++) {
		int dv = div[i + 3 - n];
		if (v >= dv || i == n - 1) draw_el_at(l, d[i], v / dv % 10, dx, dy);
	}
}

/* Status block (group 69, Aidan's half: x < 150): faces, Life bar, Water / Food / Stamina with their percentages */
static void draw_status(float dx, float dy, const float st[4])
{
	static const char *const once[] = { "COM_P_FRAME01", "COM_P_FRAME02", "COM_P_FRAME03", "COM_P_FACE_S", "COM_P_FACE_M",
		"COM_P_HP01", "COM_P_DRINK01", "COM_P_EAT01", "COM_P_VITALITY0", "COM_N_DRINK_P", "COM_N_EAT_P", "COM_N_HP_P" };
	for (unsigned i = 0; i < sizeof(once) / sizeof(once[0]); i++) draw_el_at(&lsave, find(&lsave, 69, once[i], 0), 0, dx, dy);
	for (int k = 0; k < 8; k++) { /* the stamina % sign: the 1-frame COM_N_VITALITY_ */
		const El *e = find(&lsave, 69, "COM_N_VITALITY_", k);
		if (!e) break;
		if (e->frames == 1 && e->x < 150) { draw_el_at(&lsave, e, 0, dx, dy); break; }
	}
	const El *hp = find(&lsave, 69, "COM_P_HP02", 0);
	float f = st[STAT_STRENGTH] / 100.0f;
	if (hp && f > 0) draw_img(lsave.sheet, hp->image, hp->x - hp->px + dx, hp->y + dy, 0, hp->py, f, 1, 0, 1); /* fill from the left */
	digits(&lsave, 69, "COM_N_HP_0", (int)st[STAT_STRENGTH], dx, dy, 0, 150);
	digits(&lsave, 69, "COM_N_DRINK_0", (int)st[STAT_HYDRATION], dx, dy, 0, 150);
	digits(&lsave, 69, "COM_N_EAT_0", (int)st[STAT_FULLNESS], dx, dy, 0, 150);
	digits(&lsave, 69, "COM_N_VITALITY_", (int)st[STAT_STAMINA], dx, dy, 0, 150);
}

static void draw_bg(void)
{
	static const int g[] = { 0, 3, 4, 5 };
	draw_groups(&lbg, g, 4);
}

/* Button-hint bar (group 2 P_T_WAKU): the 3DS buttons for OK / Back / Close as text */
static void draw_hints(void)
{
	draw_el(&lbg, find(&lbg, 2, "P_T_WAKU", 0), 0, 1);
	char b[160]; /* all as text: the A icon alone among lettered buttons looked off (user) */
	snprintf(b, sizeof(b), scr == SCR_SAVE ? "A %s   X Delete   B %s   START %s" : "A %s   B %s   START %s", stext[ST_OK], stext[ST_BACK], stext[ST_CLOSE]);
	text(b, 300 - font_width(b, 0.42f * 1.2f), 207, 0.42f, WHITE);
}

/* MENU's info: Current Location + area name (frame 0 Aidan's Island), Day and the clock, the status block */
static void draw_info(void)
{
	static const int g[] = { 8 };
	draw_groups(&lbg, g, 1);
	draw_el(&lbg, find(&lbg, 7, "P_DATE", 0), 0, 1);
	draw_el(&lbg, find(&lbg, 7, "P_COLON", 0), 0, 1);
	digits(&lbg, 7, "P_TIME_0", survival_day(), 0, 0, 0, 70); /* day digits: canvas x 99..131 */
	u32 m = survival_time_ms() / 60000;
	int hh = m / 60 % 24, mm = m % 60;
	digits(&lbg, 7, "P_TIME_0", hh, 0, 0, 70, 90);            /* hours: 156, 172 */
	const El *t[2];
	int n = 0;
	for (int k = 0; n < 2; k++) {
		const El *e = find(&lbg, 7, "P_TIME_0", k);
		if (!e) break;
		if (e->x >= 95) t[n++] = e;                           /* minutes: 196, 212 (two digits, zero kept) */
	}
	if (n == 2) {
		if (t[0]->x > t[1]->x) { const El *x = t[0]; t[0] = t[1]; t[1] = x; }
		draw_el(&lbg, t[0], mm / 10, 1);
		draw_el(&lbg, t[1], mm % 10, 1);
	}
	float st[4];
	for (int i = 0; i < 4; i++) st[i] = survival_stat(i);
	draw_status(7.5f, -74.5f, st);
}

/* Touch-screen HUD, from the pause menu's own art (ui/p_hud): group 8 (Current Location + area name) with its canvas
 * (0, 96) at (lx, ly), group 7 (Day and the clock, canvas row at x 19, y 185) at (dx, dy). */
void pause_hud_info(float lx, float ly, float dx, float dy)
{
	static const int g[] = { 8 };
	depth = 0.6f;
	C2D_ViewReset();
	C2D_ViewTranslate(lx - OX, ly - 96.0f);
	draw_groups(&lhud, g, 1);
	C2D_ViewReset();
	{ /* rounded backing so the digits read on the sand: dark by day, a lighter wash at night (user).
	   * shortcut: alphas by eye, a 3DS presentation; night = how far the sand tint has darkened */
		C2D_ImageTint st;
		float night = ui_sand_tint_get(&st) ? 1.0f - (float)(st.corners[0].color & 0xff) / 255.0f : 0.0f;
		night = night < 0.0f ? 0.0f : night > 1.0f ? 1.0f : night / 0.75f;
		u32 c = night > 0.5f ? C2D_Color32(255, 255, 255, (u8)(50 * (night - 0.5f) * 2)) : C2D_Color32(0x1c, 0x14, 0x0c, (u8)(120 * (1.0f - night * 2)));
		const float w = 102.0f, h = 19.0f, x = dx - 4.0f, y = dy - 2.0f;
		/* one pill from non-overlapping pieces: overlapping see-through shapes doubled up at the ends (user) */
		const float r = h / 2, cy = y + r, xl = x + r, xr = x + w - r;
		C2D_DrawRectSolid(xl, y, 0.59f, xr - xl, h, c);
		for (int k = 0; k < 12; k++) { /* half-disc fans, 12 slices each */
			float a0 = (float)M_PI * (0.5f + k / 12.0f), a1 = (float)M_PI * (0.5f + (k + 1) / 12.0f);
			C2D_DrawTriangle(xl, cy, c, xl + r * cosf(a0), cy - r * sinf(a0), c, xl + r * cosf(a1), cy - r * sinf(a1), c, 0.59f);
			C2D_DrawTriangle(xr, cy, c, xr - r * cosf(a0), cy - r * sinf(a0), c, xr - r * cosf(a1), cy - r * sinf(a1), c, 0.59f);
		}
	}
	C2D_ViewTranslate(dx - OX - 19.0f, dy - 185.0f - 2.0f); /* 2 px up: centred in the backing (user) */
	draw_el(&lhud, find(&lhud, 7, "P_DATE", 0), 0, 1);
	draw_el(&lhud, find(&lhud, 7, "P_COLON", 0), 0, 1);
	digits(&lhud, 7, "P_TIME_0", survival_day(), 0, 0, 0, 70);
	u32 m = survival_time_ms() / 60000;
	int hh = m / 60 % 24, mm = m % 60;
	digits(&lhud, 7, "P_TIME_0", hh, 0, 0, 70, 90);
	const El *t[2];
	int n = 0;
	for (int k = 0; n < 2; k++) {
		const El *e = find(&lhud, 7, "P_TIME_0", k);
		if (!e) break;
		if (e->x >= 95) t[n++] = e;
	}
	if (n == 2) {
		if (t[0]->x > t[1]->x) { const El *x = t[0]; t[0] = t[1]; t[1] = x; }
		draw_el(&lhud, t[0], mm / 10, 1);
		draw_el(&lhud, t[1], mm % 10, 1);
	}
	C2D_ViewReset();
}

/* Button art from the pause tabs' OFF art (groups 9 Item / 10 Make / 12 Save; Menu = group 14 Back's icon over "Menu"
 * in the game font, tinted to the tab names' blue: the Wii has no Menu tab), icon over name, scaled to sit inside a
 * 44 px button (tools/hud_preview.py ICON_S / NAME_S); pressed = darker. */
#define HUD_ICON_S 0.8f
#define HUD_NAME_S 0.8f
void pause_hud_tab(int t, float cx, float y, bool pressed)
{
	static const int grp[4] = { 9, 10, 12, 14 };
	const El *ic = find(&lhud, grp[t], NULL, 0), *tx = find(&lhud, grp[t], NULL, 1);
	if (!ic || !tx || !lhud.sheet) return;
	C2D_ImageTint dim;
	C2D_PlainImageTint(&dim, C2D_Color32(0, 0, 0, 255), 0.25f);
	C2D_Image a = C2D_SpriteSheetGetImage(lhud.sheet, ic->image);
	float ah = a.subtex->height * HUD_ICON_S;
	C2D_DrawImageAt(a, cx - a.subtex->width * HUD_ICON_S / 2, y + 5, 0.62f, pressed ? &dim : NULL, HUD_ICON_S, HUD_ICON_S);
	if (t == 3) {
		const float fs = 0.55f;
		u32 c = pressed ? C2D_Color32(68, 150, 172, 255) : C2D_Color32(90, 200, 230, 255);
		font_draw("Menu", cx - font_width("Menu", fs) / 2, y + 6 + ah, 0.62f, fs, c);
		return;
	}
	C2D_Image b = C2D_SpriteSheetGetImage(lhud.sheet, tx->image);
	float bs = 66.0f / b.subtex->width < HUD_NAME_S ? 66.0f / b.subtex->width : HUD_NAME_S;
	C2D_DrawImageAt(b, cx - b.subtex->width * bs / 2, y + 6 + ah, 0.62f, pressed ? &dim : NULL, bs, bs);
}

static void slot_line(int i, float y, bool open)
{
	char b[32];
	snprintf(b, sizeof(b), "%02d", i + 1);
	text(b, 60, y, 0.5f, WHITE);
	if (!info[i].has) { text(stext[ST_NODATA], 84, y, 0.5f, WHITE); return; }
	text(stext[ST_AIDAN], 84, y, 0.5f, WHITE);
	if (!open) return;
	u32 m = info[i].ms / 60000;
	snprintf(b, sizeof(b), "%d:%02d", (int)(m / 60 % 24), (int)(m % 60));
	text(b, 146, y, 0.5f, WHITE);
	snprintf(b, sizeof(b), stext[ST_DAY], info[i].day);
	text(b, 196, y, 0.5f, WHITE);
}

static void draw_save(void)
{
	static const int g[] = { 67, 68, 66, 64, 63 };
	draw_groups(&lsave, g, 5);
	for (int i = 0; i < lsave.n; i++) /* group 62: the Save / Survival title, or Load / Survival in its place */
		if (lsave.el[i].group == 62 && lsave.el[i].visible && !(load_mode && !strcmp(lsave.el[i].name, "SE_TITLE_SURVIV")))
			draw_el(&lsave, &lsave.el[i], 0, 1.0f);
	if (load_mode) {
		const El *se = find(&lsave, 62, "SE_TITLE_SURVIV", 0), *lo = find(&lsave, 62, "LO_TITLE_SURVIV", 0);
		if (se && lo) draw_img(lsave.sheet, lo->image, se->x, se->y, se->px, se->py, 1, 1, 0, 1);
	}
	draw_el(&lsave, find(&lsave, 65, NULL, 0), 0, 1);
	int up = (sslot + SAVE_SLOTS - 1) % SAVE_SLOTS, dn = (sslot + 1) % SAVE_SLOTS;
	slot_line(up, 55, false);
	slot_line(sslot, 84, true);
	slot_line(dn, 166, false);
	if (info[sslot].has) {
		draw_status(27, 3, info[sslot].st);
		const El *map = find(&lbg, 8, "P_T_MAP01", 0); /* area name, right-aligned on the panel's lower bar */
		if (map) draw_img(lbg.sheet, map->image, 224.5f, 144, map->px * 2, map->py, 1, 1, 0, 1);
	}
	float w = font_width(stext[ST_SELECT], 0.5f * 1.2f);
	text(stext[ST_SELECT], 137 - w / 2, 187, 0.5f, WHITE);
	if (scr == SCR_SAVE_ASK || scr == SCR_SAVING) {
		depth += 0.01f;
		ui_window_box(80, 70, 240, 100, depth);
		depth += 0.01f;
		if (scr == SCR_SAVING) text(stext[load_mode ? ST_LOADING : ST_SAVING], 60, 84, 0.45f, WHITE);
		else {
			const char *q = ask_del ? "OK to delete data?" /* 3DS addition, worded as the game's own questions */
			              : stext[load_mode ? ST_ASK_LOAD : info[sslot].has ? ST_ASK_OVER : ST_ASK_SAVE];
			text(q, 160 - font_width(q, 0.5f * 1.2f) / 2, 92, 0.5f, WHITE);
			u32 on = C2D_Color32(0xff, 0xd8, 0x40, 255);
			text(stext[ST_YES], 110, 128, 0.5f, ask_yes ? on : WHITE);
			text(stext[ST_NO], 180, 128, 0.5f, ask_yes ? WHITE : on);
		}
	}
}

void pause_draw(void)
{
	depth = 0.5f;
	if (!load_mode) draw_bg(); /* on the title the island scene shows behind the Load list */
	if (scr == SCR_MAIN) { draw_info(); draw_main(); }
	else if (scr >= SCR_SAVE && scr < SCR_FIRE) draw_save();
	else if (scr == SCR_ITEM || scr == SCR_FIRE) draw_item();
	else if (scr == SCR_KEY) draw_key();
	else if (scr == SCR_COOK) draw_cook();
	else if (scr == SCR_RAFT) draw_raft();
	else if (scr == SCR_COOK_METHOD) draw_cook_method();
	else if (scr == SCR_MAKE_CAT) draw_make_cat();
	else draw_make_list();
	if (scr != SCR_SAVE_ASK && scr != SCR_SAVING) draw_hints();
}
