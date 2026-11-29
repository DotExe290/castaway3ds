/* Buried-item digging on the touch screen (3DS take on CMiniGameSearch, user: Lost in Blue 2 style): the sand at a
 * dig spot covers the screen; rubbing with the stylus brushes it away, revealing the clams under it; tapping an
 * uncovered one puts it in the bag. Spots, contents and chances: romfs:/item/area00_dig.bin (tools/convert.py
 * dig_assets, main.dol 0x802d4d18 search records); art: MG_Search.bin sand layers, hole and bag; icons: p_icons.
 * shortcut: 3 items per dig, each spot dug once per game, the wear per frame, thrown-sand amount and reveal threshold are 3DS stand-ins (the
 * Wii's item count / regrow days are not traced). */
#include "common.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define DIG_MAX   8
#define DIG_REACH 18.0f
#define BR_HALF   24     /* the 48 x 48 dig stamp, romfs:/ui/dig_brush.bin */
#define THROW_N   24     /* clumps the lifted sand lands in, per frame */
#define TEX_W     512
#define TEX_H     256
#define ITEMS     3
#define ITEM_R    14.0f  /* icon half size on screen */
#define REVEAL    0.6f   /* share of the sand over an item brushed away before it can be taken */
#define BGM_CH    23     /* the music channel (BGM) */
#define BAG_X     250.0f /* drop an item past here (the bag art in the bottom-right corner) */
#define BAG_Y     170.0f

typedef struct { float x, y, z; u32 n; u32 kind[9]; u8 ch[9]; u8 pad[3]; } Spot;
static Spot spot[DIG_MAX];
static int nspot;
static bool dug[DIG_MAX];
static C2D_SpriteSheet art, icons;
static Mesh pile; /* the spot's model in the world (item Z_002, event 25001) */
static bool pile_ok;
static struct { bool on; int s, left, held; struct { int kind; float x, y; bool taken; } it[ITEMS]; } dg; /* held: item being dragged, -1 none */
static u8 *sand_rgba;          /* romfs:/ui/dig_sand.bin, 320 x 240 RGBA8 */
static u8 alpha[240][320];     /* sand left per pixel (255 = untouched) */
static C3D_Tex sand_tex;       /* the top sand, its alpha rubbed away */
static Tex3DS_SubTexture sand_sub = { 320, 240, 0.0f, 1.0f, 320.0f / TEX_W, 1.0f - 240.0f / TEX_H };
static Sound *bgm;
static u8 *brush;

/* 3DS textures are 8x8 Morton tiles, stored bottom row first */
static inline u32 *texel(int x, int y)
{
	int fy = TEX_H - 1 - y;
	u32 m = (x & 1) | ((fy & 1) << 1) | ((x & 2) << 1) | ((fy & 2) << 2) | ((x & 4) << 2) | ((fy & 4) << 3);
	return (u32 *)sand_tex.data + ((fy >> 3) * (TEX_W >> 3) + (x >> 3)) * 64 + m;
}
static inline void put(int x, int y)
{
	const u8 *c = sand_rgba + (y * 320 + x) * 4;
	*texel(x, y) = ((u32)c[0] << 24) | ((u32)c[1] << 16) | ((u32)c[2] << 8) | (u32)(c[3] * alpha[y][x] / 255);
}

bool dig_load(void)
{
	size_t n;
	u8 *d = read_file("romfs:/item/area00_dig.bin", &n);
	if (!d || n < 8 || memcmp(d, "CDIG", 4)) { free(d); return false; }
	u32 c;
	memcpy(&c, d + 4, 4);
	for (u32 i = 0; i < c && nspot < DIG_MAX && 8 + (i + 1) * sizeof(Spot) <= n; i++) memcpy(&spot[nspot++], d + 8 + i * sizeof(Spot), sizeof(Spot));
	free(d);
	pile_ok = mesh_load_static(&pile, "romfs:/item/dig.cmsh", "romfs:/item/dig");
	return true;
}

void dig_reset(void) { memset(dug, 0, sizeof(dug)); dg.on = false; }
size_t dig_state(void *out) { if (out) memcpy(out, dug, sizeof(dug)); return sizeof(dug); }
void dig_restore(const void *in) { memcpy(dug, in, sizeof(dug)); }
bool dig_active(void) { return dg.on; }

int dig_near(float px, float pz)
{
	for (int i = 0; i < nspot; i++) {
		float dx = spot[i].x - px, dz = spot[i].z - pz;
		if (!dug[i] && dx * dx + dz * dz < DIG_REACH * DIG_REACH) return i;
	}
	return -1;
}

static int pick_kind(const Spot *s)
{
	int r = rand() % 100, acc = 0;
	for (u32 i = 0; i < s->n; i++) { acc += s->ch[i]; if (r < acc) return (int)s->kind[i]; }
	return s->n ? (int)s->kind[s->n - 1] : -1;
}

bool dig_start(int i)
{
	if (i < 0 || i >= nspot) return false;
	size_t n;
	if (!art) art = C2D_SpriteSheetLoad("romfs:/ui/dig.t3x");
	if (!icons) icons = C2D_SpriteSheetLoad("romfs:/ui/p_icons.t3x");
	if (!sand_rgba) sand_rgba = read_file("romfs:/ui/dig_sand.bin", &n);
	if (!brush) brush = read_file("romfs:/ui/dig_brush.bin", &n);
	if (!art || !icons || !sand_rgba || !C3D_TexInit(&sand_tex, TEX_W, TEX_H, GPU_RGBA8)) return false;
	C3D_TexSetFilter(&sand_tex, GPU_LINEAR, GPU_LINEAR);
	memset(sand_tex.data, 0, sand_tex.size);
	memset(alpha, 255, sizeof(alpha));
	for (int y = 0; y < 240; y++) for (int x = 0; x < 320; x++) put(x, y);
	GSPGPU_FlushDataCache(sand_tex.data, sand_tex.size);
	dg.on = true; dg.s = i; dg.left = ITEMS; dg.held = -1;
	for (int k = 0; k < ITEMS; k++) { /* spread out, clear of the bag corner and each other */
		dg.it[k].kind = pick_kind(&spot[i]); dg.it[k].taken = false;
		dg.it[k].x = 40 + (k * 90) + rand() % 50; dg.it[k].y = 40 + rand() % 120;
	}
	if (!bgm) bgm = sound_load("romfs:/bgm/b_search.cpcm"); /* B_M01_SEARCH, the search minigame's music */
	if (bgm) sound_play(bgm, BGM_CH, true, 0.6f);
	return true;
}

static void dig_end(void)
{
	dg.on = false; dug[dg.s] = true;
	sound_stop(BGM_CH);
	if (bgm) { sound_free(bgm); bgm = NULL; }
	C3D_TexDelete(&sand_tex);
	free(sand_rgba); sand_rgba = NULL;
	C2D_SpriteSheetFree(art); art = NULL; /* GPU memory back for the pause menu art */
	C2D_SpriteSheetFree(icons); icons = NULL;
}

static float uncovered(float x, float y)
{
	int tot = 0, open = 0;
	for (int yy = (int)(y - ITEM_R); yy <= (int)(y + ITEM_R); yy += 2)
		for (int xx = (int)(x - ITEM_R); xx <= (int)(x + ITEM_R); xx += 2) {
			if (xx < 0 || yy < 0 || xx >= 320 || yy >= 240) continue;
			tot++; open += alpha[yy][xx] < 128;
		}
	return tot ? (float)open / tot : 0.0f;
}

/* One frame: returns DIG_EV_TAKEN when an item went in the bag, DIG_EV_FULL when the bag was full, DIG_EV_DONE at the
 * end (all taken, or B). */
int dig_update(u32 down, u32 held)
{
	if (!dg.on) return DIG_EV_NONE;
	if (down & KEY_B) { dig_end(); return DIG_EV_DONE; }
	touchPosition tp;
	hidTouchRead(&tp);
#ifdef AUTOSTART_DIG_RUB /* debug: the stylus sweeps the sand row by row, then taps each item */
	{
		static int f;
		f++;
		held |= KEY_TOUCH;
		if (f < 240) { tp.px = (u16)((f * 13) % 320); tp.py = (u16)(20 + (f / 25) * 22); }
		else { int k = ((f - 240) / 20) % ITEMS; tp.px = (u16)dg.it[k].x; tp.py = (u16)dg.it[k].y; if ((f - 240) % 20 == 0) down |= KEY_TOUCH; }
	}
#endif
	if (!(held & KEY_TOUCH)) { /* let go: over the bag it goes in, anywhere else it drops back on the sand */
		int k = dg.held;
		dg.held = -1;
		if (k >= 0 && dg.it[k].x > BAG_X && dg.it[k].y > BAG_Y) {
			if (!inv_add(dg.it[k].kind)) { dg.it[k].x = BAG_X - ITEM_R; return DIG_EV_FULL; }
			dg.it[k].taken = true;
			if (--dg.left == 0) { dig_end(); return DIG_EV_DONE_TAKEN; }
			return DIG_EV_TAKEN;
		}
		return DIG_EV_NONE;
	}
	if (dg.held >= 0) { dg.it[dg.held].x = tp.px; dg.it[dg.held].y = tp.py; return DIG_EV_NONE; } /* dragging it */
	if (down & KEY_TOUCH) /* touching an uncovered item picks it up */
		for (int k = 0; k < ITEMS; k++) {
			float dx = tp.px - dg.it[k].x, dy = tp.py - dg.it[k].y;
			if (dg.it[k].taken || dx * dx + dy * dy > ITEM_R * ITEM_R || uncovered(dg.it[k].x, dg.it[k].y) < REVEAL) continue;
			dg.held = k;
			return DIG_EV_NONE;
		}
	/* digging: the Wii's dig stamp (MG_Search image 0, ragged blobs) turned at random wears the sand under the stylus,
	 * and the sand it lifts is thrown out round the hole, so dug ground fills back in at the edges */
	bool changed = false;
	if (!brush) return DIG_EV_NONE;
	float ang = (rand() % 628) / 100.0f, ca = cosf(ang), sa = sinf(ang);
	int lifted = 0;
	for (int dy = -BR_HALF; dy < BR_HALF; dy++)
		for (int dx = -BR_HALF; dx < BR_HALF; dx++) {
			int bx = (int)(ca * dx + sa * dy) + BR_HALF, by = (int)(-sa * dx + ca * dy) + BR_HALF;
			if (bx < 0 || by < 0 || bx >= 2 * BR_HALF || by >= 2 * BR_HALF) continue;
			int m = brush[by * 2 * BR_HALF + bx], x = tp.px + dx, y = tp.py + dy;
			if (m < 16 || x < 0 || y < 0 || x >= 320 || y >= 240) continue;
			int take = alpha[y][x] * m / 255 / 4;
			if (!take) continue;
			alpha[y][x] -= take; lifted += take; put(x, y); changed = true;
		}
	for (int k = 0; k < THROW_N && lifted > 0; k++) { /* thrown sand lands in clumps just outside the stamp */
		float a2 = (rand() % 628) / 100.0f, r = BR_HALF + rand() % 10;
		int cx = tp.px + (int)(cosf(a2) * r), cy = tp.py + (int)(sinf(a2) * r), add = lifted / (THROW_N * 6) + 1;
		for (int y = cy - 2; y <= cy + 2; y++)
			for (int x = cx - 2; x <= cx + 2; x++) {
				if (x < 0 || y < 0 || x >= 320 || y >= 240 || alpha[y][x] == 255) continue;
				int na = alpha[y][x] + add;
				alpha[y][x] = (u8)(na > 255 ? 255 : na); put(x, y); changed = true;
			}
	}
	if (changed) GSPGPU_FlushDataCache(sand_tex.data, sand_tex.size);
	return DIG_EV_NONE;
}

static void tile(C2D_Image img, float depth)
{
	float w = img.subtex->width, h = img.subtex->height;
	for (float y = 0; y < 240; y += h) for (float x = 0; x < 320; x += w) C2D_DrawImageAt(img, x, y, depth, NULL, 1.0f, 1.0f);
}

void dig_draw(void)
{
	if (!dg.on) return;
	C2D_Image under = C2D_SpriteSheetGetImage(art, 1);
	tile(under, 0.1f);
	for (int k = 0; k < ITEMS; k++)
		if (!dg.it[k].taken && k != dg.held && dg.it[k].kind >= 0 && dg.it[k].kind < (int)C2D_SpriteSheetCount(icons)) {
			C2D_Image ic = C2D_SpriteSheetGetImage(icons, dg.it[k].kind);
			C2D_DrawImageAt(ic, dg.it[k].x - ITEM_R, dg.it[k].y - ITEM_R, 0.2f, NULL, 2 * ITEM_R / ic.subtex->width, 2 * ITEM_R / ic.subtex->height);
		}
	C2D_Image sand = { &sand_tex, &sand_sub }; /* the top sand, rubbed thin where the stylus went */
	C2D_DrawImageAt(sand, 0, 0, 0.3f, NULL, 1.0f, 1.0f);
	if (dg.held >= 0) { /* carried above the sand */
		C2D_Image ic = C2D_SpriteSheetGetImage(icons, dg.it[dg.held].kind);
		C2D_DrawImageAt(ic, dg.it[dg.held].x - ITEM_R * 1.2f, dg.it[dg.held].y - ITEM_R * 1.2f, 0.5f, NULL, 2.4f * ITEM_R / ic.subtex->width, 2.4f * ITEM_R / ic.subtex->height);
	}
	C2D_Image bag = C2D_SpriteSheetGetImage(art, 3);
	C2D_DrawImageAt(bag, 320 - bag.subtex->width * 0.5f, 240 - bag.subtex->height * 0.5f, 0.4f, NULL, 0.5f, 0.5f);
}

#ifdef AUTOSTART_DIG
void dig_debug_pos(float *x, float *z) { if (nspot) { *x = spot[0].x + 4.0f; *z = spot[0].z; } }
#endif

/* The undug spots' model on the ground (call in the 3D pass). */
void dig_draw_world(const C3D_Mtx *view)
{
	if (!pile_ok) return;
	for (int i = 0; i < nspot; i++) {
		if (dug[i]) continue;
		float y = spot[i].y;
		ground_height(spot[i].x, spot[i].z, spot[i].y + 20.0f, &y);
		C3D_Mtx model, mv;
		Mtx_Identity(&model);
		Mtx_Translate(&model, spot[i].x, y, spot[i].z, true);
		Mtx_Multiply(&mv, view, &model);
		render_mesh(&pile, &mv);
	}
}
