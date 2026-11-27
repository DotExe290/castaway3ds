/* Shared 2D pieces built from game art (romfs:/ui/common.t3x, tools/convert.py common_sheet()). */
#include "common.h"

enum { SPR_SAND = 0, SPR_BANNER_MID = 1, SPR_BANNER_TOP = 2, SPR_BANNER_BOTTOM = 3 };

static C2D_SpriteSheet sheet;

bool ui_load(void)
{
	sheet = C2D_SpriteSheetLoad("romfs:/ui/common.t3x");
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
