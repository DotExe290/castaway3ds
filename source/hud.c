/* Touch-screen gameplay UI: the Wii status display (Game2D group 69, FUN_80055d5c) and the CysMiniMap
 * (Cond2D group 4, FUN_80057ef0 / FUN_80058a48) re-laid out for the 3DS bottom screen over the beach sand. */
#include "common.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* hud.lay element order (CAE element order of the first character's set) */
enum {
	E_HP_EMPTY, E_HP_FILL, E_DRINK_OFF, E_DRINK_ON, E_EAT_OFF, E_EAT_ON, E_VIT_OFF, E_VIT_ON,
	E_RING, E_RING_SMALL, E_VINE, E_DRINK_N, E_DRINK_P = E_DRINK_N + 3, E_EAT_N, E_EAT_P = E_EAT_N + 3,
	E_VIT_N, E_VIT_P = E_VIT_N + 3, E_HP_N, E_HP_P = E_HP_N + 3, E_FACE_M, E_FACE_S, E_COUNT
};
typedef struct { u32 image; float cx, cy, hw, hh; } HudElem;

/* Gauge maths from FUN_80055d5c (constants r2-0x77ac .. r2-0x779c) */
#define BAR_SCALE   0.94f   /* HP fill width = v * 0.94 + 22 (of the 128-px bar image) */
#define BAR_BASE    22.0f
#define ICON_SCALE  0.32f   /* icon fill height = v * 0.32 + 8 (of 48 px), filled from the bottom */
#define ICON_BASE   8.0f
#define ICON_SIZE   48.0f
/* 3DS placement: the 640x480-canvas layout at 1:1 with its top-left corner at (8, 6) */
#define HUD_OX      (8.0f - 42.0f)
#define HUD_OY      (6.0f - 189.0f)

/* Minimap, FUN_80057ef0: window = 0.25 of the 512-px area map (r2-0x7778), origin from the per-area table
 * 0x802eea40 (map_origin) minus 64 px (r2-0x7770), world / 2600 per UV (r2-0x776c); markers sit at
 * (world - centre) / 5 map pixels (r2-0x7764), rotated by 180 - yaw degrees (r2-0x7758, r2-0x7754). */
#define MAP_PX      512.0f
#define MAP_WINDOW  0.25f
#define MAP_HALF    64.0f
#define MAP_WORLD   2600.0f
#define MARKER_DIV  5.0f
/* 3DS square window top-right, as the Wii's square CysMiniMap (user): the 128-map-px window is shown scaled
 * into the MM_MASK square, so markers scale by MM_MASK / 128 too; a slim brown border and a drop shadow around it */
#define MM_CX 254.0f
#define MM_CY 62.0f
#define MM_MASK 112.0f
#define MM_BORDER 3.0f
#define MM_SHADOW 2.0f
#define MM_SCALE (MM_MASK / (MAP_WINDOW * MAP_PX))

static C2D_SpriteSheet hud, map, icons, badge, ctx, bark;
/* 3DS touch-screen layout (after the user's sketch): status display at 80% top-left with room below for the second
 * character's, the round map top-right with a brown rim and drop shadow, and a Menu button bottom-left: the pause
 * menu's own "Menu" title bar (romfs:/ui/btn_menu.t3x), which opens the pause menu. */
#define STATUS_SCALE 0.8f
static HudElem el[E_COUNT];
static void names_load(void);

static float map_ox, map_oz;
/* The current area's map: romfs:/ui/minimapNN.t3x and its origin in 0x802eea40 */
void hud_area(void)
{
	char p[40];
	snprintf(p, sizeof(p), "romfs:/ui/minimap%02d.t3x", area_now());
	if (map) C2D_SpriteSheetFree(map);
	map = C2D_SpriteSheetLoad(p);
	map_ox = area_now() == 4 ? 275.0f : 82.0f;
	map_oz = area_now() == 4 ? 278.0f : 284.0f;
}

bool hud_load(void)
{
	hud = C2D_SpriteSheetLoad("romfs:/ui/hud.t3x");
	icons = C2D_SpriteSheetLoad("romfs:/ui/mmicons.t3x");
	badge = C2D_SpriteSheetLoad("romfs:/ui/badge.t3x");
	ctx = C2D_SpriteSheetLoad("romfs:/ui/ctx.t3x");
	size_t n;
	u8 *d = read_file("romfs:/ui/hud.lay", &n);
	hud_area();
	bool ok = hud && map && icons && badge && ctx && d && n >= 8 && !memcmp(d, "CHUD", 4);
	if (ok) {
		u32 cnt;
		memcpy(&cnt, d + 4, 4);
		ok = cnt >= E_COUNT && n >= 8 + cnt * sizeof(HudElem);
		if (ok) memcpy(el, d + 8, E_COUNT * sizeof(HudElem));
	}
	free(d);
	names_load();
	if (ok) {
		C2D_SpriteSheet sheets[] = { hud, map, icons };
		for (int s = 0; s < 3; s++)
			for (size_t i = 0; i < C2D_SpriteSheetCount(sheets[s]); i++)
				C3D_TexSetFilter(C2D_SpriteSheetGetImage(sheets[s], i).tex, GPU_LINEAR, GPU_LINEAR);
	}
	return ok;
}

/* Draw a sub-rectangle (u0..u1, v0..v1 in image space, v down) of an image at screen x, y, size w x h. */
static void draw_sub(C2D_Image img, float u0, float v0, float u1, float v1, float x, float y, float w, float h, float z)
{
	const Tex3DS_SubTexture *b = img.subtex;
	Tex3DS_SubTexture st = *b;
	st.left = b->left + (b->right - b->left) * u0;
	st.right = b->left + (b->right - b->left) * u1;
	st.top = b->top + (b->bottom - b->top) * v0;
	st.bottom = b->top + (b->bottom - b->top) * v1;
	st.width = (u16)(b->width * (u1 - u0) + 0.5f);
	st.height = (u16)(b->height * (v1 - v0) + 0.5f);
	C2D_Image sub = { img.tex, &st };
	if (st.width && st.height) C2D_DrawImageAt(sub, x, y, z, NULL, w / st.width, h / st.height);
}

static void draw_el(int i, float z)
{
	const HudElem *e = &el[i];
	C2D_Image img = C2D_SpriteSheetGetImage(hud, e->image);
	C2D_DrawImageAt(img, e->cx - e->hw + HUD_OX, e->cy - e->hh + HUD_OY, z, NULL,
	                2.0f * e->hw / img.subtex->width, 2.0f * e->hh / img.subtex->height);
}

/* Three digit elements + percent sign: hundreds only when non-zero, tens only above 9 (FUN_80055d5c). */
static void draw_number(int first, int value, float z)
{
	int digit[3] = { value / 100 % 10, value / 10 % 10, value % 10 };
	bool show[3] = { digit[0] != 0, value > 9, true };
	for (int k = 0; k < 3; k++) {
		if (!show[k]) continue;
		const HudElem *e = &el[first + k];
		C2D_Image img = C2D_SpriteSheetGetImage(hud, e->image + digit[k]);
		C2D_DrawImageAt(img, e->cx - e->hw + HUD_OX, e->cy - e->hh + HUD_OY, z, NULL,
		                2.0f * e->hw / img.subtex->width, 2.0f * e->hh / img.subtex->height);
	}
	draw_el(first + 3, z);
}

/* Gauge icon: empty art, then the full art cropped to its bottom (v * 0.32 + 8) pixels. */
static void draw_icon(int off, int on, float v, float z)
{
	draw_el(off, z);
	const HudElem *e = &el[on];
	float h = v * ICON_SCALE + ICON_BASE;
	if (h > ICON_SIZE) h = ICON_SIZE;
	float sy = 2.0f * e->hh / ICON_SIZE;
	draw_sub(C2D_SpriteSheetGetImage(hud, e->image), 0.0f, 1.0f - h / ICON_SIZE, 1.0f, 1.0f,
	         e->cx - e->hw + HUD_OX, e->cy + e->hh - h * sy + HUD_OY, 2.0f * e->hw, h * sy, z + 0.001f);
}

/* Displayed value: fractions round up (FUN_80055d5c) */
static int shown(float v) { int i = (int)v; return (float)i != v && v > 0.0f ? i + 1 : i; }

/* One character's status block (FUN_80055d5c art at the first set's places), stats in STAT_* order.
 * face = frame of COM_P_FACE_M (0 Aidan, 1 Lucy: Game2D group 69 tex 19 frames); the small ring is the pet (Hobo). */
static void draw_status(const float st[4], int face)
{
	/* back to front by CAE priority (larger = further back): frames, faces, bar, icons, digits */
	draw_el(E_RING, 0.50f);
	draw_el(E_VINE, 0.50f);
	draw_el(E_RING_SMALL, 0.50f);
	draw_el(E_FACE_S, 0.51f);
	const HudElem *fm = &el[E_FACE_M];
	C2D_Image fi = C2D_SpriteSheetGetImage(hud, fm->image + face);
	C2D_DrawImageAt(fi, fm->cx - fm->hw + HUD_OX, fm->cy - fm->hh + HUD_OY, 0.51f, NULL, 2.0f * fm->hw / fi.subtex->width, 2.0f * fm->hh / fi.subtex->height);
	int hp = shown(st[STAT_STRENGTH]);
	draw_el(E_HP_EMPTY, 0.52f);
	const HudElem *f = &el[E_HP_FILL];
	float w = hp * BAR_SCALE + BAR_BASE, sx = 2.0f * f->hw / 128.0f;
	draw_sub(C2D_SpriteSheetGetImage(hud, f->image), 0.0f, 0.0f, w / 128.0f, 1.0f,
	         f->cx - f->hw + HUD_OX, f->cy - f->hh + HUD_OY, w * sx, 2.0f * f->hh, 0.53f);
	draw_icon(E_VIT_OFF, E_VIT_ON, shown(st[STAT_STAMINA]), 0.54f);
	draw_icon(E_EAT_OFF, E_EAT_ON, shown(st[STAT_FULLNESS]), 0.54f);
	draw_icon(E_DRINK_OFF, E_DRINK_ON, shown(st[STAT_HYDRATION]), 0.54f);
	draw_number(E_DRINK_N, shown(st[STAT_HYDRATION]), 0.56f);
	draw_number(E_EAT_N, shown(st[STAT_FULLNESS]), 0.56f);
	draw_number(E_VIT_N, shown(st[STAT_STAMINA]), 0.56f);
	draw_number(E_HP_N, hp, 0.56f);
}

static void draw_minimap(float px, float pz, float yaw)
{
	/* window origin and clamping with the player-marker offset, FUN_80057ef0 */
	float u0 = (map_ox - MAP_HALF) / MAP_PX + px / MAP_WORLD;
	float v0 = (map_oz - MAP_HALF) / MAP_PX + pz / MAP_WORLD;
	float ox = 0.0f, oy = 0.0f;
	if (u0 < 0.0f) { ox = MAP_PX * u0; u0 = 0.0f; }
	if (v0 < 0.0f) { oy = MAP_PX * v0; v0 = 0.0f; }
	if (u0 + MAP_WINDOW > 1.0f) { ox = MAP_PX * (u0 + MAP_WINDOW - 1.0f); u0 = 1.0f - MAP_WINDOW; }
	if (v0 + MAP_WINDOW > 1.0f) { oy = MAP_PX * (v0 + MAP_WINDOW - 1.0f); v0 = 1.0f - MAP_WINDOW; }
	float x = MM_CX - MM_MASK / 2, y = MM_CY - MM_MASK / 2, b = MM_BORDER;
	for (int i = 0; i < 3; i++) { /* soft shadow: stacked faint rects, each a pixel wider (user: soften, keep small) */
		float g = MM_SHADOW - 1.0f + i;
		C2D_DrawRectSolid(x - b + MM_SHADOW - g, y - b + MM_SHADOW - g, 0.38f, MM_MASK + 2 * (b + g), MM_MASK + 2 * (b + g), C2D_Color32(0, 0, 0, 26));
	}
	C2D_DrawRectSolid(x - b, y - b, 0.39f, MM_MASK + 2 * b, MM_MASK + 2 * b, C2D_Color32(0x4a, 0x3c, 0x26, 255));
	draw_sub(C2D_SpriteSheetGetImage(map, 0), u0, v0, u0 + MAP_WINDOW, v0 + MAP_WINDOW, x, y, MM_MASK, MM_MASK, 0.40f);
	/* player marker: arrow at the centre (plus the edge offset), pointing where Aidan faces */
	C2D_Image mk = C2D_SpriteSheetGetImage(icons, 0);
	C2D_DrawImageAtRotated(mk, MM_CX + ox * MM_SCALE, MM_CY + oy * MM_SCALE, 0.45f, (float)M_PI - yaw, NULL, 1.0f, 1.0f);
}

/* 3DS touch-screen grid (user-approved layout): Aidan's block top-left, the partner's slot under it (Lucy's block once
 * she has joined, else empty), the minimap top-right, Current Location + Day / time on one row, and four shortcut
 * buttons (Items, Make, Save from the pause tabs' own art, and Menu) along the bottom edge. Wii art throughout. */
#define SLOT_H    76.0f  /* one status block at STATUS_SCALE: canvas y 181..278 */
#define INFO_Y    155.0f /* location plate / Day row */
#define BTN_Y     192.0f
#define BTN_W     74.0f
#define BTN_H     44.0f
#define BTN_X(i)  (6.0f + (i) * (BTN_W + 4.0f))

void hud_draw(float px, float pz, float yaw, const float *lucy)
{
	ui_sand(320, 240);
	float st[4];
	for (int i = 0; i < 4; i++) st[i] = survival_stat(i);
	C2D_ViewReset();
	C2D_ViewScale(STATUS_SCALE, STATUS_SCALE);
	draw_status(st, 0);
	if (lucy) { /* duo layout: the same block, Lucy's face and stats, in the slot under Aidan's */
		C2D_ViewReset();
		C2D_ViewTranslate(0, SLOT_H);
		C2D_ViewScale(STATUS_SCALE, STATUS_SCALE);
		draw_status(lucy, 1);
	}
	C2D_ViewReset();
	draw_minimap(px, pz, yaw);
	pause_hud_info(6.0f, INFO_Y, 200.0f, INFO_Y + 16.0f); /* Day row clear of the buttons with its backing */
}

/* Shortcut button under (x, y): 0 Items, 1 Make, 2 Save, 3 Menu, -1 none */
int hud_button_hit(int x, int y)
{
	if (y < BTN_Y || y >= BTN_Y + BTN_H) return -1;
	for (int i = 0; i < 4; i++) if (x >= BTN_X(i) && x < BTN_X(i) + BTN_W) return i;
	return -1;
}

/* The four buttons in the tutorial window's frame, each a pause tab's icon over its name (Menu: the Back tab's
 * icon over "Menu"); pressed = darker in place. Preview: tools/hud_preview.py. */
void hud_buttons(int pressed)
{
	for (int i = 0; i < 4; i++) {
		ui_window_box(BTN_X(i), BTN_Y, BTN_W, BTN_H, 0.6f);
		pause_hud_tab(i, BTN_X(i) + BTN_W / 2, BTN_Y, i == pressed);
	}
}

/* Context prompt, top-centre of the top screen: the A button icon and the game's icon for what A does here
 * (romfs:/ui/ctx.t3x: 0 A, 1 grab hand, 2 palm, 3 Hobo, 4 climb, 5 sleep Zz, 6 campfire, 7 cooking pot). 3DS placement; call inside the top-screen C2D scene. */
void hud_context_draw(int icon, bool mash)
{
	static int tick;
	bool in = mash && (++tick / 4) % 2; /* pressed-in look every other 4 frames */
	if (icon == CTX_NONE) return;
	C2D_Image a = C2D_SpriteSheetGetImage(ctx, 0), ic = C2D_SpriteSheetGetImage(ctx, icon);
	/* 24 px each (0.75 of the 32 px art keeps the A's lettering crisp), on a dark rounded backdrop for contrast */
	const float sc = 0.75f, pad = 3.0f, gap = 3.0f;
	float aw = a.subtex->width * sc, iw = ic.subtex->width * sc, h = ic.subtex->height * sc;
	float w = aw + gap + iw, x = 200.0f - w / 2.0f, y = 8.0f;
	u32 back = C2D_Color32(0x1c, 0x14, 0x0c, 255); /* solid: half-alpha pieces darkened where they overlap (user) */
	C2D_DrawRectSolid(x - pad + h / 2, y - pad, 0.89f, w + 2 * pad - h, h + 2 * pad, back);
	C2D_DrawEllipseSolid(x - pad, y - pad, 0.89f, h + 2 * pad, h + 2 * pad, back);
	C2D_DrawEllipseSolid(x + w + pad - h - 2 * pad, y - pad, 0.89f, h + 2 * pad, h + 2 * pad, back);
	C2D_ImageTint dim;
	C2D_PlainImageTint(&dim, C2D_Color32(0, 0, 0, 255), 0.35f);
	float as = in ? sc * 0.85f : sc, ao = (a.subtex->width * (sc - as)) / 2;
	C2D_DrawImageAt(a, x + ao, y + (h - a.subtex->height * as) / 2 + (in ? 1 : 0), 0.9f, in ? &dim : NULL, as, as);
	C2D_DrawImageAt(ic, x + aw + gap, y, 0.9f, NULL, sc, sc);
}

/* Tree-shaking minigame screen (3DS, whole touch screen): the game's palm icon, big, swaying with the stylus, the
 * shakes so far as a bar (the dialogue set's bars), and the instruction in the game font. */
/* Tree-shaking minigame, touch screen: a close-up of the palm's base (its own bark, ui/bark.t3x) rooted in the sand
 * under the dark of the canopy; the trunk bends with each swipe, most at the top, the base stays put.
 * shortcut: the close-up and the bend are a 3DS presentation (the Wii shakes the tree in the 3D view). */
#define BARK_W    96.0f
#define BARK_BASE 170.0f
#define BARK_STEP 6.0f
void hud_shake_draw(float sway, float progress, int trunk)
{
	ui_sand(320, 240);
	u32 shade = C2D_Color32(0x0e, 0x22, 0x10, 235), clear = C2D_Color32(0x0e, 0x22, 0x10, 0);
	C2D_DrawRectangle(0, 0, 0.2f, 320, 190, shade, shade, clear, clear); /* canopy shadow over the sand */
	C2D_DrawEllipseSolid(160 - 95, BARK_BASE - 14, 0.3f, 190, 30, C2D_Color32(0, 0, 0, 90)); /* trunk's ground shadow */
	static C2D_SpriteSheet bark1;
	C2D_SpriteSheet *bs = trunk ? &bark1 : &bark; /* 0 palm bark, 1 broadleaf trunk (trees that drop twigs) */
	if (!*bs && !(*bs = C2D_SpriteSheetLoad(trunk ? "romfs:/ui/bark1.t3x" : "romfs:/ui/bark.t3x"))) return;
	C2D_Image bk = C2D_SpriteSheetGetImage(*bs, 0);
	const Tex3DS_SubTexture *st = bk.subtex;
	for (float y = -BARK_STEP; y < BARK_BASE; y += BARK_STEP) {
		float k = (BARK_BASE - y) / (BARK_BASE + BARK_STEP);  /* 1 at the top edge, 0 at the base */
		float w = BARK_W * (1.0f + 0.3f * (1.0f - k) * (1.0f - k)); /* flares out at the roots */
		float x = 160 + sway * 46.0f * k * k - w / 2;
		float f0 = fmodf((y + 600.0f) / BARK_W, 1.0f), f1 = f0 + BARK_STEP / BARK_W;
		Tex3DS_SubTexture sub = *st;
		sub.top = st->top + (st->bottom - st->top) * f0;
		sub.bottom = st->top + (st->bottom - st->top) * (f1 > 1.0f ? 1.0f : f1);
		sub.height = (u16)(BARK_STEP + 1);
		C2D_Image img = { bk.tex, &sub };
		C2D_DrawImageAt(img, x, y, 0.4f, NULL, w / st->width, (BARK_STEP + 0.5f) / (BARK_STEP + 1));
		/* round trunk: darker towards both sides, lit a little left of centre */
		u32 dk = C2D_Color32(0x10, 0x0c, 0x04, 170), lt = C2D_Color32(0x10, 0x0c, 0x04, 0), hi = C2D_Color32(255, 240, 200, 40);
		float h = BARK_STEP; /* exact: overlapping see-through shading drew lines across the trunk (user) */
		C2D_DrawRectangle(x, y, 0.41f, w * 0.3f, h, dk, lt, dk, lt);
		C2D_DrawRectangle(x + w * 0.3f, y, 0.41f, w * 0.15f, h, lt, hi, lt, hi);
		C2D_DrawRectangle(x + w * 0.45f, y, 0.41f, w * 0.2f, h, hi, lt, hi, lt);
		C2D_DrawRectangle(x + w * 0.6f, y, 0.41f, w * 0.4f, h, lt, dk, lt, dk);
	}
	ui_bar(60, 182, 200, 14, false); /* shake progress, under the trunk (it hid the bar at the top) */
	if (progress > 0) ui_bar(60, 182, 200 * (progress > 1 ? 1 : progress), 14, true);
	static const char *t = "Swipe left and right!", *b = "B: stop";
	font_draw(t, 160 - font_width(t, 0.8f) / 2, 202, 0.6f, 0.8f, C2D_Color32(0x3a, 0x2c, 0x1e, 255));
	font_draw(b, 312 - font_width(b, 0.5f), 226, 0.6f, 0.5f, C2D_Color32(0x3a, 0x2c, 0x1e, 200));
}

#define BADGE_W  48.0f /* tools/convert.py BADGE_W x BADGE_H art, panel interior ~45 x 17 */
#define BADGE_CY 8.5f
/* Panel (mirrored for the right corner) with "<button> >" from x; pressed = darker in place (a 1 px shift pulled it
 * off the screen edge, user). Returns the x after the arrow. The text is centred on its capitals' ink, not its cell. */
static float badge_base(const char *btn, float x, bool mirror, bool pressed)
{
	C2D_ImageTint dim;
	C2D_PlainImageTint(&dim, C2D_Color32(0, 0, 0, 255), 0.25f);
	C2D_DrawImageAt(C2D_SpriteSheetGetImage(badge, mirror), mirror ? 400.0f - BADGE_W : 0.0f, 0, 0.9f, pressed ? &dim : NULL, 1.0f, 1.0f); /* sprite 1 = mirrored art */
	const float scale = 0.5f;
	/* shortcut: capitals' ink centre at ~0.55 of the 20 px cell, by eye; measure from font.wid if still off */
	float tw = font_width(btn, scale), ty = BADGE_CY - font_height(scale) * 0.55f;
	u32 white = C2D_Color32(255, 255, 255, 255), dark = C2D_Color32(0x2a, 0x1e, 0x10, 255);
	font_draw(btn, x + 1, ty + 1, 0.91f, scale, dark); /* shadow for weight */
	font_draw(btn, x, ty, 0.92f, scale, white);
	float ax = x + tw + 2.0f;
	C2D_DrawTriangle(ax, BADGE_CY - 3.5f, white, ax, BADGE_CY + 3.5f, white, ax + 5.0f, BADGE_CY, white, 0.92f);
	return ax + 5.0f;
}

/* Top-left tab for the first-person toggle (3DS control hint, after the user's sketch): "ZL > eye", the pupil gold
 * in first person. Call inside a top-screen C2D scene. */
void hud_badge_draw(bool first_person, bool pressed)
{
	float ex = badge_base("ZL", 3.0f, false, pressed) + 8.0f; /* eye centre, on the arrow's line */
	u32 white = C2D_Color32(255, 255, 255, 255), dark = C2D_Color32(0x2a, 0x1e, 0x10, 255);
	C2D_DrawEllipseSolid(ex - 7.5f, BADGE_CY - 5.0f, 0.92f, 15, 10, dark);
	C2D_DrawEllipseSolid(ex - 6.5f, BADGE_CY - 4.0f, 0.93f, 13, 8, white);
	C2D_DrawCircleSolid(ex, BADGE_CY, 0.94f, 2.8f, first_person ? C2D_Color32(0xf0, 0xb0, 0x20, 255) : dark);
}

/* Top-right mirror of the ZL tab (user): "ZR > running legs" for the hold-to-sprint button, gold while held. */
void hud_sprint_draw(bool pressed)
{
	/* the ZL tab's exact layout (text, arrow, a 15 px icon centred 8 px past the arrow), right-aligned with the same
	 * 3 px margin on the mirrored panel */
	float w = font_width("ZR", 0.5f) + 2.0f + 5.0f + 8.0f + 7.5f;
	float ex = badge_base("ZR", 400.0f - 3.0f - w, true, pressed) + 8.0f, cy = BADGE_CY; /* icon centre, as the eye's */
	u32 c = pressed ? C2D_Color32(0xf0, 0xb0, 0x20, 255) : C2D_Color32(255, 255, 255, 255); /* gold while held */
	/* runner, 0.8 size, leaning hard into a long stride, with three speed lines trailing behind (reads as a sprint) */
	const float k = 0.8f;
	float ox = ex - 1.0f, oy = cy + 1.0f; /* figure origin: the hips, so the figure plus its speed lines sit on the eye's spot */
#define P(x, y) ox + (x) * k, oy + (y) * k
	C2D_DrawCircleSolid(P(4.0f, -7.0f), 0.93f, 2.0f * k, c);                     /* head, well forward */
	C2D_DrawLine(P(3.0f, -4.5f), c, P(0.0f, 0.0f), c, 2.0f * k, 0.93f);          /* body leaning forward */
	C2D_DrawLine(P(0.0f, 0.0f), c, P(4.5f, 1.5f), c, 1.8f * k, 0.93f);           /* front thigh, high knee */
	C2D_DrawLine(P(4.5f, 1.5f), c, P(4.0f, 6.0f), c, 1.8f * k, 0.93f);           /* front shin */
	C2D_DrawLine(P(0.0f, 0.0f), c, P(-2.5f, 3.5f), c, 1.8f * k, 0.93f);          /* back thigh */
	C2D_DrawLine(P(-2.5f, 3.5f), c, P(-6.0f, 4.5f), c, 1.8f * k, 0.93f);         /* back shin kicked up */
	C2D_DrawLine(P(2.5f, -3.5f), c, P(6.0f, -1.5f), c, 1.6f * k, 0.93f);         /* front arm */
	C2D_DrawLine(P(2.5f, -3.5f), c, P(-1.5f, -2.0f), c, 1.6f * k, 0.93f);        /* back arm */
	for (int i = 0; i < 3; i++) /* speed lines */
		C2D_DrawLine(P(-6.5f - (i == 1) * 2.0f, -5.0f + i * 3.0f), c, P(-3.5f - (i == 1) * 2.0f, -5.0f + i * 3.0f), c, 1.2f * k, 0.93f);
#undef P
}

/* First-person pointing: the hand cursor on the aimed tree and the object's name plate beside it with a leader
 * line (reference video 8:20). Name from romfs:/ui/objnames.txt (main.dol table 0x802eedd8; NULL = Coconut Tree).
 * shortcut: the plate uses the tutorial window's frame; the Wii plate art is not identified yet. */
static char names[7][24], names_ref[7][24]; /* romfs:/ui/objnames.txt; names_ref: copy for the memory guard */
static void names_load(void)
{
	FILE *f = fopen("romfs:/ui/objnames.txt", "r");
	if (!f) return;
	for (int i = 0; i < 7 && fgets(names[i], sizeof(names[i]), f); i++) names[i][strcspn(names[i], "\r\n")] = 0;
	fclose(f);
	memcpy(names_ref, names, sizeof(names));
}
/* Memory guard (DEBUG_GUARD): false once something has written over the label text ("K S W o" bug) */
bool hud_guard_ok(void) { return !memcmp(names, names_ref, sizeof(names)); }

void hud_aim_draw(const char *label, float hx, float hy)
{
	if (!label) label = names[1];
	C2D_Image hand = C2D_SpriteSheetGetImage(ctx, CTX_HAND);
	C2D_DrawImageAt(hand, hx - 4, hy - 4, 0.9f, NULL, 0.8f, 0.8f);
	float tw = font_width(label, 0.55f), th = font_height(0.55f), px = hx - 30 - tw - 16, py = hy - 26;
	bool right = px < 4.0f; /* the hand near the left edge: plate on its right so the name stays on screen */
	if (right) px = hx + 30;
	C2D_DrawLine(right ? px : px + tw + 16, py + th / 2 + 5, C2D_Color32(240, 230, 200, 255), hx, hy, C2D_Color32(240, 230, 200, 255), 1.5f, 0.88f);
	ui_window_box(px, py, tw + 16, th + 10, 0.88f);
	font_draw(label, px + 8, py + 5, 0.89f, 0.55f, C2D_Color32(255, 255, 255, 255));
}
