/* Fire starting minigame (CMiniGameHiokosi / CMiniGameHiokosiTool), a paused touch-screen scene with its own music,
 * like the dig. Logic from main.dol:
 *   update FUN_800aa508 (state +0xeffc), per frame (dt = 1 / logic rate):
 *     timer +0xf000 += dt; hand timers +0xf02c / +0xf034 -= dt (floor 0)
 *     speed +0xf008 eases to the drive +0xf00c: up 2.0 / s (r2-0x6f00), down 4.0 / s (r2-0x6ed4), floor 0
 *     power +0xf010 += 0.9 (r2-0x6ed0) x drive x factor +0xf020, clamped 0..400 (r2-0x6eec)
 *   state 2 "Start fire." (drill): drive from the swipes (input FUN_800ace5c: each left / right swipe of a hand
 *     restarts that hand's 0.5 s timer (r2-0x6edc); both hands running 3.0, one 1.0, none -2.0); factor 0.8
 *     (FUN_800ac19c) or, bow drill, one hand at 3.0 / -2.0 (FUN_800ad5bc) with factor 1.5 (FUN_800ad054);
 *     no drive for 3 s (r2-0x6ee4) re-shows the prompt; power 400 -> state 3
 *   state 3 (the ember): after 1 s power / speed reset, factor 1.0, G02_FIRE_FAST loops (sound id 0x117) -> state 4
 *   state 4 "Fan flame.": each press restarts a 0.5 s timer, drive 3.0 while it runs else -2.0; power 400 ->
 *     G02_FIRE_FLARE_UP (0x116) and the fire burns (state 5)
 *   stick sound: STICK_A / STICK_B (bow: PUSH / PULL) at each half turn of the drill (FUN_800ac5f8, anim speed
 *     2 x speed); music B_M02_FIRE01 / B_M03_FIRE02.
 * 3DS presentation: the Wii shows 3D hands and drill; here the stick, board, tinder, smoke, ember and flames are the
 * minigame's own textures (romfs:/ui/fire.t3x, tools/convert.py fire_assets) on the touch screen, a swipe of the
 * stylus is one hand's motion gesture and a tap (or A) is a fan.
 * shortcut: the title / lit hold times and the drawn layout are read off the art, the failure states 6-8 are not
 * ported (B gives up instead). */
#include "common.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define POWER_MAX   400.0f
#define POWER_GAIN  0.9f
#define HAND_TIME   0.5f
#define IDLE_PROMPT 3.0f
#define TITLE_TIME  1.5f
#define LIT_TIME    2.5f
#define SWIPE_MIN   10       /* stylus pixels before a direction change counts as a new swipe */
#define BGM_CH      23
#define SFX_CH      22
#define LOOP_CH     15
enum { F_OFF, F_TITLE, F_DRILL, F_EMBER, F_BLOW, F_LIT };
enum { I_TITLE, I_ORDER1, I_ORDER2, I_STONE, I_BARK, I_STICK, I_STICK_END, I_LEAF, I_SMOKE, I_SMOKE2, I_GLOW, I_SPARK,
       I_GAUGE, I_FRAME, I_ICON, I_FIRE0 };
#define FIRE_FRAMES 24

static C2D_SpriteSheet art;
static Sound *bgm, *s_stick[2], *s_fast, *s_flare, *s_take;
static struct {
	int st, tool;            /* tool 0 Fire Starter (hand drill), 1 Fire Starter + (bow drill) */
	float t, last, hand[2], speed, drive, power, factor, phase, prompt;
	int half, dir, x0, xprev;
	bool touching;
} f;

bool fire_active(void) { return f.st != F_OFF; }

static Sound *load(const char *name)
{
	char p[48];
	snprintf(p, sizeof(p), "romfs:/snd/%s.cdsp", name);
	return sound_load(p);
}

bool fire_start(int tool)
{
	if (!(art = C2D_SpriteSheetLoad("romfs:/ui/fire.t3x"))) return false;
	for (size_t i = 0; i < C2D_SpriteSheetCount(art); i++) C3D_TexSetFilter(C2D_SpriteSheetGetImage(art, i).tex, GPU_LINEAR, GPU_LINEAR);
	memset(&f, 0, sizeof(f));
	f.st = F_TITLE; f.tool = tool;
	f.factor = tool ? 1.5f : 0.8f;
	s_stick[0] = load(tool ? "bow_push" : "fire_stick_a");
	s_stick[1] = load(tool ? "bow_pull" : "fire_stick_b");
	s_fast = load(tool ? "bow_fast" : "fire_fast");
	s_flare = load(tool ? "bow_flare" : "fire_flare");
	s_take = load(tool ? "bow_take" : "fire_take");
	bgm = sound_load(tool ? "romfs:/bgm/b_fire02.cpcm" : "romfs:/bgm/b_fire01.cpcm");
	if (bgm) sound_play(bgm, BGM_CH, true, 0.6f);
	return true;
}

static void end(void)
{
	sound_stop(BGM_CH); sound_stop(LOOP_CH);
	Sound **all[] = { &bgm, &s_stick[0], &s_stick[1], &s_fast, &s_flare, &s_take };
	for (unsigned i = 0; i < sizeof(all) / sizeof(all[0]); i++) if (*all[i]) { sound_free(*all[i]); *all[i] = NULL; }
	C2D_SpriteSheetFree(art); art = NULL;
	f.st = F_OFF;
}

static void sfx(Sound *s) { if (s) sound_play(s, SFX_CH, false, 1.0f); }

/* Stylus swipes: a direction change after SWIPE_MIN pixels is one gesture (8 = left, 9 = right in the Wii input). */
static int swipe(u32 down, u32 held)
{
	if (!(held & KEY_TOUCH)) { f.touching = false; return -1; }
	touchPosition tp;
	hidTouchRead(&tp);
	int x = tp.px, g = -1;
	if (!f.touching || (down & KEY_TOUCH)) { f.touching = true; f.x0 = f.xprev = x; f.dir = 0; return -1; }
	int d = x > f.xprev ? 1 : x < f.xprev ? -1 : 0;
	if (d && d != f.dir && abs(f.xprev - f.x0) >= SWIPE_MIN) { g = f.dir > 0 ? 1 : 0; f.x0 = f.xprev; }
	if (d && d != f.dir) f.dir = d;
	if (abs(x - f.x0) >= SWIPE_MIN * 3 && f.dir) { g = f.dir > 0 ? 1 : 0; f.x0 = x; } /* long one-way strokes count too */
	f.xprev = x;
	return g;
}

int fire_update(u32 down, u32 held)
{
	if (f.st == F_OFF) return FIRE_EV_NONE;
	const float dt = 1.0f / 30.0f;
	if ((down & KEY_B) && f.st != F_LIT) { end(); return FIRE_EV_QUIT; }
	f.t += dt;
	for (int h = 0; h < 2; h++) if ((f.hand[h] -= dt) < 0.0f) f.hand[h] = 0.0f;
	if (f.prompt > 0.0f) f.prompt -= dt;
	switch (f.st) {
	case F_TITLE:
		if (f.t >= TITLE_TIME) { f.st = F_DRILL; f.t = f.last = 0.0f; f.prompt = TITLE_TIME; }
		break;
	case F_DRILL: {
		int g = swipe(down, held);
#ifdef AUTOSTART_FIRE_AUTO /* debug: a swipe every 0.2 s, alternating */
		{ static int k; if (++k % 6 == 0) g = (k / 6) & 1; }
#endif
		if (g >= 0) f.hand[f.tool ? 0 : g] = HAND_TIME;
		int n = (f.hand[0] > 0.0f) + (f.hand[1] > 0.0f);
		f.drive = f.tool ? (n ? 3.0f : -2.0f) : n == 2 ? 3.0f : n == 1 ? 1.0f : -2.0f;
		if (f.drive > 0.0f) f.last = f.t;
		if (f.t - f.last > IDLE_PROMPT) { f.last = f.t; f.prompt = TITLE_TIME; }
		break;
	}
	case F_EMBER:
		f.drive = -2.0f;
		if (f.t > 1.0f) {
			f.st = F_BLOW; f.t = f.last = 0.0f;
			f.speed = f.drive = f.power = 0.0f; f.factor = 1.0f; f.prompt = TITLE_TIME;
			if (s_fast) sound_play(s_fast, LOOP_CH, true, 1.0f);
		}
		break;
	case F_BLOW:
		if ((down & (KEY_A | KEY_TOUCH))) f.hand[0] = HAND_TIME;
#ifdef AUTOSTART_FIRE_AUTO
		{ static int k; if (++k % 9 == 0) f.hand[0] = HAND_TIME; }
#endif
		f.drive = f.hand[0] > 0.0f ? 3.0f : -2.0f;
		break;
	case F_LIT:
		if (f.t >= LIT_TIME) { sfx(s_take); end(); return FIRE_EV_LIT; }
		return FIRE_EV_NONE;
	}
	if (f.st == F_TITLE) return FIRE_EV_NONE;
	/* speed eases to the drive; the drill turns at 2 x speed and clicks at each half turn */
	if (f.speed < f.drive) { f.speed += 2.0f * dt; if (f.speed > f.drive) f.speed = f.drive; }
	else { f.speed -= 4.0f * dt; if (f.speed < f.drive) f.speed = f.drive; if (f.speed < 0.0f) f.speed = 0.0f; }
	if (f.st == F_DRILL) {
		f.phase += 2.0f * f.speed * dt;
		int half = (int)(f.phase * 2.0f);
		if (half != f.half) { sfx(s_stick[half & 1]); f.half = half; }
	}
	f.power += POWER_GAIN * f.drive * f.factor;
	if (f.power > POWER_MAX) f.power = POWER_MAX;
	if (f.power < 0.0f) f.power = 0.0f;
	if (f.power >= POWER_MAX) {
		if (f.st == F_DRILL) { f.st = F_EMBER; f.t = 0.0f; }
		else if (f.st == F_BLOW) { sound_stop(LOOP_CH); sfx(s_flare); f.st = F_LIT; f.t = 0.0f; }
	}
	return FIRE_EV_NONE;
}

static void img(int i, float x, float y, float sx, float sy, float a)
{
	C2D_ImageTint t;
	C2D_AlphaImageTint(&t, a);
	C2D_DrawImageAt(C2D_SpriteSheetGetImage(art, i), x, y, 0.5f, &t, sx, sy);
}
static void img_c(int i, float cx, float cy, float s, float a) /* centred */
{
	C2D_Image im = C2D_SpriteSheetGetImage(art, i);
	img(i, cx - im.subtex->width * s / 2, cy - im.subtex->height * s / 2, s, s, a);
}

void fire_draw(void)
{
	if (f.st == F_OFF) return;
	const float tipx = 150.0f, tipy = 160.0f;
	C2D_Image st = C2D_SpriteSheetGetImage(art, I_STONE);
	img(I_STONE, 0, 0, 320.0f / st.subtex->width, 240.0f / st.subtex->height, 1.0f);
	C2D_Image bk = C2D_SpriteSheetGetImage(art, I_STICK_END);
	img(I_STICK_END, 10, tipy - 6, 270.0f / bk.subtex->width, 40.0f / bk.subtex->height, 1.0f); /* the fireboard (wood grain) */
	img_c(I_LEAF, tipx, tipy + 2, 0.55f, 1.0f);                                         /* tinder */
	if (f.st == F_TITLE || f.st == F_DRILL) {                                            /* the drill, turning */
		C2D_Image sk = C2D_SpriteSheetGetImage(art, I_BARK); /* TPL 1 is the dark one: the drill is the light bark */
		img(I_BARK, tipx - 12, 8, 24.0f / sk.subtex->width, (tipy - 8) / sk.subtex->height, 1.0f);
		float sp = fmodf(f.phase * 2.0f, 1.0f);               /* the turning: a shade band rolling round the stick */
		u32 dk = C2D_Color32(0, 0, 0, 110), cl = C2D_Color32(0, 0, 0, 0);
		C2D_DrawRectangle(tipx - 12 + sp * 18, 8, 0.53f, 6, tipy - 8, cl, dk, cl, dk);
		C2D_DrawRectangle(tipx - 12, 8, 0.53f, 5, tipy - 8, dk, cl, dk, cl);
		C2D_DrawRectangle(tipx + 7, 8, 0.53f, 5, tipy - 8, cl, dk, cl, dk);
		float a = f.power / POWER_MAX;                                                    /* smoke (FUN_800acb78: power / 400) */
		for (int k = 0; k < 3; k++) {
			float p = fmodf(f.t * 0.6f + k / 3.0f, 1.0f);
			img_c(k & 1 ? I_SMOKE2 : I_SMOKE, tipx + 14 + p * 30, tipy - 10 - p * 70, 0.25f + 0.25f * p, a * (1.0f - p));
		}
	}
	C2D_Flush(); /* glow, sparks and flames are black-backed: added onto the scene */
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE, GPU_SRC_ALPHA, GPU_ONE);
	if (f.st == F_EMBER || f.st == F_BLOW) {
		float k = f.st == F_BLOW ? f.power / POWER_MAX : 0.3f;
		img_c(I_GLOW, tipx, tipy, 0.35f + 0.5f * k + 0.05f * sinf(f.t * 12.0f), 0.7f + 0.3f * k);
		if (f.hand[0] > 0.0f) img_c(I_SPARK, tipx, tipy - 6, 0.6f + k * 0.6f, k);
	}
	if (f.st == F_LIT) img_c(I_FIRE0 + (int)(f.t * 15.0f) % FIRE_FRAMES, tipx, tipy - 40, 2.0f, 1.0f);
	C2D_Flush();
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
	/* power gauge (G_POWAER_G_WAKU frame, G01 fill, I_FIRE icon) */
	C2D_Image fr = C2D_SpriteSheetGetImage(art, I_FRAME), gf = C2D_SpriteSheetGetImage(art, I_GAUGE);
	float gs = 180.0f / fr.subtex->height, gx = 292.0f, gy = 40.0f, fill = f.power / POWER_MAX;
	if (f.st == F_LIT) fill = 1.0f;
	float fh = 170.0f * fill;
	img(I_GAUGE, gx + 2, gy + 175 - fh, 8.0f * gs / gf.subtex->width * 1.2f, fh / gf.subtex->height, 1.0f);
	img(I_FRAME, gx - 2, gy, gs, gs, 1.0f);
	img_c(I_ICON, gx + 6, gy - 14, 0.7f, 1.0f);
	if (f.st == F_TITLE) img_c(I_TITLE, 160, 34, 0.6f, 1.0f);
	else if ((f.st == F_DRILL || f.st == F_BLOW) && f.prompt > 0.0f) img_c(f.st == F_DRILL ? I_ORDER1 : I_ORDER2, 140, 214, 0.8f, 1.0f);
}
