/* Cutting Board minigame (CMiniGameCook00, vtable 0x802f46dc; gauge CMgGageCook00 vtable 0x802f4f08), a paused
 * touch-screen scene with its own music like the fire starting. Logic from main.dol:
 *   init FUN_80121bdc: per ingredient a gauge size (0 / 1 / 2 = 250 / 350 / 500 wide) by item kind (switch below);
 *     single player: 5 cut markers (+0x74, ctor FUN_8013f768), sweep time 4.0 s (+0x34 = r2-0x5548).
 *   gauge FUN_801401e4 / FUN_8013fd84: markers at start + len / 6 * (i + 1) (start / len tables 0x802da2c0 /
 *     0x802da2cc: 195/250, 145/350, 70/500 canvas px); the cursor runs from start + len down to start over 4 s.
 *   update FUN_80122408: a swing (FUN_80124358, the Wii Remote motion) while the knife is free rates the cut
 *     (FUN_80140658): the cursor within 5.0 px (r2-0x5520) of an uncut marker = 2 points + G20_COOKING_CUT_OK,
 *     else -1 point + G20_COOKING_CUT_MISS; the knife swings for 0.767 s (r2-0x5a78, FUN_801244b8), then the
 *     picture is cut at the cursor (FUN_80124794) and the pieces on one side move 10 px (FUN_801248ac); 0.2 s
 *     (r2-0x5aa8) before the next swing. The sweep over -> the next ingredient; after the last, "Completed".
 *   stars FUN_80122408 (flag 9): score < 1 -> 1, else 5 - i for the first i with table[(n - 1) * 5 + i] <= score
 *     (0x802d9508: 9 7 5 3 0 / 18 14 10 6 0 / 27 21 15 9 0 / 36 28 20 12 0).
 *   knife FUN_801244b8 / FUN_801c011c: the knife stands where the cursor's screen x meets the plane y = 5.5.
 *   result (cooking_completion, FUN_800d99dc): the dish model (cook/Cooking_NNN) on the leaf L_001 seen from
 *     mg_cookcomp_cam, the dish name in the result_data box and 5 stars (G_C_STAR on / off).
 * 3DS presentation: the 640 x 480 canvas is the touch screen at half size; a swipe of the stylus across the
 * screen is one swing; the Wii's own board model, knife, ingredient pictures, gauge art and banners.
 * shortcut: the camera's field of view is not in the model (FIRE_FOVY-style by eye); the title / Completed hold
 * times by eye; missed cuts are straight (the Wii tilts them by a random 2.5-5 degrees); seasonings, Oil and Water
 * are not put on the board (they have no picture), which keeps n within the 4-row star table. */
#include "common.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MARKERS    5
#define SWEEP_TIME 4.0f   /* r2-0x5548 */
#define HIT_RANGE  5.0f   /* r2-0x5520 */
#define KNIFE_ANIM 0.767f /* r2-0x5a78: knife_cut01, 46 frames */
/* 3DS (user): the Wii's 0.767 s knife + 0.2 s rest left no time to hit markers 0.67 s apart; the knife now plays
 * its swing in KNIFE_TIME and the cut lands where the cursor was at the swipe */
#define KNIFE_TIME 0.35f /* 0.15 s squeezed the swing into ~4 frames (user: it glitches down) */
#define CUT_REST   0.05f
#define CUT_SPREAD 10.0f  /* r2-0x5a68 */
#define KNIFE_Y    5.5f   /* plane 0x802d9538 */
#define TITLE_TIME 1.5f
#define DONE_TIME  1.5f
#define SWIPE_MIN  20     /* stylus pixels for one swing */
#define COOK_FOVY  36.0f
#define BGM_CH 23
#define SFX_CH 22
#define MAX_ING 5
#define MAX_PIECES (MARKERS * 3 + 2)
enum { C_OFF, C_TITLE, C_CUT, C_DONE, C_RESULT };
enum { I_TITLE, I_ORDER, I_DONE, I_START, I_BAR_L, I_BAR_M, I_BAR_R, I_CURSOR, I_MARK, I_FLASH };
static const float g_start[3] = { 195.0f, 145.0f, 70.0f }, g_len[3] = { 250.0f, 350.0f, 500.0f }; /* 0x802da2c0 / 2cc */
static const u8 star_tab[4][5] = { { 9, 7, 5, 3, 0 }, { 18, 14, 10, 6, 0 }, { 27, 21, 15, 9, 0 }, { 36, 28, 20, 12, 0 } };

static struct {
	int st, n, cur, score, stars, dish;
	int kind[MAX_ING], size[MAX_ING];
	float t, sweep, knife, rest, flash, cur_x, swing_x;
	bool cut[MARKERS], swiped, touching;
	int ty0, tx0;
	struct { float x0, x1, dx; } pc[MAX_PIECES];
	int npc;
} c;
static C2D_SpriteSheet art, pic, res;
static Skel *board, *knife, *leaf, *dish;
static float comp_cam[6];
static Anim *knife_anim;
static Sound *bgm, *s_ok, *s_miss;
static float cam[6], gauge[3][5];

/* FUN_80121bdc: the gauge size for an ingredient kind */
static int gauge_size(int k)
{
	if (k == 0x127 || k == 0x12e || k == 0x13f || k == 0x140) return 2;
	if (k > 0x126) {
		if (k == 0x135 || k == 0x13e || k == 0x128 || k == 0x129 || k == 300 || k == 0x132 || k == 0x139 || k == 0x13a) return 1;
		return 0;
	}
	if (k == 0x84 || (k >= 0x7f && k <= 0x81) || k == 0x8b || k == 0x8c || k == 0x8e || k == 0x125 || k == 0x126) return 1;
	return 0;
}

bool cook00_active(void) { return c.st != C_OFF; }
int cook00_stars(void) { return c.stars; }

static void piece_reset(void) { c.npc = 1; c.pc[0].x0 = 0; c.pc[0].x1 = 320; c.pc[0].dx = 0; }

static bool load_pic(void)
{
	if (pic) { C2D_SpriteSheetFree(pic); pic = NULL; }
	char p[40];
	snprintf(p, sizeof(p), "romfs:/mg/cook/k%d.t3x", c.kind[c.cur]);
	pic = C2D_SpriteSheetLoad(p);
	if (pic) C3D_TexSetFilter(C2D_SpriteSheetGetImage(pic, 0).tex, GPU_LINEAR, GPU_LINEAR);
	return pic != NULL;
}

static void next_ingredient(void)
{
	c.sweep = 0; c.knife = 0; c.rest = 0;
	memset(c.cut, 0, sizeof(c.cut));
	piece_reset();
	load_pic();
}

/* kinds: the chosen ingredients (seasonings / Oil / Water skipped: nothing to cut). */
bool cook00_start(const int *kinds, int n, int dish_kind)
{
	memset(&c, 0, sizeof(c));
	c.dish = dish_kind;
	for (int i = 0; i < n && c.n < MAX_ING; i++) {
		int k = kinds[i];
		if (item_category(k) == 7 || k == 0x5b || k == 0x144) continue;
		c.kind[c.n] = k; c.size[c.n] = gauge_size(k); c.n++;
	}
	if (!c.n) { c.stars = 1; return false; }
	if (!(art = C2D_SpriteSheetLoad("romfs:/ui/cook00.t3x"))) return false;
	for (size_t i = 0; i < C2D_SpriteSheetCount(art); i++) C3D_TexSetFilter(C2D_SpriteSheetGetImage(art, i).tex, GPU_LINEAR, GPU_LINEAR);
	size_t sz;
	u8 *d = read_file("romfs:/mg/cook00/cam.bin", &sz);
	if (d && sz >= sizeof(cam)) memcpy(cam, d, sizeof(cam));
	free(d);
	d = read_file("romfs:/mg/cook00/gauge.bin", &sz);
	if (d && sz >= sizeof(gauge)) memcpy(gauge, d, sizeof(gauge));
	free(d);
	if ((board = skel_load("romfs:/mg/cook00/board.cskn", "romfs:/mg/cook00/board"))) skel_pose(board, NULL, 0, false);
	if ((knife = skel_load("romfs:/mg/cook00/knife.cskn", "romfs:/mg/cook00/knife"))) skel_pose(knife, NULL, 0, false);
	knife_anim = anim_load("romfs:/mg/cook00/knife_cut.canm");
	s_ok = sound_load("romfs:/snd/cut_ok.cdsp");
	s_miss = sound_load("romfs:/snd/cut_miss.cdsp");
	if ((bgm = sound_load("romfs:/bgm/b_cook20.cpcm"))) sound_play(bgm, BGM_CH, true, 0.6f);
	c.st = C_TITLE;
	next_ingredient();
	return true;
}

static void end(void)
{
	sound_stop(BGM_CH);
	Sound **all[] = { &bgm, &s_ok, &s_miss };
	for (unsigned i = 0; i < 3; i++) if (*all[i]) { sound_free(*all[i]); *all[i] = NULL; }
	if (art) C2D_SpriteSheetFree(art);
	if (pic) C2D_SpriteSheetFree(pic);
	if (res) C2D_SpriteSheetFree(res);
	art = pic = res = NULL;
	skel_free(board); skel_free(knife); skel_free(leaf); skel_free(dish); anim_free(knife_anim);
	board = knife = leaf = dish = NULL; knife_anim = NULL;
	c.st = C_OFF;
}

/* one stroke of the stylus = one swing */
static bool swing(u32 held)
{
	if (!(held & KEY_TOUCH)) { c.touching = false; return false; }
	touchPosition tp;
	hidTouchRead(&tp);
	if (!c.touching) { c.touching = true; c.swiped = false; c.tx0 = tp.px; c.ty0 = tp.py; return false; }
	if (!c.swiped && (abs(tp.py - c.ty0) >= SWIPE_MIN || abs(tp.px - c.tx0) >= SWIPE_MIN)) { c.swiped = true; return true; }
	return false;
}

/* FUN_80124794 / FUN_801248ac: cut the picture at canvas x and move the pieces past it */
static void cut_at(float canvas_x)
{
	float x = canvas_x / 2.0f;
	for (int i = 0; i < c.npc; i++) {
		float l = c.pc[i].x0 + c.pc[i].dx, r = c.pc[i].x1 + c.pc[i].dx;
		if (x > l && x < r && c.npc < MAX_PIECES) {
			c.pc[c.npc] = c.pc[i];
			c.pc[c.npc].x0 = x - c.pc[i].dx;
			c.pc[i].x1 = x - c.pc[i].dx;
			c.npc++;
			break;
		}
	}
	for (int i = 0; i < c.npc; i++) if (c.pc[i].x0 + c.pc[i].dx >= x) c.pc[i].dx += CUT_SPREAD / 2.0f;
}

static void result_start(void)
{
	c.st = C_RESULT; c.t = 0;
	if (pic) { C2D_SpriteSheetFree(pic); pic = NULL; }
	skel_free(board); skel_free(knife); board = knife = NULL;
	size_t sz;
	u8 *d = read_file("romfs:/mg/cook00/comp_cam.bin", &sz);
	if (d && sz >= sizeof(comp_cam)) memcpy(comp_cam, d, sizeof(comp_cam));
	free(d);
	if ((leaf = skel_load("romfs:/mg/cook00/leaf.cskn", "romfs:/mg/cook00/leaf"))) skel_pose(leaf, NULL, 0, false);
	char p[40], t[40];
	snprintf(p, sizeof(p), "romfs:/mg/dish/k%d.cskn", c.dish);
	snprintf(t, sizeof(t), "romfs:/mg/dish/k%d", c.dish);
	if ((dish = skel_load(p, t))) skel_pose(dish, NULL, 0, false);
	if ((res = C2D_SpriteSheetLoad("romfs:/ui/cookres.t3x")))
		for (size_t i = 0; i < C2D_SpriteSheetCount(res); i++) C3D_TexSetFilter(C2D_SpriteSheetGetImage(res, i).tex, GPU_LINEAR, GPU_LINEAR);
}

/* Another method's minigame hands over here: straight to the result plate, its music (now ours) playing on. */
void cook_result_open(int dish_kind, int stars, Sound *music)
{
	memset(&c, 0, sizeof(c));
	c.dish = dish_kind; c.stars = stars;
	bgm = music;
	result_start();
}

/* Returns COOK_EV_DONE once, when the minigame has closed (stars from cook00_stars). */
int cook00_update(u32 down, u32 held)
{
	if (c.st == C_OFF) return COOK_EV_NONE;
	const float dt = 1.0f / 30.0f;
	(void)down;
	if (ui_start_reading()) return COOK_EV_NONE; /* the tutorial window on the top screen first */
	c.t += dt;
	if (c.flash > 0) c.flash -= dt;
	if (c.st == C_TITLE) { if (c.t >= TITLE_TIME) { c.st = C_CUT; c.t = 0; } return COOK_EV_NONE; }
	if (c.st == C_DONE) { if (c.t >= DONE_TIME) result_start(); return COOK_EV_NONE; }
	if (c.st == C_RESULT) { /* the plate stays until A or a tap (3DS) */
		if (c.t > 0.5f && (down & (KEY_A | KEY_TOUCH))) { end(); return COOK_EV_DONE; }
		return COOK_EV_NONE;
	}
	int s = c.size[c.cur];
	c.sweep += dt;
	c.cur_x = g_start[s] + g_len[s] - c.sweep / SWEEP_TIME * g_len[s];
	bool sw = swing(held);
	if (c.knife > 0) {
		c.knife -= dt;
		if (c.knife <= 0) { cut_at(c.swing_x); c.rest = CUT_REST; }
	} else if (c.rest > 0) c.rest -= dt;
	else if (sw) {
		int r = -1;
		for (int i = MARKERS - 1; i >= 0; i--) { /* FUN_80140658 */
			float m = g_start[s] + g_len[s] / (MARKERS + 1) * (i + 1);
			if (!c.cut[i] && c.cur_x >= m - HIT_RANGE && c.cur_x <= m + HIT_RANGE) { c.cut[i] = true; r = 2; break; }
		}
		c.score += r;
		if (r == 2) c.flash = 0.35f;
		Sound *snd = r == 2 ? s_ok : s_miss;
		if (snd) sound_play(snd, SFX_CH, false, 1.0f);
		c.knife = KNIFE_TIME; c.swing_x = c.cur_x;
	}
	if (c.sweep >= SWEEP_TIME) {
		if (++c.cur >= c.n) {
			int st = 1, n = c.n > 4 ? 4 : c.n;
			if (c.score >= 1) for (int i = 0; i < 5; i++) if (star_tab[n - 1][i] <= c.score) { st = 5 - i; break; }
			c.stars = st;
			c.st = C_DONE; c.t = 0;
		} else next_ingredient();
	}
	return COOK_EV_NONE;
}

/* The board model from its camera; the knife where the cursor's screen x meets y = KNIFE_Y. */
void cook00_draw3d(C3D_RenderTarget *target)
{
	if (c.st == C_OFF) return;
	C3D_Mtx proj, view;
	Mtx_PerspTilt(&proj, C3D_AngleFromDegrees(COOK_FOVY), C3D_AspectRatioBot, 0.5f, 500.0f, false);
	Mtx_LookAt(&view, FVec3_New(cam[0], cam[1], cam[2]), FVec3_New(cam[3], cam[4], cam[5]), FVec3_New(0, 1, 0), false);
	if (c.st == C_RESULT) Mtx_LookAt(&view, FVec3_New(comp_cam[0], comp_cam[1], comp_cam[2]), FVec3_New(comp_cam[3], comp_cam[4], comp_cam[5]), FVec3_New(0, 1, 0), false);
	C3D_FrameDrawOn(target);
	render_begin3d(&proj);
	render_set_light((const float[3]){ 1.0f, 1.0f, 1.0f });
	render_set_alpha(1.0f);
	if (board) render_mesh(skel_mesh(board), &view);
	if (c.st == C_RESULT) {
		if (leaf) render_mesh(skel_mesh(leaf), &view);
		if (dish) render_mesh(skel_mesh(dish), &view);
	}
}

/* The knife after the ingredient picture (a C2D layer that otherwise covered it, user): flush C2D, draw the knife
 * over everything, then hand the GPU back to C2D. */
static void knife_draw(void)
{
	if (!knife || c.st != C_CUT) return;
	C3D_Mtx proj, view;
	Mtx_PerspTilt(&proj, C3D_AngleFromDegrees(COOK_FOVY), C3D_AspectRatioBot, 0.5f, 500.0f, false);
	Mtx_LookAt(&view, FVec3_New(cam[0], cam[1], cam[2]), FVec3_New(cam[3], cam[4], cam[5]), FVec3_New(0, 1, 0), false);
	/* ray through screen (cursor x, screen centre) onto y = KNIFE_Y (FUN_801c011c); at the top edge the knife's
	 * length reached past the camera (user: clipped through the screen) */
	C3D_FVec e = FVec3_New(cam[0], cam[1], cam[2]), f = FVec3_Normalize(FVec3_Subtract(FVec3_New(cam[3], cam[4], cam[5]), e));
	C3D_FVec r = FVec3_Normalize(FVec3_Cross(f, FVec3_New(0, 1, 0)));
	float th = tanf(COOK_FOVY * (float)M_PI / 360.0f), nx = (c.cur_x / 320.0f - 1.0f) * th * C3D_AspectRatioBot;
	C3D_FVec dir = FVec3_Add(f, FVec3_Scale(r, nx));
	if (fabsf(dir.y) <= 1e-4f) return;
	float k = (KNIFE_Y - e.y) / dir.y;
	C3D_Mtx mv = view;
	Mtx_Translate(&mv, e.x + dir.x * k, KNIFE_Y, e.z + dir.z * k, true);
	skel_pose(knife, knife_anim, c.knife > 0 ? (KNIFE_TIME - c.knife) / KNIFE_TIME * KNIFE_ANIM : 0.0f, false);
	C2D_Flush();
	render_begin3d(&proj);
	render_set_light((const float[3]){ 1.0f, 1.0f, 1.0f });
	render_set_alpha(1.0f);
	C3D_DepthTest(true, GPU_ALWAYS, GPU_WRITE_ALL); /* over the 2D picture */
	render_mesh(skel_mesh(knife), &mv);
	C2D_Prepare();
}

static void img(int i, float x, float y, float px, float py, float sx, float sy, float a) /* canvas coords, pivot */
{
	C2D_Image im = C2D_SpriteSheetGetImage(art, i);
	C2D_ImageTint t;
	C2D_AlphaImageTint(&t, a);
	C2D_DrawImageAt(im, x / 2 - px * sx / 2, y / 2 - py * sy / 2, 0.5f, &t, sx / 2, sy / 2);
}

void cook00_draw(void)
{
	if (c.st == C_OFF) return;
	if (pic && c.st != C_DONE) { /* the picture as its cut pieces */
		C2D_Image im = C2D_SpriteSheetGetImage(pic, 0);
		const Tex3DS_SubTexture *st = im.subtex;
		for (int i = 0; i < c.npc; i++) {
			Tex3DS_SubTexture sub = *st;
			float uw = st->right - st->left;
			sub.left = st->left + uw * c.pc[i].x0 / st->width;
			sub.right = st->left + uw * c.pc[i].x1 / st->width;
			sub.width = (u16)(c.pc[i].x1 - c.pc[i].x0);
			C2D_Image part = { im.tex, &sub };
			C2D_DrawImageAt(part, c.pc[i].x0 + c.pc[i].dx, 0, 0.4f, NULL, 1.0f, 1.0f);
		}
	}
	knife_draw();
	if (c.st == C_CUT || c.st == C_TITLE) { /* the gauge (gageNNN layout keys) */
		int s = c.size[c.cur];
		const float *g = gauge[s];
		img(I_BAR_L, g[0], g[4], 16, 16, 1, 1, 1);
		img(I_BAR_M, g[1], g[4], 40, 16, g[2], 1, 1);
		img(I_BAR_R, g[3], g[4], 16, 16, 1, 1, 1);
		for (int i = 0; i < MARKERS; i++)
			if (!c.cut[i]) img(I_MARK, g_start[s] + g_len[s] / (MARKERS + 1) * (i + 1), g[4], 16, 18, 1, 1, 1);
		if (c.st == C_CUT) {
			img(I_CURSOR, c.cur_x, g[4], 6, 26, 1, 1, 1);
			if (c.flash > 0) img(I_FLASH, c.cur_x, g[4], 16, 16, 1.5f, 1.5f, c.flash / 0.35f);
		}
	}
	if (c.st == C_RESULT && res) { /* result_data: name box (x 160-480, y 358-382) and five stars (y 410, x 220 + 50 i) */
		C2D_Image fill = C2D_SpriteSheetGetImage(res, 2), edge = C2D_SpriteSheetGetImage(res, 1), corner = C2D_SpriteSheetGetImage(res, 0);
		C2D_DrawImageAt(fill, 80, 179, 0.5f, NULL, 320.0f / 2 / fill.subtex->width, 12.0f / fill.subtex->height);
		C2D_DrawImageAt(edge, 84, 175, 0.5f, NULL, 152.0f / edge.subtex->width, 0.5f);
		C2D_DrawImageAtRotated(edge, 160, 191 - 2, 0.5f, (float)M_PI, NULL, 152.0f / edge.subtex->width, 0.5f);
		static const float cx[4] = { 80, 240, 240, 80 }, cy[4] = { 179, 179, 191, 191 };
		for (int i = 0; i < 4; i++) C2D_DrawImageAtRotated(corner, cx[i], cy[i], 0.5f, i * (float)M_PI / 2, NULL, 0.5f, 0.5f);
		const char *nm = item_name(c.dish);
		font_draw(nm, 160 - font_width(nm, 0.55f) / 2, 177, 0.6f, 0.55f, C2D_Color32(255, 255, 255, 255));
		for (int i = 0; i < 5; i++) {
			C2D_Image st = C2D_SpriteSheetGetImage(res, i < c.stars ? 4 : 3);
			C2D_DrawImageAt(st, (220 + 50 * i) / 2.0f - 12, 205 - 12, 0.5f, NULL, 0.5f, 0.5f);
		}
	}
	int ban = c.st == C_TITLE ? (c.t < TITLE_TIME / 2 ? I_TITLE : I_ORDER) : c.st == C_DONE ? I_DONE : -1;
	if (ban >= 0) { /* banners centred on the canvas */
		const Tex3DS_SubTexture *st = C2D_SpriteSheetGetImage(art, ban).subtex;
		img(ban, 320, 240, st->width / 2.0f, st->height / 2.0f, 1, 1, 1);
	}
}
