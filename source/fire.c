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
/* shortcut: the camera model holds no field of view; this frames the board, drill and fan on the 320 x 240 screen */
#define FIRE_FOVY   36.0f
enum { F_OFF, F_TITLE, F_DRILL, F_EMBER, F_BLOW, F_LIT };
enum { I_TITLE, I_ORDER1, I_ORDER2, I_STONE, I_BARK, I_STICK, I_STICK_END, I_LEAF, I_SMOKE, I_SMOKE2, I_GLOW, I_SPARK,
       I_GAUGE, I_FRAME, I_ICON, I_FIRE0 };
#define FIRE_FRAMES 24

static C2D_SpriteSheet art;
enum { M_BOARD, M_FIRE, M_SEED, M_FLOOR, M_HANDS, M_FAN, M_SMOKE1, M_SMOKE2, M_SOOT, M_STICK, M_FLARE, M_COUNT };
enum { A_FIRE, A_HANDS, A_FAN, A_STICK, A_COUNT };
static const char *const mdl_name[M_COUNT] = { "board", "fire", "seed", "floor", "hands", "fan", "smoke1", "smoke2", "soot", "stick", "flare" };
static const char *const anim_name[A_COUNT] = { "fire", "hands", "fan", "stick" };
static Skel *mdl[M_COUNT];
static Anim *anim[A_COUNT];
static float cam[6];
static Sound *bgm, *s_stick[2], *s_fast, *s_flare, *s_take;
static struct {
	int st, tool;            /* tool 0 Fire Starter (hand drill), 1 Fire Starter + (bow drill) */
	float t, last, hand[2], speed, drive, power, peak, factor, anim_t, fan_t, prompt;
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
	char p[48], t[48];
	for (int i = 0; i < M_COUNT; i++) {
		snprintf(p, sizeof(p), "romfs:/mg/fire/%s.cskn", mdl_name[i]);
		snprintf(t, sizeof(t), "romfs:/mg/fire/%s", mdl_name[i]);
		if ((mdl[i] = skel_load(p, t))) skel_pose(mdl[i], NULL, 0, false);
	}
	for (int i = 0; i < A_COUNT; i++) {
		snprintf(p, sizeof(p), "romfs:/mg/fire/%s.canm", anim_name[i]);
		anim[i] = anim_load(p);
	}
	size_t n;
	u8 *c = read_file("romfs:/mg/fire/cam.bin", &n);
	if (c && n >= sizeof(cam)) memcpy(cam, c, sizeof(cam));
	free(c);
	if (bgm) sound_play(bgm, BGM_CH, true, 0.6f);
	return true;
}

static void end(void)
{
	sound_stop(BGM_CH); sound_stop(LOOP_CH);
	Sound **all[] = { &bgm, &s_stick[0], &s_stick[1], &s_fast, &s_flare, &s_take };
	for (unsigned i = 0; i < sizeof(all) / sizeof(all[0]); i++) if (*all[i]) { sound_free(*all[i]); *all[i] = NULL; }
	C2D_SpriteSheetFree(art); art = NULL;
	for (int i = 0; i < M_COUNT; i++) { skel_free(mdl[i]); mdl[i] = NULL; }
	for (int i = 0; i < A_COUNT; i++) { anim_free(anim[i]); anim[i] = NULL; }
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
		f.anim_t += 2.0f * f.speed * dt; /* hands / drill clips at 2 x speed (FUN_800ac5f8 -> vtable +0x60) */
		float len = anim[A_STICK] ? anim_length(anim[A_STICK]) : 0.67f;
		int half = (int)(f.anim_t / len * 2.0f);
		if (half != f.half) { sfx(s_stick[half & 1]); f.half = half; }
	}
	f.power += POWER_GAIN * f.drive * f.factor;
	if (f.power > POWER_MAX) f.power = POWER_MAX;
	if (f.power < 0.0f) f.power = 0.0f;
	if (f.power > f.peak) f.peak = f.power; /* +0xf014 */
	if (f.st == F_BLOW && f.hand[0] > 0.0f) f.fan_t += dt; /* the leaf fan waves while fanning */
	if (f.power >= POWER_MAX) {
		if (f.st == F_DRILL) { f.st = F_EMBER; f.t = 0.0f; }
		else if (f.st == F_BLOW) { sound_stop(LOOP_CH); sfx(s_flare); f.st = F_LIT; f.t = 0.0f; }
	}
	return FIRE_EV_NONE;
}

static void img_c(int i, float cx, float cy, float s, float a) /* 2D overlay image, centred */
{
	C2D_Image im = C2D_SpriteSheetGetImage(art, i);
	C2D_ImageTint t;
	C2D_AlphaImageTint(&t, a);
	C2D_DrawImageAt(im, cx - im.subtex->width * s / 2, cy - im.subtex->height * s / 2, 0.5f, &t, s, s);
}
static void img(int i, float x, float y, float sx, float sy)
{
	C2D_DrawImageAt(C2D_SpriteSheetGetImage(art, i), x, y, 0.5f, NULL, sx, sy);
}

/* The minigame's own 3D scene on the touch screen, seen from its camera (cam.bin: Camera01 -> Camera01.Target) with
 * FIRE_FOVY. Draw before the C2D overlay; leaves the target to C2D. */
void fire_draw3d(C3D_RenderTarget *target)
{
	if (f.st == F_OFF) return;
	C3D_Mtx proj, view, mv;
	Mtx_PerspTilt(&proj, C3D_AngleFromDegrees(FIRE_FOVY), C3D_AspectRatioBot, 2.0f, 1000.0f, false);
	Mtx_LookAt(&view, FVec3_New(cam[0], cam[1], cam[2]), FVec3_New(cam[3], cam[4], cam[5]), FVec3_New(0, 1, 0), false);
	C3D_FrameDrawOn(target);
	render_begin3d(&proj);
	render_set_light((const float[3]){ 1.0f, 1.0f, 1.0f });
	bool drill = f.st == F_TITLE || f.st == F_DRILL || f.st == F_EMBER;
	float pw = f.power / POWER_MAX, peak = f.peak / POWER_MAX;
	#define DRAW(i, a) do { if (mdl[i] && (a) > 0.0f) { render_set_alpha(a); render_mesh(skel_mesh(mdl[i]), &view); } } while (0)
	DRAW(M_FLOOR, 1.0f);
	DRAW(M_BOARD, 1.0f);
	DRAW(M_SOOT, f.st >= F_EMBER ? 1.0f : peak);                   /* the scorch grows with the best power so far */
	if (f.st >= F_EMBER) DRAW(M_SEED, 1.0f);                         /* the ember in the tinder */
	if (drill) {
		if (mdl[M_HANDS]) skel_pose(mdl[M_HANDS], anim[A_HANDS], f.anim_t, true);
		if (mdl[M_STICK]) skel_pose(mdl[M_STICK], anim[A_STICK], f.anim_t, true);
		DRAW(M_STICK, 1.0f);
		DRAW(M_HANDS, 1.0f);
	}
	if (f.st == F_BLOW) {
		if (mdl[M_FAN]) skel_pose(mdl[M_FAN], anim[A_FAN], f.fan_t, true);
		DRAW(M_FAN, 1.0f);
	}
	if (f.st == F_LIT && mdl[M_FIRE]) {
		skel_pose(mdl[M_FIRE], anim[A_FIRE], f.t, true);
		Mesh *m = (Mesh *)skel_mesh(mdl[M_FIRE]);
		if (m->nbatch) m->batch[0].tex = (u32)(f.t * 30.0f) % (m->ntex ? m->ntex : 1); /* fireloopA_00..47 */
		DRAW(M_FIRE, 1.0f);
	}
	/* see-through layers last */
	if (f.st == F_DRILL || f.st == F_BLOW) { DRAW(M_SMOKE1, pw); DRAW(M_SMOKE2, pw * 0.6f); }
	if (f.st == F_EMBER) DRAW(M_FLARE, 1.0f - f.t);
	if (f.st == F_LIT) DRAW(M_FLARE, f.t < 1.0f ? 1.0f - f.t : 0.0f);
	#undef DRAW
	render_set_alpha(1.0f);
	(void)mv;
}

/* 2D overlay on top of the 3D scene: title, the order, the power gauge (G_POWAER_G_WAKU frame, G01 fill, I_FIRE) */
void fire_draw(void)
{
	if (f.st == F_OFF) return;
	C2D_Image fr = C2D_SpriteSheetGetImage(art, I_FRAME), gf = C2D_SpriteSheetGetImage(art, I_GAUGE);
	float gs = 180.0f / fr.subtex->height, gx = 292.0f, gy = 40.0f, fill = f.st == F_LIT ? 1.0f : f.power / POWER_MAX;
	float fh = 170.0f * fill;
	if (fh > 0.5f) img(I_GAUGE, gx + 2, gy + 175 - fh, 8.0f * gs / gf.subtex->width * 1.2f, fh / gf.subtex->height);
	img(I_FRAME, gx - 2, gy, gs, gs);
	img_c(I_ICON, gx + 6, gy - 14, 0.7f, 1.0f);
	if (f.st == F_TITLE) img_c(I_TITLE, 160, 34, 0.6f, 1.0f);
	else if ((f.st == F_DRILL || f.st == F_BLOW) && f.prompt > 0.0f) img_c(f.st == F_DRILL ? I_ORDER1 : I_ORDER2, 140, 214, 0.8f, 1.0f);
}
