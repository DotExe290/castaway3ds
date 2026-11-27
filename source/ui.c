/* Shared 2D pieces built from game art (romfs:/ui/common.t3x, tools/convert.py common_sheet()). */
#include "common.h"

enum { SPR_WATER0 = 0, WATER_FRAMES = 30, SPR_BANNER_MID = 30, SPR_BANNER_TOP = 31, SPR_BANNER_BOTTOM = 32 };
#define WATER_FPS   15.0f   /* ocean material keys: one frame per 4 ticks at 60 Hz (FUN_801ccee8) */
#define WATER_TILE  128.0f
/* 3DS menu sea colour under the caustic frames (design choice; the 7101 night ocean is near-black navy) */
#define SEA_COLOUR  C2D_Color32(0x0c, 0x3c, 0x78, 0xff)

static C2D_SpriteSheet sheet;

bool ui_load(void)
{
	sheet = C2D_SpriteSheetLoad("romfs:/ui/common.t3x");
	return sheet != NULL;
}

void ui_water(float t, float w, float h, float scale)
{
	C2D_DrawRectSolid(0, 0, 0.1f, w, h, SEA_COLOUR);
	C2D_Image img = C2D_SpriteSheetGetImage(sheet, SPR_WATER0 + (int)(t * WATER_FPS) % WATER_FRAMES);
	float tile = WATER_TILE * scale;
	for (float y = 0; y < h; y += tile)
		for (float x = 0; x < w; x += tile)
			C2D_DrawImageAt(img, x, y, 0.15f, NULL, scale, scale);
}

/* Dialogue banner (p_ber_serif01/02/03 stacked as in its CAE layout: caps 32 px, middle 64 px on the 640x480 canvas)
 * stretched across the touch screen, with the line drawn inside. */
void ui_dialog(C2D_TextBuf buf, const char *text, float y)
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
}
