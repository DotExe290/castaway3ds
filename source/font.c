/* The game's own text font (Game2D/ENG/Cmn2D.bin group 0: 224 white IA4 glyphs, 20x20, chars 0x20..0xFF; tools/convert.py
 * font_assets) drawn as tinted sprites, as CysFont does. Strings are Latin-1 bytes; '\n' starts a new line. */
#include "common.h"
#include <stdlib.h>
#include <string.h>

#define GLYPH_H   20.0f
#define FIRST     0x20
#define COUNT     224
#define SPACING   1.0f  /* shortcut: 1 px between glyphs at scale 1, by eye; CysFont's own kerning not traced */
#define LINE_GAP  1.1f  /* line height in glyph heights */
/* Game text highlight (#cf ... #cz, written as bytes 1 / 2 by tools/convert.py), e.g. "You got a bag!".
 * shortcut: green picked by eye to match the original's highlighted words; the exact colour is not traced. */
#define HIGHLIGHT C2D_Color32(0x7c, 0xe8, 0x50, 255)

static C2D_SpriteSheet sheet;
static u8 wid[COUNT][2]; /* left ink column, ink width */
static u8 drop[COUNT];   /* px to lower descender letters (g j p q y Q), which the glyph cells hold lifted */

bool font_load(void)
{
	size_t n;
	u8 *d = read_file("romfs:/ui/font.wid", &n);
	sheet = C2D_SpriteSheetLoad("romfs:/ui/font.t3x");
	if (!d || n != sizeof(wid) + sizeof(drop) || !sheet) { free(d); return false; }
	memcpy(wid, d, sizeof(wid));
	memcpy(drop, d + sizeof(wid), sizeof(drop));
	free(d);
	for (size_t i = 0; i < C2D_SpriteSheetCount(sheet); i++)
		C3D_TexSetFilter(C2D_SpriteSheetGetImage(sheet, i).tex, GPU_LINEAR, GPU_LINEAR);
	return true;
}

static float advance(u8 c, float scale) { return c >= FIRST ? (wid[c - FIRST][1] + SPACING) * scale : 0.0f; }

/* Width of the longest line */
float font_width(const char *s, float scale)
{
	float w = 0, best = 0;
	for (; *s; s++) {
		if (*s == '\n') { w = 0; continue; }
		w += advance((u8)*s, scale);
		if (w > best) best = w;
	}
	return best;
}

float font_height(float scale) { return GLYPH_H * scale; }

void font_draw(const char *s, float x, float y, float depth, float scale, u32 color)
{
	C2D_ImageTint t, hi;
	C2D_PlainImageTint(&t, color, 1.0f);
	C2D_PlainImageTint(&hi, HIGHLIGHT, 1.0f);
	const C2D_ImageTint *cur = &t;
	C2D_SetTintMode(C2D_TintMult); /* keep the glyphs' own shading, coloured */
	for (float cx = x; *s; s++) {
		u8 c = (u8)*s;
		if (c == 1 || c == 2) { cur = c == 1 ? &hi : &t; continue; }
		if (c == '\n') { cx = x; y += GLYPH_H * LINE_GAP * scale; continue; }
		if (c < FIRST) continue;
		if (c != ' ') C2D_DrawImageAt(C2D_SpriteSheetGetImage(sheet, c - FIRST), cx - wid[c - FIRST][0] * scale, y + drop[c - FIRST] * scale, depth, cur, scale, scale);
		cx += advance(c, scale);
	}
	C2D_SetTintMode(C2D_TintSolid);
}
