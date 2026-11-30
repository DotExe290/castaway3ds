/* Rain: the weather after scene 0005 (reference video 25:00 onwards). Sound WEATHER_RAIN01 (sound archive) looping,
 * the sky's rain set (table 0x802c31e0 entries 8-11, sky.c) and falling streaks of the game's rain texture
 * (Effect/ef_Cmn.bin TPL image 2 -> romfs:/ui/rain.t3x).
 * Stop: a new day rolls the weather (FUN_80034b9c -> FUN_800c7e90) and on this island (area 0) it is always clear, so
 * the rain ends when the day turns over (midnight, or sleeping through to morning).
 * shortcut: the Wii rains through its CzanEff particle system (TEB banks, not decoded); the streaks are drawn over the
 * top screen with a fixed count / speed read off the reference video. What sets the story rain after 0005 is not
 * traced (the chapter step does not write the weather); it starts when 0005 ends, as in the video. */
#include "common.h"
#include <stdlib.h>

#define DROPS    80
#define RAIN_CH  16
#define RAIN_VOL 0.5f
static C2D_SpriteSheet sheet;
static Sound *snd;
static bool on;
static int start_day;
static struct { float x, y, v, s; } drop[DROPS];

static void respawn(int i, bool anywhere)
{
	drop[i].x = rand() % 420 - 10;
	drop[i].y = anywhere ? rand() % 240 : -(rand() % 60) - 40;
	drop[i].s = 0.6f + (rand() % 100) / 100.0f; /* nearer drops: longer, faster, brighter */
	drop[i].v = 14.0f + 10.0f * drop[i].s;
}

void rain_set(bool r)
{
	on = r;
	sky_set_rain(r);
	if (r) {
		start_day = survival_day();
		if (!sheet && (sheet = C2D_SpriteSheetLoad("romfs:/ui/rain.t3x")))
			C3D_TexSetFilter(C2D_SpriteSheetGetImage(sheet, 0).tex, GPU_LINEAR, GPU_LINEAR);
		if (!snd) snd = sound_load("romfs:/snd/rain01.cdsp");
		for (int i = 0; i < DROPS; i++) respawn(i, true);
	}
	rain_sound();
}

bool rain_on(void) { return on; }

/* (Re)start the loop: scenes stop every channel, so play resumes it afterwards like the beach ambience. */
void rain_sound(void)
{
	if (on && snd) sound_play(snd, RAIN_CH, true, RAIN_VOL);
	else sound_stop(RAIN_CH);
}

/* Once a frame of play: a new day's weather roll clears it (area 0). */
void rain_tick(void)
{
	if (on && survival_day() != start_day) rain_set(false);
}

/* Over the top screen, inside its C2D scene. */
void rain_draw(void)
{
	if (!on || !sheet) return;
	C2D_Image im = C2D_SpriteSheetGetImage(sheet, 0);
	for (int i = 0; i < DROPS; i++) {
		drop[i].y += drop[i].v;
		drop[i].x -= drop[i].v * 0.08f; /* a little slant */
		if (drop[i].y > 250) respawn(i, false);
		C2D_ImageTint t;
		C2D_AlphaImageTint(&t, 0.25f + 0.35f * (drop[i].s - 0.6f));
		C2D_DrawImageAt(im, drop[i].x, drop[i].y, 0.98f, &t, 0.5f * drop[i].s, 1.4f * drop[i].s);
	}
}
