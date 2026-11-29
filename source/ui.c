/* Shared 2D pieces built from game art (romfs:/ui/common.t3x, tools/convert.py common_sheet()). */
#include "common.h"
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

/* Aidan's short item lines (CysChatMsg-style) in the dialogue banner on the touch screen. */
#define SAY_SECONDS 2.5f /* shortcut: on-screen time by eye; the Wii message timing is not traced */
static char msgs[MSG_COUNT][64];
#define START_MAX 8
static char start[START_MAX][256];
static int n_start;
static char tut_tree[256];
const char *ui_tree_tutorial(void) { return tut_tree; }
int ui_start_count(void) { return n_start; }
const char *ui_start_line(int i) { return start[i]; }
static int say_id = -1;
static float say_t;
void ui_say(int msg) { say_id = msg; say_t = SAY_SECONDS; }
static const char *say_text;
void ui_say_text(const char *t) { say_text = t; say_id = MSG_COUNT; say_t = SAY_SECONDS; } /* a 3DS line (no game text) */
void ui_say_draw(bool top) /* 3DS lines ("Game saved.") on the top screen, Aidan's lines on the bottom */
{
	if (say_id < 0 || say_t <= 0.0f || top != (say_id == MSG_COUNT)) return;
	say_t -= 1.0f / 30.0f;
	if (say_id == MSG_COUNT) ui_note(say_text, 40, 128);
	else ui_dialog(msgs[say_id], 0, 124, 0); /* speaker 0 = Aidan */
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
void ui_sand(float w, float h)
{
	C2D_Image img = C2D_SpriteSheetGetImage(sheet, SPR_SAND);
	for (float y = 0; y < h; y += img.subtex->height)
		for (float x = 0; x < w; x += img.subtex->width)
			C2D_DrawImageAt(img, x, y, 0.15f, NULL, 1.0f, 1.0f);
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
	font_draw(text, x + (320 - w) / 2, y + (104 - h) / 2, 0.6f, sc, C2D_Color32(255, 255, 255, 255));
}

void ui_dialog(const char *text, float x, float y, int speaker)
{
	C2D_Image top = C2D_SpriteSheetGetImage(sheet, SPR_BANNER_TOP);
	C2D_Image mid = C2D_SpriteSheetGetImage(sheet, SPR_BANNER_MID);
	C2D_Image bot = C2D_SpriteSheetGetImage(sheet, SPR_BANNER_BOTTOM);
	float sx = 320.0f / top.subtex->width;
	C2D_DrawImageAt(top, x, y, 0.5f, NULL, sx, 16.0f / top.subtex->height);
	C2D_DrawImageAt(mid, x, y + 16, 0.5f, NULL, sx, 72.0f / mid.subtex->height);
	C2D_DrawImageAt(bot, x, y + 88, 0.5f, NULL, sx, 16.0f / bot.subtex->height);
	font_draw(text, x + 16, y + 22, 0.6f, 0.7f, C2D_Color32(255, 255, 255, 255));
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
		C2D_DrawImageAt(plate, px, py, 0.7f, &tint, pw / plate.subtex->width, ph / plate.subtex->height);
		C2D_SetTintMode(C2D_TintSolid);
		font_draw(names[who + 2], px + PLATE_PAD * 0.25f, py + 1.0f, 0.75f, 0.6f, C2D_Color32(255, 255, 255, 255));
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
