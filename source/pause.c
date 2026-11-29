/* Pause menu on the top screen (CysPauseMenu / CysPauseItem / CysPauseMake): the Wii's own 2D layouts
 * (Game2D/ENG/Game2D.bin groups, tools/convert.py pause_assets) shown at half size, the 640x480 canvas centred.
 * MENU: Item / Make / Break / Save / Treasure / Return tabs (groups 9-14, ON art for the selected one).
 * ITEM: the 3 x 7 bag slots (group 30) with each item's icon (group 35 TPL 0, by kind) and stack count.
 * MAKE: the ten make categories (group 44); a category lists its recipes (0x802b5f08) in the list frame (group 46)
 *       with the selected recipe's ingredients beside it; MAKE (group 49) crafts it.
 * shortcut: Break / Save / Treasure are not ported yet (they answer with the locked sound), the per-screen element
 * choice (which groups show together) and the cursor placement are read off the layouts, not from the Cys* code. */
#include "common.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char name[16]; s32 image; u16 frames, visible, group, pad; float x, y, px, py, sx, sy, a, rot; } El;
typedef struct { C2D_SpriteSheet sheet; El *el; int n; } Lay;

#define OX 40.0f /* (400 - 640 / 2) / 2: canvas centred on the top screen */
enum { SCR_MAIN, SCR_ITEM, SCR_MAKE_CAT, SCR_MAKE_LIST };
enum { TAB_ITEM, TAB_MAKE, TAB_BREAK, TAB_SAVE, TAB_TREASURE, TAB_RETURN, TAB_COUNT };
#define MAKE_CATS 10 /* + Return */
#define LIST_ROWS 5
#define INK     C2D_Color32(0x4a, 0x30, 0x18, 255) /* page text */
#define INK_DIM C2D_Color32(0x4a, 0x30, 0x18, 110)  /* PI_IWAKU_USUALL frames in group 46 */

static Lay lmain, litem, lmake;
static C2D_SpriteSheet bg, icons;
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

static void sheets_free(void)
{
	C2D_SpriteSheet *all[] = { &lmain.sheet, &litem.sheet, &lmake.sheet, &bg, &icons };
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
static void draw_img(C2D_SpriteSheet sh, int image, float x, float y, float px, float py, float sx, float sy,
                     float rot, float alpha)
{
	if (image < 0 || image >= (int)C2D_SpriteSheetCount(sh)) return;
	C2D_Image im = C2D_SpriteSheetGetImage(sh, image);
	C2D_ImageTint t;
	C2D_AlphaImageTint(&t, alpha);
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
			if (l->el[i].group == groups[g] && l->el[i].visible) draw_el(l, &l->el[i], 0, 1.0f);
}

/* text on the book page (dark ink, no shadow) */
static void text(const char *s, float x, float y, float scale, u32 color)
{
	depth += 0.0005f;
	font_draw(s, OX + x, y, depth, scale * 1.2f, color); /* scales were set for the 3DS system font */
}

static void icon(int kind, float x, float y, float alpha, float scale) /* item icon (32 px at 1) centred on a point */
{
	if (kind >= 0 && kind < (int)C2D_SpriteSheetCount(icons)) draw_img(icons, kind, x, y, 16, 16, scale, scale, 0, alpha);
}

bool pause_load(void)
{
	if (!lay_load(&lmain, "p_main") || !lay_load(&litem, "p_item") || !lay_load(&lmake, "p_make")) return false;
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

bool pause_open(void)
{
	lmain.sheet = sheet_load("p_main"); litem.sheet = sheet_load("p_item"); lmake.sheet = sheet_load("p_make");
	bg = sheet_load("p_bg"); icons = sheet_load("p_icons");
	if (!lmain.sheet || !litem.sheet || !lmake.sheet || !bg || !icons) { sheets_free(); ui_sound(3); return false; }
	scr = SCR_MAIN; tab = TAB_ITEM; ui_sound(0);
	return true;
}
bool pause_open_items(void) { if (!pause_open()) return false; scr = SCR_ITEM; slot = 0; return true; }
bool pause_open_make(void) { if (!pause_open()) return false; scr = SCR_MAKE_CAT; cat = 0; return true; }
bool pause_open_save(void) { if (!pause_open()) return false; tab = TAB_SAVE; return true; }
void pause_debug_screen(int s) { scr = s; tab = s ? TAB_MAKE : TAB_ITEM; cat = 3; row = top_row = 0; slot = 0; } /* AUTOSTART_PAUSE */

static int dir(u32 down, u32 neg, u32 pos) { return (down & pos) ? 1 : (down & neg) ? -1 : 0; }

static int input(u32 down)
{
	int dy = dir(down, KEY_UP, KEY_DOWN), dx = dir(down, KEY_LEFT, KEY_RIGHT);
	if (scr == SCR_MAIN) {
		if (dy) { tab = (tab + dy + TAB_COUNT) % TAB_COUNT; ui_sound(2); }
		if (down & KEY_B) { ui_sound(1); return PAUSE_CLOSED; }
		if (down & KEY_SELECT) return PAUSE_QUIT; /* 3DS stand-in for quitting from Save (not ported yet) */
		if (down & KEY_A) {
			if (tab == TAB_ITEM) { scr = SCR_ITEM; slot = 0; ui_sound(0); }
			else if (tab == TAB_MAKE) { scr = SCR_MAKE_CAT; cat = 0; ui_sound(0); }
			else if (tab == TAB_RETURN) { ui_sound(1); return PAUSE_CLOSED; }
			else if (tab == TAB_SAVE) { /* 3DS: one save slot on the SD card; a short note says how it went */
				bool ok = game_save();
				ui_sound(ok ? 0 : 3);
				ui_say_text(ok ? "Game saved." : "Couldn't save to the SD card.");
			}
			else ui_sound(3);
		}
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
	int r = input(down);
	if (r == PAUSE_OPEN && (down & KEY_TOUCH)) { /* 3DS: tapping the Menu button again goes back to the game */
		touchPosition tp;
		hidTouchRead(&tp);
		if (hud_menu_hit(tp.px, tp.py)) { ui_sound(1); r = PAUSE_CLOSED; }
	}
	if (r != PAUSE_OPEN) sheets_free();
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
	static const int g[] = { 29, 30 };
	draw_groups(&litem, g, 2);
	const El *num = find(&litem, 35, "PI_NUMBER0", 0), *on = find(&litem, 32, NULL, 0), *cur = find(&litem, 33, NULL, 0);
	for (int i = 0; i < n_slots && i < inv_capacity(); i++) {
		const El *s = slot_el[i];
		if (i == slot && on) draw_img(litem.sheet, on->image, s->x, s->y, on->px, on->py, 1, 1, 0, 1);
		if (i >= inv_count()) continue;
		icon(inv_kind(i), s->x, s->y, 1.0f, 1.0f);
		int n = inv_amount(i);
		if (n > 1 && num) /* stack count, PI_NUMBER digits at the slot's lower right */
			for (int k = 0, v = n; v && k < 2; k++, v /= 10)
				draw_img(litem.sheet, num->image + v % 10, s->x + 12 - k * 6, s->y + 10, 6, 6, 1, 1, 0, 1);
	}
	if (slot < n_slots && cur) draw_img(litem.sheet, cur->image, slot_el[slot]->x + 10, slot_el[slot]->y + 10, cur->px, cur->py, 1, 1, 0, 1);
	if (slot < inv_count()) text(item_name(inv_kind(slot)), 30, 210, 0.5f, INK); /* below the bag frame (bottom edge ~y 204) */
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

void pause_draw(void)
{
	depth = 0.5f;
	C2D_Image b = C2D_SpriteSheetGetImage(bg, 0);
	C2D_DrawImageAt(b, (400.0f - b.subtex->width) / 2.0f, 0, depth, NULL, 1.0f, 1.0f);
	if (scr == SCR_MAIN) draw_main();
	else if (scr == SCR_ITEM) draw_item();
	else if (scr == SCR_MAKE_CAT) draw_make_cat();
	else draw_make_list();
}
