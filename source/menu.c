/* Title screen + main menu (Wii CSelect, select/select_ENG.bin), played from the original CAE keyframes.
 * Layout data: tools/convert.py title_sheet() -> romfs:/ui/title.lay + title.t3x.
 * Wii canvas is 640x480. Top screen shows the title group at 400x240 (16:9 stretch as on the Wii);
 * the menu items move to the touch screen at 0.75 scale. */
#include "common.h"
#include <stdlib.h>
#include <string.h>

enum { LAYOUT_TITLE = 0, LAYOUT_ITEM_OFF = 1, LAYOUT_ITEM_ON = 5, MENU_ITEMS = 4, LAYOUT_COUNT = 9 };
#define CAE_KEYS_PER_SEC 60.0f  /* CAE animation block field: 60 */
#define FADE_STEP        8      /* FUN_8002d158: screen fade alpha +-8 per frame (short at +0x2204) */
/* Bottom-screen placement of the menu column (3DS layout choice, not Wii data). */
#define MENU_SCALE       0.75f
#define MENU_OX          (140.0f - 518.0f * MENU_SCALE) /* puts Survivor Mode's resting x (518) at 140 */
#define MENU_OY          (30.0f - 250.0f * MENU_SCALE)  /* first row (y 250) at 30 */

typedef struct { float cx, cy, hw, hh, alpha; } Key;
typedef struct { u32 sprite, prio, nkeys; Key *keys; } Elem;
typedef struct { u32 n; Elem *e; } Layout;

static Layout lay[LAYOUT_COUNT];
static u8 *lay_data;
static C2D_SpriteSheet sheet;
static float t_title, t_on;
static int sel, fade, state; /* state: 0 running, 1 fading out, 2 done */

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
	u8 *p = lay_data + 4;
	u32 n;
	memcpy(&n, p, 4); p += 4;
	if (n != LAYOUT_COUNT) return false;
	for (u32 l = 0; l < n; l++) {
		memcpy(&lay[l].n, p, 4); p += 4;
		lay[l].e = calloc(lay[l].n, sizeof(Elem));
		for (u32 i = 0; i < lay[l].n; i++) {
			Elem *e = &lay[l].e[i];
			memcpy(e, p, 12); p += 12;
			e->keys = (Key *)p; /* 4-byte aligned: every record before is a multiple of 4 */
			p += e->nkeys * sizeof(Key);
		}
		qsort(lay[l].e, lay[l].n, sizeof(Elem), cmp_prio);
	}
	return true;
}

static void layout_draw(int l, float t, float sx, float sy, float ox, float oy)
{
	int k = (int)(t * CAE_KEYS_PER_SEC);
	for (u32 i = 0; i < lay[l].n; i++) {
		const Elem *e = &lay[l].e[i];
		const Key *key = &e->keys[k < (int)e->nkeys ? k : (int)e->nkeys - 1];
		if (key->hw <= 0.0f || key->hh <= 0.0f || key->alpha <= 0.0f) continue;
		C2D_Image img = C2D_SpriteSheetGetImage(sheet, e->sprite);
		C2D_ImageTint tint;
		C2D_AlphaImageTint(&tint, key->alpha / 255.0f);
		C2D_DrawImageAt(img, (key->cx - key->hw) * sx + ox, (key->cy - key->hh) * sy + oy, 0.5f, &tint,
		                2.0f * key->hw * sx / img.subtex->width, 2.0f * key->hh * sy / img.subtex->height);
	}
}

static float title_length(void)
{
	u32 m = 0;
	for (u32 i = 0; i < lay[LAYOUT_TITLE].n; i++)
		if (lay[LAYOUT_TITLE].e[i].nkeys > m) m = lay[LAYOUT_TITLE].e[i].nkeys;
	return m / CAE_KEYS_PER_SEC;
}

/* Row centre of item i on the touch screen, from its unselected text element's resting key. */
static float item_y(int i)
{
	const Elem *best = NULL;
	for (u32 k = 0; k < lay[LAYOUT_ITEM_OFF + i].n; k++) {
		const Elem *e = &lay[LAYOUT_ITEM_OFF + i].e[k];
		if (!best || e->prio < best->prio) best = e; /* the text sits in front of its bars */
	}
	return best->keys[best->nkeys - 1].cy * MENU_SCALE + MENU_OY;
}

void menu_start(void)
{
	t_title = t_on = 0.0f;
	sel = 0;
	fade = 0;
	state = 0;
}

/* Returns the chosen item once the fade-out finishes, -1 otherwise. Only Survivor Mode (0) is selectable
 * for now; Treasure Hunt / Mini-Games / Options highlight but have no mode behind them yet. */
int menu_update(u32 down, float dt)
{
	t_title += dt;
	t_on += dt;
	if (state == 1) {
		fade += FADE_STEP;
		if (fade >= 255) { fade = 255; state = 2; }
		return state == 2 ? sel : -1;
	}
	if (t_title < title_length()) return -1; /* menu slides in once the logo has faded up */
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
	if (sel != prev) t_on = 0.0f;
	if (confirm && sel == 0) state = 1;
	return -1;
}

void menu_draw(C3D_RenderTarget *top, C3D_RenderTarget *bottom)
{
	C2D_Prepare();
	C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
	C2D_SceneBegin(top);
	layout_draw(LAYOUT_TITLE, t_title, 400.0f / 640.0f, 240.0f / 480.0f, 0.0f, 0.0f);
	if (fade) C2D_DrawRectSolid(0, 0, 0.9f, 400, 240, C2D_Color32(0, 0, 0, fade));

	C2D_TargetClear(bottom, C2D_Color32(0, 0, 0, 255));
	C2D_SceneBegin(bottom);
	float tm = t_title - title_length();
	if (tm >= 0.0f)
		for (int i = 0; i < MENU_ITEMS; i++) {
			if (i == sel) layout_draw(LAYOUT_ITEM_ON + i, t_on, MENU_SCALE, MENU_SCALE, MENU_OX, MENU_OY);
			else layout_draw(LAYOUT_ITEM_OFF + i, tm, MENU_SCALE, MENU_SCALE, MENU_OX, MENU_OY);
		}
	if (fade) C2D_DrawRectSolid(0, 0, 0.9f, 320, 240, C2D_Color32(0, 0, 0, fade));
}
