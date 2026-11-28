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
 * 0x802eea40 (Area00 = 82, 284) minus 64 px (r2-0x7770), world / 2600 per UV (r2-0x776c); markers sit at
 * (world - centre) / 5 map pixels (r2-0x7764), rotated by 180 - yaw degrees (r2-0x7758, r2-0x7754). */
#define MAP_PX      512.0f
#define MAP_WINDOW  0.25f
#define MAP_ORIGIN_X 82.0f
#define MAP_ORIGIN_Z 284.0f
#define MAP_HALF    64.0f
#define MAP_WORLD   2600.0f
#define MARKER_DIV  5.0f
/* 3DS circle in the bottom-right corner (tools/convert.py MM_*): the Wii's 128-map-px window is shown scaled
 * into the MM_MASK square, so markers scale by MM_MASK / 128 too */
#define MM_CX 246.0f
#define MM_CY 166.0f
#define MM_R  37.0f
#define MM_MASK 78.0f
#define MM_SCALE (MM_MASK / (MAP_WINDOW * MAP_PX))

static C2D_SpriteSheet hud, map, icons, mask, frame, badge, buttons;
static C2D_TextBuf badge_buf, bag_buf;
/* 3DS touch buttons in the bottom-left space beside the minimap (tools/convert.py BUTTON_SIZE, mapart.round_button) */
#define BTN_SIZE 36.0f
#define BAG_CX   150.0f
#define BAG_CY   212.0f
/* Bag panel over the left of the touch screen: two columns of INV rows */
#define BAG_X 6.0f
#define BAG_Y 6.0f
#define BAG_W 190.0f
#define BAG_H 184.0f
static HudElem el[E_COUNT];

bool hud_load(void)
{
	hud = C2D_SpriteSheetLoad("romfs:/ui/hud.t3x");
	map = C2D_SpriteSheetLoad("romfs:/ui/minimap.t3x");
	icons = C2D_SpriteSheetLoad("romfs:/ui/mmicons.t3x");
	mask = C2D_SpriteSheetLoad("romfs:/ui/mmmask.t3x");
	frame = C2D_SpriteSheetLoad("romfs:/ui/mmframe.t3x");
	badge = C2D_SpriteSheetLoad("romfs:/ui/badge.t3x");
	badge_buf = C2D_TextBufNew(16);
	buttons = C2D_SpriteSheetLoad("romfs:/ui/buttons.t3x");
	bag_buf = C2D_TextBufNew(1024);
	size_t n;
	u8 *d = read_file("romfs:/ui/hud.lay", &n);
	bool ok = hud && map && icons && mask && frame && badge && buttons && d && n >= 8 && !memcmp(d, "CHUD", 4);
	if (ok) {
		u32 cnt;
		memcpy(&cnt, d + 4, 4);
		ok = cnt >= E_COUNT && n >= 8 + cnt * sizeof(HudElem);
		if (ok) memcpy(el, d + 8, E_COUNT * sizeof(HudElem));
	}
	free(d);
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

static void draw_status(void)
{
	/* back to front by CAE priority (larger = further back): frames, faces, bar, icons, digits */
	draw_el(E_RING, 0.50f);
	draw_el(E_VINE, 0.50f);
	draw_el(E_RING_SMALL, 0.50f);
	draw_el(E_FACE_S, 0.51f);
	draw_el(E_FACE_M, 0.51f);
	int hp = shown(survival_stat(STAT_STRENGTH));
	draw_el(E_HP_EMPTY, 0.52f);
	const HudElem *f = &el[E_HP_FILL];
	float w = hp * BAR_SCALE + BAR_BASE, sx = 2.0f * f->hw / 128.0f;
	draw_sub(C2D_SpriteSheetGetImage(hud, f->image), 0.0f, 0.0f, w / 128.0f, 1.0f,
	         f->cx - f->hw + HUD_OX, f->cy - f->hh + HUD_OY, w * sx, 2.0f * f->hh, 0.53f);
	draw_icon(E_VIT_OFF, E_VIT_ON, shown(survival_stat(STAT_STAMINA)), 0.54f);
	draw_icon(E_EAT_OFF, E_EAT_ON, shown(survival_stat(STAT_FULLNESS)), 0.54f);
	draw_icon(E_DRINK_OFF, E_DRINK_ON, shown(survival_stat(STAT_HYDRATION)), 0.54f);
	draw_number(E_DRINK_N, shown(survival_stat(STAT_HYDRATION)), 0.56f);
	draw_number(E_EAT_N, shown(survival_stat(STAT_FULLNESS)), 0.56f);
	draw_number(E_VIT_N, shown(survival_stat(STAT_STAMINA)), 0.56f);
	draw_number(E_HP_N, hp, 0.56f);
}

static void draw_minimap(float px, float pz, float yaw)
{
	/* window origin and clamping with the player-marker offset, FUN_80057ef0 */
	float u0 = (MAP_ORIGIN_X - MAP_HALF) / MAP_PX + px / MAP_WORLD;
	float v0 = (MAP_ORIGIN_Z - MAP_HALF) / MAP_PX + pz / MAP_WORLD;
	float ox = 0.0f, oy = 0.0f;
	if (u0 < 0.0f) { ox = MAP_PX * u0; u0 = 0.0f; }
	if (v0 < 0.0f) { oy = MAP_PX * v0; v0 = 0.0f; }
	if (u0 + MAP_WINDOW > 1.0f) { ox = MAP_PX * (u0 + MAP_WINDOW - 1.0f); u0 = 1.0f - MAP_WINDOW; }
	if (v0 + MAP_WINDOW > 1.0f) { oy = MAP_PX * (v0 + MAP_WINDOW - 1.0f); v0 = 1.0f - MAP_WINDOW; }
	draw_sub(C2D_SpriteSheetGetImage(map, 0), u0, v0, u0 + MAP_WINDOW, v0 + MAP_WINDOW,
	         MM_CX - MM_MASK / 2, MM_CY - MM_MASK / 2, MM_MASK, MM_MASK, 0.40f);
	C2D_DrawImageAt(C2D_SpriteSheetGetImage(mask, 0), MM_CX - MM_MASK / 2, MM_CY - MM_MASK / 2, 0.42f, NULL, 1.0f, 1.0f);
	/* player marker: arrow at the centre (plus the edge offset), pointing where Aidan faces */
	C2D_Image mk = C2D_SpriteSheetGetImage(icons, 0);
	C2D_DrawImageAtRotated(mk, MM_CX + ox * MM_SCALE, MM_CY + oy * MM_SCALE, 0.45f, (float)M_PI - yaw, NULL, 1.0f, 1.0f);
	/* frame over the map: vine wreath base, bevelled rim and inner shadow (tools/mapart.py frame) */
	C2D_Image ring = C2D_SpriteSheetGetImage(frame, 0);
	C2D_DrawImageAt(ring, MM_CX - ring.subtex->width / 2.0f, MM_CY - ring.subtex->height / 2.0f, 0.46f, NULL, 1.0f, 1.0f);
}

void hud_draw(float px, float pz, float yaw)
{
	ui_sand(320, 240);
	draw_status();
	draw_minimap(px, pz, yaw);
}

bool hud_bag_hit(int x, int y)
{
	float dx = x - BAG_CX, dy = y - BAG_CY;
	return dx * dx + dy * dy <= (BTN_SIZE / 2) * (BTN_SIZE / 2);
}

static void text_at(const char *str, float x, float y, float scale, u32 color, bool shadow)
{
	C2D_Text t;
	C2D_TextParse(&t, bag_buf, str);
	C2D_TextOptimize(&t);
	if (shadow) C2D_DrawText(&t, C2D_WithColor, x + 1, y + 1, 0.95f, scale, scale, C2D_Color32(0x2a, 0x1e, 0x10, 255));
	C2D_DrawText(&t, C2D_WithColor, x, y, 0.96f, scale, scale, color);
}

/* Bag button (pressed in = 1 px down/right, dimmed), the open bag's contents, and the "picked up" note.
 * got_alpha 0..1 fades the note; got_kind < 0 shows none. Call after hud_draw in the bottom-screen scene. */
void hud_buttons_draw(bool bag_open, bool bag_pressed, int got_kind, float got_alpha)
{
	C2D_TextBufClear(bag_buf);
	float o = bag_pressed ? 1.0f : 0.0f;
	C2D_ImageTint dim;
	C2D_PlainImageTint(&dim, C2D_Color32(0, 0, 0, 255), 0.25f);
	C2D_DrawImageAt(C2D_SpriteSheetGetImage(buttons, 0), BAG_CX - BTN_SIZE / 2 + o, BAG_CY - BTN_SIZE / 2 + o, 0.9f,
	                bag_pressed || bag_open ? &dim : NULL, 1.0f, 1.0f);
	u32 white = C2D_Color32(255, 255, 255, 255), cream = C2D_Color32(0xf4, 0xe4, 0xbc, 255);
	if (bag_open) {
		ui_panel(BAG_X, BAG_Y, BAG_W, BAG_H, 0.93f); /* above the status display (0.5x) */
		text_at("Bag", BAG_X + 10, BAG_Y + 8, 0.6f, cream, true);
		int n = inv_count();
		if (!n) text_at("Empty", BAG_X + 10, BAG_Y + 34, 0.5f, white, true);
		for (int i = 0; i < n; i++) {
			char line[40];
			snprintf(line, sizeof(line), "%s x%d", item_name(inv_kind(i)), inv_amount(i));
			text_at(line, BAG_X + 10 + (i / 8) * (BAG_W / 2 - 4), BAG_Y + 30 + (i % 8) * 18.0f, 0.42f, white, true);
		}
	}
	if (got_kind >= 0 && got_alpha > 0.0f) {
		char line[40];
		snprintf(line, sizeof(line), "Got %s", item_name(got_kind));
		u8 a = (u8)(got_alpha * 255);
		C2D_Text t;
		C2D_TextParse(&t, bag_buf, line);
		C2D_TextOptimize(&t);
		C2D_DrawText(&t, C2D_WithColor, 9, 205, 0.95f, 0.5f, 0.5f, C2D_Color32(0x2a, 0x1e, 0x10, a));
		C2D_DrawText(&t, C2D_WithColor, 8, 204, 0.96f, 0.5f, 0.5f, C2D_Color32(255, 255, 255, a));
	}
}

/* Top-screen corner tab for the first-person toggle (3DS control hint, after the user's sketch): slim panel with a
 * vine edge (tools/mapart.py corner_tab) and "ZL > eye". The eye's pupil turns gold in first person.
 * Call inside a top-screen C2D scene. */
void hud_badge_draw(bool first_person, bool pressed)
{
	float o = pressed ? 1.0f : 0.0f; /* pressed in: one pixel down/right and darker */
	C2D_ImageTint dim;
	C2D_PlainImageTint(&dim, C2D_Color32(0, 0, 0, 255), 0.25f);
	C2D_DrawImageAt(C2D_SpriteSheetGetImage(badge, 0), o, o, 0.9f, pressed ? &dim : NULL, 1.0f, 1.0f);
	/* contents centred on one line inside the panel (48 x 20 art, panel interior ~45 x 17) */
	const float cy = 8.5f + o, scale = 0.5f;
	C2D_Text t;
	C2D_TextBufClear(badge_buf);
	C2D_TextParse(&t, badge_buf, "ZL");
	C2D_TextOptimize(&t);
	float tw, th;
	C2D_TextGetDimensions(&t, scale, scale, &tw, &th);
	u32 white = C2D_Color32(255, 255, 255, 255), dark = C2D_Color32(0x2a, 0x1e, 0x10, 255);
	float tx = 3.0f + o, ty = cy - th / 2.0f;
	C2D_DrawText(&t, C2D_WithColor, tx + 1, ty + 1, 0.91f, scale, scale, dark);   /* shadow for weight */
	C2D_DrawText(&t, C2D_WithColor, tx, ty, 0.92f, scale, scale, white);
	float ax = tx + tw + 2.0f;                                                     /* arrow */
	C2D_DrawTriangle(ax, cy - 3.5f, white, ax, cy + 3.5f, white, ax + 5.0f, cy, white, 0.92f);
	float ex = ax + 13.0f;                                                         /* eye, same centre line */
	C2D_DrawEllipseSolid(ex - 7.5f, cy - 5.0f, 0.92f, 15, 10, dark);
	C2D_DrawEllipseSolid(ex - 6.5f, cy - 4.0f, 0.93f, 13, 8, white);
	C2D_DrawCircleSolid(ex, cy, 0.94f, 2.8f, first_person ? C2D_Color32(0xf0, 0xb0, 0x20, 255) : dark);
}
