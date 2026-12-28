/* Shared 2D pieces built from game art (romfs:/ui/common.t3x, tools/convert.py common_sheet()). */
#include "common.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { SPR_SAND = 0, SPR_BANNER_MID = 1, SPR_BANNER_TOP = 2, SPR_BANNER_BOTTOM = 3, SPR_BAR_ON = 4, SPR_PLATE = 5 };
#define MAX_NAMES 17
static char names[MAX_NAMES][24]; /* romfs:/ui/names.txt, Cmn2D.bin speaker-name strings */
/* Scene Msg speaker byte -> message-window speaker (Wii main.dol: 0x8010b354), -1 = no name plate */
static const s8 speaker_map[15] = { 0, 1, 4, 5, 2, 3, 6, 7, 8, 9, 10, 11, 12, 13, 14 };
/* Name-plate colour per window speaker, RGB from the table at 0x802f2610 (applied by FUN_801f320c in 0x800b9d94) */
static const u8 plate_rgb[15][3] = {
	{0x00,0x80,0x00}, {0xff,0x80,0x80}, {0x80,0x40,0x00}, {0xc8,0x64,0xc8}, {0x80,0x00,0x00},
	{0x80,0x80,0xff}, {0xff,0x5f,0x4b}, {0xa5,0xa5,0xa5}, {0xa5,0xa5,0xa5}, {0xa5,0xa5,0xa5},
	{0x80,0x40,0x00}, {0xc8,0x64,0xc8}, {0xff,0x5f,0x4b}, {0xa5,0xa5,0xa5}, {0xff,0x5f,0x4b},
};
#define PLATE_PAD 46.0f /* FUN_800b9d94: plate width = name width + 0x2e on the 640-wide canvas */

static C2D_SpriteSheet sheet;
#define SPEECH_H 96.0f /* speech box height, as the old banner */
static float dlg_scale = 0.7f; /* text scale of the next ui_dialog (ui_dialog_fit) */
enum { W_FILL, W_EDGE, W_CORNER, B_FADE, B_MID, W_SPEECH }; /* romfs:/ui/win.t3x */
static C2D_SpriteSheet win;

/* Aidan's short item lines (CysChatMsg-style) in the dialogue banner on the touch screen. */
#define SAY_SECONDS 2.5f /* shortcut: on-screen time by eye; the Wii message timing is not traced */
static char msgs[MSG_COUNT][64];
#define START_MAX 8
static char start[START_MAX][1024]; /* a whole multi-page tutorial per line */
static int n_start;
static char tut_tree[512], tut_zl[512], tut_push[512], tut_dig[512], tut_sleep[512], tut_cook[512], tut_campfire[512], tut_cut[256], tut_grill[256], tut_raft[256], tut_carp[256], tut_cross[256];
const char *ui_tree_tutorial(void) { return tut_tree; }
int ui_start_count(void) { return n_start; }
const char *ui_start_line(int i) { return start[i]; }
static int say_id = -1;
static float say_t;
#define SAY_H 110 /* the speech box and its margin */
void ui_say(int msg) { say_id = msg; say_t = SAY_SECONDS; }
static const char *say_text;
void ui_say_text(const char *t) { say_text = t; say_id = MSG_COUNT; say_t = SAY_SECONDS; } /* a 3DS line (no game text) */
static float dlg_z; /* added to the dialogue's depths: Aidan's lines go over the HUD and the menu */
void ui_say_draw(void) /* his lines and the 3DS ones ("Game saved."), low on the top screen, after any tutorial window */
{
	if (say_id < 0 || say_t <= 0.0f || ui_start_reading()) return;
	say_t -= 1.0f / 30.0f;
	dlg_z = 0.2f;
	if (say_id == MSG_COUNT) ui_note(say_text, 40, 100);
	else { ui_dialog_fit(msgs[say_id]); ui_dialog(msgs[say_id], 40, 240 - SAY_H, 0); } /* speaker 0 = Aidan */
	dlg_z = 0.0f;
}

bool ui_load(void)
{
	sheet = C2D_SpriteSheetLoad("romfs:/ui/common.t3x");
	FILE *f = fopen("romfs:/ui/names.txt", "r");
	if (!f) return false;
	for (int i = 0; i < MAX_NAMES && fgets(names[i], sizeof(names[i]), f); i++) names[i][strcspn(names[i], "\r\n")] = 0;
	fclose(f);
	if (!(f = fopen("romfs:/ui/msgs.txt", "r"))) return false;
	for (int i = 0; i < MSG_COUNT && fgets(msgs[i], sizeof(msgs[i]), f); i++) {
		for (char *c = msgs[i]; *c; c++) { if (*c == '|') *c = 10; else if (*c == 13 || *c == 10) *c = 0; } /* '|' = line break */
	}
	fclose(f);
	if ((f = fopen("romfs:/ui/start.txt", "r"))) {
		for (n_start = 0; n_start < START_MAX && fgets(start[n_start], sizeof(start[0]), f); n_start++)
			for (char *c = start[n_start]; *c; c++) { if (*c == '|') *c = 10; else if (*c == 13 || *c == 10) *c = 0; }
		fclose(f);
	}
	if ((f = fopen("romfs:/ui/tut_cook.txt", "r"))) {
		if (fgets(tut_cook, sizeof(tut_cook), f))
			for (char *c = tut_cook; *c; c++) { if (*c == '|') *c = 10; else if (*c == 13 || *c == 10) *c = 0; }
		fclose(f);
	}
	if ((f = fopen("romfs:/ui/tut_grill.txt", "r"))) {
		if (fgets(tut_grill, sizeof(tut_grill), f))
			for (char *c = tut_grill; *c; c++) { if (*c == '|') *c = 10; else if (*c == 13 || *c == 10) *c = 0; }
		fclose(f);
	}
	if ((f = fopen("romfs:/ui/tut_raft.txt", "r"))) {
		if (fgets(tut_raft, sizeof(tut_raft), f))
			for (char *c = tut_raft; *c; c++) { if (*c == '|') *c = 10; else if (*c == 13 || *c == 10) *c = 0; }
		fclose(f);
	}
	if ((f = fopen("romfs:/ui/tut_carp.txt", "r"))) {
		if (fgets(tut_carp, sizeof(tut_carp), f))
			for (char *c = tut_carp; *c; c++) { if (*c == '|') *c = 10; else if (*c == 13 || *c == 10) *c = 0; }
		fclose(f);
	}
	if ((f = fopen("romfs:/ui/tut_cross.txt", "r"))) {
		if (fgets(tut_cross, sizeof(tut_cross), f))
			for (char *c = tut_cross; *c; c++) { if (*c == '|') *c = 10; else if (*c == 13 || *c == 10) *c = 0; }
		fclose(f);
	}
	if ((f = fopen("romfs:/ui/tut_cut.txt", "r"))) {
		if (fgets(tut_cut, sizeof(tut_cut), f))
			for (char *c = tut_cut; *c; c++) { if (*c == '|') *c = 10; else if (*c == 13 || *c == 10) *c = 0; }
		fclose(f);
	}
	if ((f = fopen("romfs:/ui/tut_campfire.txt", "r"))) {
		if (fgets(tut_campfire, sizeof(tut_campfire), f))
			for (char *c = tut_campfire; *c; c++) { if (*c == '|') *c = 10; else if (*c == 13 || *c == 10) *c = 0; }
		fclose(f);
	}
	if ((f = fopen("romfs:/ui/tut_sleep.txt", "r"))) {
		if (fgets(tut_sleep, sizeof(tut_sleep), f))
			for (char *c = tut_sleep; *c; c++) { if (*c == '|') *c = 10; else if (*c == 13 || *c == 10) *c = 0; }
		fclose(f);
	}
	if ((f = fopen("romfs:/ui/tut_dig.txt", "r"))) {
		if (fgets(tut_dig, sizeof(tut_dig), f))
			for (char *c = tut_dig; *c; c++) { if (*c == '|') *c = 10; else if (*c == 13 || *c == 10) *c = 0; }
		fclose(f);
	}
	if ((f = fopen("romfs:/ui/tut_push.txt", "r"))) {
		if (fgets(tut_push, sizeof(tut_push), f))
			for (char *c = tut_push; *c; c++) { if (*c == '|') *c = 10; else if (*c == 13 || *c == 10) *c = 0; }
		fclose(f);
	}
	if ((f = fopen("romfs:/ui/tut_zl.txt", "r"))) {
		if (fgets(tut_zl, sizeof(tut_zl), f))
			for (char *c = tut_zl; *c; c++) { if (*c == '|') *c = 10; else if (*c == 13 || *c == 10) *c = 0; }
		fclose(f);
	}
	if ((f = fopen("romfs:/ui/tut_tree.txt", "r"))) {
		if (fgets(tut_tree, sizeof(tut_tree), f))
			for (char *c = tut_tree; *c; c++) { if (*c == '|') *c = 10; else if (*c == 13 || *c == 10) *c = 0; }
		fclose(f);
	}
	if (!sheet) return false;
	for (size_t i = 0; i < C2D_SpriteSheetCount(sheet); i++)
		C3D_TexSetFilter(C2D_SpriteSheetGetImage(sheet, i).tex, GPU_LINEAR, GPU_LINEAR); /* banner is stretched */
	return true;
}

/* Tiled beach sand behind the title menu (3DS layout; the texture is the title beach's own sand). */
static u32 sand_tint = 0xffffffff;
void ui_sand_tint(u32 rgba) { sand_tint = rgba; } /* the island's time-of-day light, so the touch screen follows night */
const C2D_ImageTint *ui_sand_tint_get(C2D_ImageTint *t)
{
	if (sand_tint == 0xffffffff) return NULL;
	C2D_PlainImageTint(t, sand_tint, 1.0f);
	return t;
}

void ui_sand(float w, float h)
{
	C2D_Image img = C2D_SpriteSheetGetImage(sheet, SPR_SAND);
	C2D_ImageTint t;
	const C2D_ImageTint *tp = ui_sand_tint_get(&t);
	if (tp) C2D_SetTintMode(C2D_TintMult);
	for (float y = 0; y < h; y += img.subtex->height)
		for (float x = 0; x < w; x += img.subtex->width)
			C2D_DrawImageAt(img, x, y, 0.15f, tp, 1.0f, 1.0f);
	if (tp) C2D_SetTintMode(C2D_TintSolid);
}

/* Dialogue banner (p_ber_serif01/02/03 stacked as in its CAE layout: caps 32 px, middle 64 px on the 640x480 canvas)
 * stretched across the touch screen, with the line drawn inside. */
/* Banner with the text centred both ways (tutorials and got-item lines). */
void ui_note(const char *text, float x, float y)
{
	ui_dialog("", x, y, -1);
	const float sc = 0.7f;
	int lines = 1;
	for (const char *p = text; *p; p++) lines += *p == 10; /* line breaks */
	float h = font_height(sc) * (1.0f + (lines - 1) * 1.1f), w = font_width(text, sc);
	/* lines start at one left edge so the block stays readable; the block is centred in the banner's 104 px body */
	font_draw(text, x + (320 - w) / 2, y + (104 - h) / 2, 0.6f + dlg_z, sc, C2D_Color32(255, 255, 255, 255));
}

/* Fit the next ui_dialog's text to the box width by the whole line (so typing doesn't change the size). */
void ui_dialog_fit(const char *full)
{
	float w = font_width(full, 0.7f);
	dlg_scale = w > 296.0f ? 0.7f * 296.0f / w : 0.7f;
}

void ui_dialog(const char *text, float x, float y, int speaker)
{
	if (win) { /* the speech window, Cond2D COM_BER_SERIF (rounded brown box), the full screen width */
		C2D_Image box = C2D_SpriteSheetGetImage(win, W_SPEECH);
		C2D_DrawImageAt(box, x, y + 4, 0.5f + dlg_z, NULL, 320.0f / box.subtex->width, SPEECH_H / box.subtex->height);
	} else {
		C2D_Image top = C2D_SpriteSheetGetImage(sheet, SPR_BANNER_TOP);
		C2D_Image mid = C2D_SpriteSheetGetImage(sheet, SPR_BANNER_MID);
		C2D_Image bot = C2D_SpriteSheetGetImage(sheet, SPR_BANNER_BOTTOM);
		float sx = 320.0f / top.subtex->width;
		C2D_DrawImageAt(top, x, y, 0.5f + dlg_z, NULL, sx, 16.0f / top.subtex->height);
		C2D_DrawImageAt(mid, x, y + 16, 0.5f + dlg_z, NULL, sx, 72.0f / mid.subtex->height);
		C2D_DrawImageAt(bot, x, y + 88, 0.5f + dlg_z, NULL, sx, 16.0f / bot.subtex->height);
	}
	font_draw(text, x + 12, y + 22, 0.6f + dlg_z, dlg_scale, C2D_Color32(255, 255, 255, 255));
	dlg_scale = 0.7f;
	int who = (speaker >= 0 && speaker < 15) ? speaker_map[speaker] : -1;
	if (who >= 0 && who + 2 < MAX_NAMES && names[who + 2][0]) {
		/* shortcut: plate art is the dialogue set's grey rounded bar (p_t_waku_on) multiplied by the speaker colour;
		 * the exact element FUN_800b9d94 resizes is not traced yet. */
		float tw = font_width(names[who + 2], 0.6f), th = font_height(0.6f);
		float pw = tw + PLATE_PAD * 0.5f, ph = th + 2.0f, px = x + 12.0f, py = y - ph * 0.5f;
		C2D_Image plate = C2D_SpriteSheetGetImage(sheet, SPR_PLATE);
		C2D_ImageTint tint;
		C2D_PlainImageTint(&tint, C2D_Color32(plate_rgb[who][0], plate_rgb[who][1], plate_rgb[who][2], 255), 1.0f);
		C2D_SetTintMode(C2D_TintMult);
		C2D_DrawImageAt(plate, px, py, 0.7f + dlg_z, &tint, pw / plate.subtex->width, ph / plate.subtex->height);
		C2D_SetTintMode(C2D_TintSolid);
		font_draw(names[who + 2], px + PLATE_PAD * 0.25f, py + 1.0f, 0.75f + dlg_z, 0.6f, C2D_Color32(255, 255, 255, 255));
	}
}

/* Option row: the dialogue set's rounded bar p_t_waku_on (Cmn2D.bin group 1), orange when selected, grey otherwise. */
void ui_bar(float x, float y, float w, float h, bool selected)
{
	C2D_Image img = C2D_SpriteSheetGetImage(sheet, selected ? SPR_BAR_ON : SPR_PLATE);
	C2D_DrawImageAt(img, x, y, 0.3f, NULL, w / img.subtex->width, h / img.subtex->height);
}

/* Heading panel: the dialogue banner middle piece (brown, cream border) stretched to w x h. */
void ui_panel(float x, float y, float w, float h, float depth)
{
	C2D_Image img = C2D_SpriteSheetGetImage(sheet, SPR_BANNER_MID);
	C2D_DrawImageAt(img, x, y, depth, NULL, w / img.subtex->width, h / img.subtex->height);
}

/* ---- Start messages: tutorial window with Next / Confirm, and the blue got-item banner ----
 * Art: romfs:/ui/win.t3x (tools/convert.py window_assets): Cond2D com_serif_select 9-slice and the Cmn2D group 3
 * banner. The window opens over its CAE's 11 keys, the button bar (Cmn2D p_t_waku_on) grows over 10 (60 fps keys);
 * the banner slides in from x 1200 to 320 while its height scale runs 0 -> 2 over 21 keys. Canvas 640x480 -> top
 * screen at 0.625. The text types out like the subtitles (CysFont FUN_80071218, UI_TXTONE ticks).
 * shortcut: window size and place on the 3DS top screen are a layout choice; the Wii sizes it in code (not traced). */
static char btn_text[2][16]; /* romfs:/ui/buttons.txt: Next, Confirm */
static Sound *snd_open, *snd_get, *snd_tick;
static const float banner_x[21] = { 1200, 1144, 1073, 996, 919, 844, 773, 707, 646, 591, 541, 496, 458, 424, 395, 371,
                                    352, 338, 327, 321, 320 }; /* P_WAKU01 key x */
#define CV          0.625f /* 640x480 canvas -> 400 wide top screen */
#define WIN_X       24.0f
#define WIN_Y       14.0f
#define WIN_W       352.0f
#define WIN_H       212.0f
#define WIN_CORNER  (24.0f * CV)
#define WIN_TXT     0.6f
#define CH_UI_TXT   0
#define CH_UI_SND   18
#define TICK_VOL    0.25f /* = TXT_VOLUME in main.c */
static struct { int msg, end, page; float t, typed, btn; } sm;
/* message i: the start lines, then (index n_start) the tree-shaking tutorial shown after scene 0001, then the
 * first-person / Hobo tutorial shown after scene 0002 (reference video 7:10 / 8:00) */
static const char *msg_text(int i) { return i < n_start ? start[i] : i == n_start ? tut_tree : i == n_start + 1 ? tut_zl : i == n_start + 2 ? tut_push : i == n_start + 3 ? tut_dig : i == n_start + 4 ? tut_sleep : i == n_start + 5 ? tut_cook : i == n_start + 6 ? tut_campfire : i == n_start + 7 ? tut_cut : i == n_start + 8 ? tut_grill : i == n_start + 9 ? tut_raft : i == n_start + 10 ? tut_carp : tut_cross; }

bool ui_win_load(void)
{
	win = C2D_SpriteSheetLoad("romfs:/ui/win.t3x");
	snd_open = sound_load("romfs:/snd/win_open.cdsp");
	snd_get = sound_load("romfs:/snd/item_get.cdsp");
	snd_tick = sound_load("romfs:/snd/txt_one.cdsp");
	FILE *f = fopen("romfs:/ui/buttons.txt", "r");
	if (f) {
		for (int i = 0; i < 2 && fgets(btn_text[i], sizeof(btn_text[i]), f); i++) btn_text[i][strcspn(btn_text[i], "\r\n")] = 0;
		fclose(f);
	}
	if (!win) return false;
	for (size_t i = 0; i < C2D_SpriteSheetCount(win); i++)
		C3D_TexSetFilter(C2D_SpriteSheetGetImage(win, i).tex, GPU_LINEAR, GPU_LINEAR);
	return true;
}

/* 9-slice: corner is the top-left piece, edge the top piece; the others are the same pieces turned (quarter turns,
 * centre-anchored; mirrored draws with negative scales are dropped on 3DS) */
static void win_box(float x, float y, float w, float h, float depth)
{
	C2D_Image fill = C2D_SpriteSheetGetImage(win, W_FILL), edge = C2D_SpriteSheetGetImage(win, W_EDGE), cor = C2D_SpriteSheetGetImage(win, W_CORNER);
	float c = WIN_CORNER, cs = c / cor.subtex->width, iw = w - 2 * c, ih = h - 2 * c, es = c / edge.subtex->height;
	const float q = (float)M_PI / 2;
	if (ih < 0) { ih = 0; h = 2 * c; }
	C2D_DrawImageAt(fill, x + c, y + c, depth, NULL, iw / fill.subtex->width, ih / fill.subtex->height);
	C2D_DrawImageAtRotated(cor, x + c / 2, y + c / 2, depth, 0, NULL, cs, cs);
	C2D_DrawImageAtRotated(cor, x + w - c / 2, y + c / 2, depth, q, NULL, cs, cs);
	C2D_DrawImageAtRotated(cor, x + w - c / 2, y + h - c / 2, depth, 2 * q, NULL, cs, cs);
	C2D_DrawImageAtRotated(cor, x + c / 2, y + h - c / 2, depth, -q, NULL, cs, cs);
	C2D_DrawImageAtRotated(edge, x + w / 2, y + c / 2, depth, 0, NULL, iw / edge.subtex->width, es);
	C2D_DrawImageAtRotated(edge, x + w - c / 2, y + h / 2, depth, q, NULL, ih / edge.subtex->width, es);
	C2D_DrawImageAtRotated(edge, x + w / 2, y + h - c / 2, depth, 2 * q, NULL, iw / edge.subtex->width, es);
	C2D_DrawImageAtRotated(edge, x + c / 2, y + h / 2, depth, -q, NULL, ih / edge.subtex->width, es);
}

static void tutorial_draw(const char *page, int shown, float open, float btn, bool last)
{
	float h = WIN_H * open;
	win_box(WIN_X, WIN_Y + (WIN_H - h) / 2, WIN_W, h, 0.8f);
	if (open < 1.0f) return;
	char buf[300];
	snprintf(buf, sizeof(buf), "%.*s", shown, page);
	float tw = font_width(page, WIN_TXT); /* the whole page's width, so lines don't shift while typing */
	font_draw(buf, 200 - tw / 2, WIN_Y + 14, 0.85f, WIN_TXT, C2D_Color32(255, 255, 255, 255));
	if (btn <= 0.0f) return;
	float bw = 308 * CV, bh = 48 * CV, by = WIN_Y + WIN_H - bh - 10;
	C2D_Image bar = C2D_SpriteSheetGetImage(sheet, SPR_BAR_ON); /* p_t_waku_on, in front of the window (was hidden behind it) */
	C2D_DrawImageAt(bar, 200 - bw * btn / 2, by, 0.84f, NULL, bw * btn / bar.subtex->width, bh / bar.subtex->height);
	const char *label = btn_text[last ? 1 : 0];
	if (btn >= 1.0f && label[0]) {
		float lw = font_width(label, 0.6f);
		font_draw(label, 200 - lw / 2, by + (bh - font_height(0.6f)) / 2, 0.86f, 0.6f, C2D_Color32(255, 255, 255, 255));
	}
}

static void banner_draw(const char *text, float t)
{
	int k = (int)(t * 2.0f); /* 60 fps keys at 30 fps */
	k = k > 20 ? 20 : k;
	float cx = banner_x[k] * CV, cy = 240 * CV, sy = 0.1f * k;
	C2D_Image fade = C2D_SpriteSheetGetImage(win, B_FADE), mid = C2D_SpriteSheetGetImage(win, B_MID);
	float h = mid.subtex->height * sy * CV, y = cy - h / 2, mw = mid.subtex->width * 13 * CV, fw = fade.subtex->width * 2 * CV;
	if (h <= 0.0f) return;
	float vs = h / mid.subtex->height;
	C2D_DrawImageAt(mid, cx - mw / 2, y, 0.8f, NULL, mw / mid.subtex->width, vs);
	C2D_DrawImageAt(fade, cx - mw / 2 - fw, y, 0.8f, NULL, fw / fade.subtex->width, vs);
	C2D_DrawImageAtRotated(fade, cx + mw / 2 + fw / 2, cy, 0.8f, (float)M_PI, NULL, fw / fade.subtex->width, vs); /* mirrored end: a half turn */
	if (k < 20) return;
	float tw = font_width(text, 0.7f), th = font_height(0.7f);
	int lines = 1;
	for (const char *p = text; *p; p++) lines += *p == 10;
	font_draw(text, cx - tw / 2, cy - th * (1.0f + (lines - 1) * 1.1f) / 2, 0.85f, 0.7f, C2D_Color32(255, 255, 255, 255));
}

/* the page'th chr(12)-separated page of a message, into out */
static int page_of(const char *msg, int page, char *out, int n)
{
	int count = 0;
	const char *s = msg;
	for (int p = 0; p < page && s; p++) { s = strchr(s, 12); if (s) s++; }
	for (const char *q = msg; *q; q++) count += *q == 12;
	if (!s) s = "";
	const char *e = strchr(s, 12);
	int len = e ? (int)(e - s) : (int)strlen(s);
	snprintf(out, n, "%.*s", len < n - 1 ? len : n - 1, s);
	return count + 1;
}

static void sm_go(int msg) { sm.msg = msg; sm.page = 0; sm.t = 0; sm.typed = 0; sm.btn = 0; }
void ui_start_reset(int msg) { sm_go(msg); sm.end = n_start; }
void ui_start_tree(void) { sm_go(n_start); sm.end = n_start + 1; }
void ui_start_zl(void) { sm_go(n_start + 1); sm.end = n_start + 2; }
void ui_start_push(void) { sm_go(n_start + 2); sm.end = n_start + 3; }
void ui_start_dig(void) { sm_go(n_start + 3); sm.end = n_start + 4; }
void ui_start_sleep(void) { sm_go(n_start + 4); sm.end = n_start + 5; } /* after scene 0006 at the camp */
void ui_start_cook(void) { sm_go(n_start + 5); sm.end = n_start + 6; }     /* first time at the kitchen rock */
void ui_start_campfire(void) { sm_go(n_start + 6); sm.end = n_start + 7; } /* first time at the campfire */
void ui_start_cut(void) { sm_go(n_start + 7); sm.end = n_start + 8; }      /* Cutting Board minigame (MG_common text) */
void ui_start_grill(void) { sm_go(n_start + 8); sm.end = n_start + 9; }    /* Grilling minigame */
void ui_start_raft(void) { sm_go(n_start + 9); sm.end = n_start + 10; }    /* after scene 0007 at the suitcase */
void ui_start_carp(void) { sm_go(n_start + 10); sm.end = n_start + 11; }  /* building minigame */
void ui_start_cross(void) { sm_go(n_start + 11); sm.end = n_start + 12; } /* sea crossing */
bool ui_start_reading(void) { return sm.msg < sm.end; }

/* One frame of the start messages (A = a_pressed). Returns true while one is up. */
bool ui_start_update(bool a_pressed)
{
	if (sm.msg >= sm.end) return false;
	const char *m = msg_text(sm.msg);
	if (m[0] == 3) { /* got-item banner */
		if (sm.t == 0 && snd_get) sound_play(snd_get, CH_UI_SND, false, 1.0f);
		sm.t += 1.0f;
		if (a_pressed && sm.t >= 10.5f) { ui_sound(0); sm_go(sm.msg + 1); }
		return true;
	}
	char page[300];
	int pages = page_of(m, sm.page, page, sizeof(page)), len = strlen(page);
	if (sm.t == 0 && sm.page == 0 && snd_open) sound_play(snd_open, CH_UI_SND, false, 1.0f);
	sm.t += 1.0f;
	if (sm.t < 6.0f) return true; /* opening */
	if (sm.typed < len) {
		int before = (int)sm.typed;
		sm.typed += 1.0f; /* = subtitles: TYPE_SPEED 1.0 */
		bool visible = false;
		for (int i = before; i < (int)sm.typed && i < len; i++) if ((u8)page[i] > ' ') visible = true;
		if (visible && snd_tick && ((int)sm.t % 3 == 0)) sound_play(snd_tick, CH_UI_TXT, false, TICK_VOL);
		if (a_pressed) sm.typed = len; /* A finishes the page */
		return true;
	}
	if (sm.btn < 1.0f) { sm.btn += 1.0f / 5.0f; if (sm.btn > 1.0f) sm.btn = 1.0f; return true; }
	if (a_pressed) {
		ui_sound(0);
		if (sm.page + 1 < pages) { sm.page++; sm.typed = 0; sm.btn = 0; }
		else sm_go(sm.msg + 1);
	}
	return true;
}

void ui_start_draw(void)
{
	if (sm.msg >= sm.end) return;
	const char *m = msg_text(sm.msg);
	if (m[0] == 3) { banner_draw(m + 1, sm.t); return; }
	char page[300];
	int pages = page_of(m, sm.page, page, sizeof(page));
	float open = sm.page > 0 ? 1.0f : (sm.t / 6.0f > 1.0f ? 1.0f : sm.t / 6.0f);
	tutorial_draw(page, (int)sm.typed, open, sm.btn, sm.page + 1 >= pages);
}

/* A one-page tutorial shown whole (the tree-shaking one, over its minigame) */
void ui_tutorial(const char *text) { tutorial_draw(text, (int)strlen(text), 1.0f, 1.0f, true); }

/* The tutorial window's 9-slice, for other framed panels (the big map). */
void ui_window_box(float x, float y, float w, float h, float depth) { win_box(x, y, w, h, depth); }
