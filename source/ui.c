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

bool ui_load(void)
{
	sheet = C2D_SpriteSheetLoad("romfs:/ui/common.t3x");
	FILE *f = fopen("romfs:/ui/names.txt", "r");
	if (!f) return false;
	for (int i = 0; i < MAX_NAMES && fgets(names[i], sizeof(names[i]), f); i++) names[i][strcspn(names[i], "\r\n")] = 0;
	fclose(f);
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
void ui_dialog(C2D_TextBuf buf, const char *text, float y, int speaker)
{
	C2D_Image top = C2D_SpriteSheetGetImage(sheet, SPR_BANNER_TOP);
	C2D_Image mid = C2D_SpriteSheetGetImage(sheet, SPR_BANNER_MID);
	C2D_Image bot = C2D_SpriteSheetGetImage(sheet, SPR_BANNER_BOTTOM);
	float sx = 320.0f / top.subtex->width;
	C2D_DrawImageAt(top, 0, y, 0.5f, NULL, sx, 16.0f / top.subtex->height);
	C2D_DrawImageAt(mid, 0, y + 16, 0.5f, NULL, sx, 72.0f / mid.subtex->height);
	C2D_DrawImageAt(bot, 0, y + 88, 0.5f, NULL, sx, 16.0f / bot.subtex->height);
	C2D_Text t;
	C2D_TextBufClear(buf);
	C2D_TextParse(&t, buf, text);
	C2D_TextOptimize(&t);
	C2D_DrawText(&t, C2D_WithColor, 16, y + 22, 0.6f, 0.55f, 0.55f, C2D_Color32(255, 255, 255, 255));
	int who = (speaker >= 0 && speaker < 15) ? speaker_map[speaker] : -1;
	if (who >= 0 && who + 2 < MAX_NAMES && names[who + 2][0]) {
		/* shortcut: plate art is the dialogue set's grey rounded bar (p_t_waku_on) multiplied by the speaker colour;
		 * the exact element FUN_800b9d94 resizes is not traced yet. */
		C2D_Text n;
		C2D_TextParse(&n, buf, names[who + 2]);
		C2D_TextOptimize(&n);
		float tw, th;
		C2D_TextGetDimensions(&n, 0.5f, 0.5f, &tw, &th);
		float pw = tw + PLATE_PAD * 0.5f, ph = th + 2.0f, px = 12.0f, py = y - ph * 0.5f;
		C2D_Image plate = C2D_SpriteSheetGetImage(sheet, SPR_PLATE);
		C2D_ImageTint tint;
		C2D_PlainImageTint(&tint, C2D_Color32(plate_rgb[who][0], plate_rgb[who][1], plate_rgb[who][2], 255), 1.0f);
		C2D_SetTintMode(C2D_TintMult);
		C2D_DrawImageAt(plate, px, py, 0.7f, &tint, pw / plate.subtex->width, ph / plate.subtex->height);
		C2D_SetTintMode(C2D_TintSolid);
		C2D_DrawText(&n, C2D_WithColor, px + PLATE_PAD * 0.25f, py + 1.0f, 0.75f, 0.5f, 0.5f, C2D_Color32(255, 255, 255, 255));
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
