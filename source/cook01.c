/* Grilling minigame (CMiniGameCook01, vtable 0x802f479c; pieces CMiniGameCook01Item, vtable 0x802f4810), a paused
 * touch-screen scene like the Cutting Board. Logic from main.dol:
 *   init FUN_80124b58 / FUN_800d7e24: 1 / 2 / 3 / 4 foods give 4 / 5 / 6 / 8 pieces (at most 2 of each, for one food
 *     all 4, for two foods 3 + 2) at the places in 0x802d96e0; time limit 40 / 50 / 65 / 85 s (0x802d96d0).
 *   browning FUN_8012771c / FUN_800dbce0: a side goes from 0 to 100 in 5 + (rank + 1) * L / pieces seconds, L = 16 / 20 /
 *     30 / 40 (0x802d9898), rank = a random order that keeps food classes together; the second side in D + 0..5 s,
 *     D = 10 / 15 / 20 / 30 (0x802d9888). A piece held up at y >= 5.5 does not brown.
 *   turning over FUN_80127450 and taking off FUN_80125208 both grade the side: >= 100 -2, >= 80 0, >= 71 1, >= 61 2,
 *     >= 46 1, >= 31 0.5, else 0 (r13-0x7970, 0x802f4780). At 100 the piece is burnt: -2 and it shrinks to half in 3 s.
 *   motion FUN_80126c0c: lift 5 -> 5.5 and drop back in 0.29 s, half a turn about z in 0.23 s; taking off: the leaf slides
 *     in from x + 20 and the piece rises to 6.6 in 0.52 s, then both slide away by 30 in 0.5 s; one leaf at a time.
 *   colour FUN_800dbe14: the raw model with the cooked and the burnt one faded in over it.
 *   from 75 to 100 the "!" shows over the piece, with G22_COOKING_DANGER once.
 *   stars FUN_80125208 (flag 9): 5 - i for the first i with 0x802d9860[(foods - 1) * 5 + i] <= the score, else 1.
 *   All pieces off or burnt, or time up -> "Completed", then the dish.
 * 3DS presentation: picking up with A + B and twisting the Wii Remote is a swipe on the piece (user); a second swipe,
 * on a turned piece, takes it off (the Wii does that on the second grab). A swipe made while the leaf is busy waits for it.
 * shortcut: field of view 35 degrees measured on the reference video (29:36); the Time bar's place is read off it too;
 * the flare flickers by a plain random fade (FUN_800dadc0 not ported), and the haze and spark effects are left out. */
#include "common.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FOVY 35.0f
#define BGM_CH 23
#define SFX_CH 22
#define LOOP_CH 15
#define MAX_FOODS 4
#define MAX_PCS 8
#define TITLE_TIME 1.5f
#define DONE_TIME 1.5f
#define SWIPE_MIN 14 /* stylus pixels */
#define Y_REST 5.0f  /* r2-0x5a48 */
#define Y_HELD 5.5f  /* r2-0x5a3c */
#define Y_OFF  6.6f  /* r2-0x5a38 */
#define Y_LEAF 6.5f  /* r2-0x5a5c */
#define T_LIFT 0.29f /* r2-0x5a44 */
#define T_TURN 0.23f /* r2-0x5a04 */
#define T_RISE 0.52f /* r2-0x5a34 */
#define T_AWAY 0.5f  /* r2-0x5a18 */
#define PICK_R 1.95f /* touch sphere 0.5 + piece sphere 1.45, FUN_80127840 */
enum { G_OFF, G_TITLE, G_GRILL, G_DONE };
enum { I_TITLE, I_ORDER, I_EX, I_TIME, I_FILL };
enum { P_REST, P_LIFT, P_DROP, P_TURN, P_RISE, P_AWAY, P_GONE, P_BURNT };
enum { M_BOARD, M_SCORCH, M_FLARE, M_LEAF, M_COUNT };
static const char *const mname[M_COUNT] = { "board", "scorch", "flare", "plate" };

static const float place[4][MAX_PCS][2] = { /* 0x802d96e0: x, z */
	{ {-1, -2}, {3, -2}, {-3, 2.5f}, {1, 2.5f} },
	{ {-2, -2}, {2, -2}, {-4, 2.3f}, {0, 2.3f}, {4, 2.3f} },
	{ {-4, -1.5f}, {0, -1.5f}, {4, -1.5f}, {-4, 2.5f}, {0, 2.5f}, {4, 2.5f} },
	{ {-5, -1.5f}, {-1.7f, -1.5f}, {1.7f, -1.5f}, {5, -1.5f}, {-5, 2.5f}, {-1.7f, 2.5f}, {1.7f, 2.5f}, {5, 2.5f} } };
static const u8 n_pieces[4] = { 4, 5, 6, 8 };
static const float first_l[4] = { 16, 20, 30, 40 }, second_d[4] = { 10, 15, 20, 30 }, limit[4] = { 40, 50, 65, 85 };
static const u8 star_tab[4][5] = { { 10, 7, 4, 1, 0 }, { 13, 9, 5, 1, 0 }, { 16, 11, 6, 1, 0 }, { 20, 14, 8, 2, 1 } };

typedef struct { int food, st; bool turned, want, warned; float x, z, y, y0, t, heat, look, look0, rate, ang, ang0, scale; } Piece;
static struct {
	int st, nf, np, dish, held, tx, ty;
	int food[MAX_FOODS];
	float t, left, flare, flare_to, score;
	bool touching;
	Piece p[MAX_PCS];
} g;
static C2D_SpriteSheet art, common;
static Skel *mdl[M_COUNT], *piece[MAX_FOODS][3];
static Sound *bgm, *s_fire, *s_catch, *s_turn, *s_danger;
static float cam[6];

static float rnd(void) { return (float)rand() / RAND_MAX; }

/* The side's points (thresholds r13-0x7970, points 0x802f4780). */
float grill_grade(float heat)
{
	static const u8 at[7] = { 100, 80, 71, 61, 46, 31, 0 };
	static const float pts[7] = { -2, 0, 1, 2, 1, 0.5f, 0 };
	for (int i = 0; i < 7; i++) if (heat >= at[i]) return pts[i];
	return 0;
}
int grill_stars(float score, int foods)
{
	for (int i = 0; i < 5; i++) if (star_tab[foods - 1][i] <= (int)score) return 5 - i;
	return 1;
}
/* FUN_800da88c: 0 veg / mushrooms, 1 fruit, 2 meat, 3 seafood */
static int food_group(int k) { return k > 0x8b && k < 0x9b ? 1 : k > 0x9e && k < 0xb5 ? 2 : k > 0x118 && k < 0x141 ? 3 : 0; }

bool cook01_active(void) { return g.st != G_OFF; }

static void close_all(bool keep_music)
{
	sound_stop(LOOP_CH); sound_stop(SFX_CH);
	if (!keep_music) sound_stop(BGM_CH);
	Sound **all[] = { &s_fire, &s_catch, &s_turn, &s_danger, &bgm };
	for (int i = 0; i < (keep_music ? 4 : 5); i++) if (*all[i]) { sound_free(*all[i]); *all[i] = NULL; }
	bgm = NULL; /* handed to the result plate */
	if (art) C2D_SpriteSheetFree(art);
	if (common) C2D_SpriteSheetFree(common);
	art = common = NULL;
	for (int i = 0; i < M_COUNT; i++) { skel_free(mdl[i]); mdl[i] = NULL; }
	for (int i = 0; i < MAX_FOODS; i++) for (int j = 0; j < 3; j++) { skel_free(piece[i][j]); piece[i][j] = NULL; }
	g.st = G_OFF;
}

static C2D_SpriteSheet sheet(const char *path)
{
	C2D_SpriteSheet s = C2D_SpriteSheetLoad(path);
	for (size_t i = 0; s && i < C2D_SpriteSheetCount(s); i++) C3D_TexSetFilter(C2D_SpriteSheetGetImage(s, i).tex, GPU_LINEAR, GPU_LINEAR);
	return s;
}

/* kinds: the chosen ingredients; seasonings have no piece on the grill. */
bool cook01_start(const int *kinds, int n, int dish_kind)
{
	memset(&g, 0, sizeof(g));
	g.dish = dish_kind; g.held = -1;
	size_t sz;
	u8 *idx = read_file("romfs:/mg/sozai/kinds.bin", &sz);
	int model[MAX_FOODS];
	for (int i = 0; idx && i < n && g.nf < MAX_FOODS; i++) {
		int k = kinds[i];
		if (k < 0 || k >= (int)sz || idx[k] == 255 || item_category(k) == 7) continue;
		model[g.nf] = idx[k]; g.food[g.nf++] = k;
	}
	free(idx);
	if (!g.nf) return false;
	art = sheet("romfs:/ui/cook01.t3x"); common = sheet("romfs:/ui/cook00.t3x");
	char p[48], t[48];
	for (int i = 0; i < M_COUNT; i++) {
		snprintf(p, sizeof(p), "romfs:/mg/cook01/%s.cskn", mname[i]);
		snprintf(t, sizeof(t), "romfs:/mg/cook01/%s", mname[i]);
		if ((mdl[i] = skel_load(p, t))) skel_pose(mdl[i], NULL, 0, false);
	}
	bool ok = art && common && mdl[M_BOARD];
	for (int i = 0; i < g.nf; i++)
		for (int j = 0; j < 3; j++) { /* raw, cooked, burnt */
			snprintf(p, sizeof(p), "romfs:/mg/sozai/%d%c.cskn", model[i], "abc"[j]);
			snprintf(t, sizeof(t), "romfs:/mg/sozai/%d%c", model[i], "abc"[j]);
			if ((piece[i][j] = skel_load(p, t))) skel_pose(piece[i][j], NULL, 0, false); else ok = false;
		}
	u8 *d = read_file("romfs:/mg/cook01/cam.bin", &sz);
	if (d && sz >= sizeof(cam)) memcpy(cam, d, sizeof(cam)); else ok = false;
	free(d);
	if (!ok) { close_all(false); return false; }

	int row = g.nf - 1, quota[MAX_FOODS], order[MAX_PCS];
	g.np = n_pieces[row];
	for (int i = 0; i < g.nf; i++) quota[i] = g.nf == 1 ? 4 : g.nf == 2 ? 3 - i : 2;
	for (int i = 0; i < g.np; i++) {
		Piece *q = &g.p[i];
		do q->food = rand() % g.nf; while (!quota[q->food]);
		quota[q->food]--;
		q->x = place[row][i][0]; q->z = place[row][i][1]; q->y = Y_REST; q->scale = 1;
		order[i] = i;
	}
	for (int i = g.np - 1; i > 0; i--) { int j = rand() % (i + 1), o = order[i]; order[i] = order[j]; order[j] = o; }
	for (int c = 0, rank = 0; c < 4; c++)
		for (int i = 0; i < g.np; i++)
			if (food_group(g.food[g.p[order[i]].food]) == c)
				g.p[order[i]].rate = 100.0f / (5.0f + (rank++ + 1) * first_l[row] / g.np);
	g.left = limit[row]; g.flare = 0.8f; g.flare_to = 1.0f;

	s_fire = sound_load("romfs:/snd/grill_fire.cdsp"); s_catch = sound_load("romfs:/snd/grill_catch.cdsp");
	s_turn = sound_load("romfs:/snd/grill_turn.cdsp"); s_danger = sound_load("romfs:/snd/grill_danger.cdsp");
	if (s_fire) sound_play(s_fire, LOOP_CH, true, 1.0f);
	if ((bgm = sound_load("romfs:/bgm/b_cook22.cpcm"))) sound_play(bgm, BGM_CH, true, 0.6f);
	g.st = G_TITLE;
	return true;
}

static void sfx(Sound *s) { if (s) sound_play(s, SFX_CH, false, 1.0f); }
static void go(Piece *q, int st) { q->st = st; q->t = 0; q->y0 = q->y; }

static void view_basis(C3D_FVec *e, C3D_FVec *f, C3D_FVec *r, C3D_FVec *u)
{
	*e = FVec3_New(cam[0], cam[1], cam[2]);
	*f = FVec3_Normalize(FVec3_Subtract(FVec3_New(cam[3], cam[4], cam[5]), *e));
	*r = FVec3_Normalize(FVec3_Cross(*f, FVec3_New(0, 1, 0)));
	*u = FVec3_Cross(*r, *f);
}

/* The resting piece under a touch: the pen's ray on the plane y = 5 (0x802d98a8), nearest piece within PICK_R. */
static int pick(int px, int py)
{
	C3D_FVec e, f, r, u;
	view_basis(&e, &f, &r, &u);
	float k = tanf(FOVY * (float)M_PI / 360.0f) / 120.0f;
	C3D_FVec d = FVec3_Add(f, FVec3_Add(FVec3_Scale(r, (px - 160) * k), FVec3_Scale(u, (120 - py) * k)));
	if (d.y > -1e-4f) return -1;
	float s = (Y_REST - e.y) / d.y, x = e.x + d.x * s, z = e.z + d.z * s, best = PICK_R * PICK_R;
	int hit = -1;
	for (int i = 0; i < g.np; i++) {
		const Piece *q = &g.p[i];
		float dx = q->x - x, dz = q->z - z, dd = dx * dx + dz * dz;
		if ((q->st == P_REST || q->st == P_DROP) && !q->want && dd < best) { best = dd; hit = i; }
	}
	return hit;
}

static void touch(u32 held)
{
	if (!(held & KEY_TOUCH)) { /* let go without a swipe: it drops back */
		if (g.held >= 0 && g.p[g.held].st == P_LIFT && !g.p[g.held].want) go(&g.p[g.held], P_DROP);
		g.held = -1; g.touching = false;
		return;
	}
	touchPosition tp;
	hidTouchRead(&tp);
	if (!g.touching) {
		g.touching = true; g.tx = tp.px; g.ty = tp.py;
		if ((g.held = pick(tp.px, tp.py)) >= 0) { go(&g.p[g.held], P_LIFT); sfx(s_catch); }
		return;
	}
	if (g.held < 0 || (abs(tp.px - g.tx) < SWIPE_MIN && abs(tp.py - g.ty) < SWIPE_MIN)) return;
	Piece *q = &g.p[g.held];
	g.held = -1;
	if (q->st != P_LIFT) return; /* it burnt in the hand */
	if (q->turned) { q->want = true; return; }
	g.score += grill_grade(q->heat);
	q->turned = true; q->warned = false; q->heat = 0; q->ang0 = q->ang; q->look0 = q->look;
	q->rate = 100.0f / (second_d[g.nf - 1] + rnd() * 5.0f);
	go(q, P_TURN);
	sfx(s_turn);
}

static float ramp(float a, float b, float t, float dur) { return t >= dur ? b : a + (b - a) * t / dur; }

static void step(Piece *q, float dt)
{
	if (q->st < P_TURN && q->y < Y_HELD) { /* FUN_800dbce0 */
		q->heat += q->rate * dt;
		q->look += q->rate * dt;
		if (q->look > 100) q->look = 100;
		if (q->turned && q->look > 50 && q->heat <= 50) q->look = 50;
		if (q->heat >= 100) {
			q->heat = 100;
			g.score += grill_grade(100);
			q->want = false;
			go(q, P_BURNT);
			return;
		}
		if (q->heat >= 75 && !q->warned) { q->warned = true; sfx(s_danger); }
	}
	q->t += dt;
	switch (q->st) {
	case P_LIFT: q->y = ramp(q->y0, Y_HELD, q->t, T_LIFT); break;
	case P_DROP: q->y = ramp(q->y0, Y_REST, q->t, T_LIFT); if (q->t >= T_LIFT) go(q, P_REST); break;
	case P_TURN:
		q->y = ramp(q->y0, Y_HELD, q->t, T_TURN);
		q->ang = ramp(q->ang0, q->ang0 + 180, q->t, T_TURN);
		if (q->look0 > 50) q->look = ramp(q->look0, 50, q->t, T_TURN);
		if (q->t >= T_TURN) go(q, P_DROP);
		break;
	case P_RISE: q->y = ramp(q->y0, Y_OFF, q->t, T_RISE); if (q->t >= T_RISE) { q->y = Y_LEAF; go(q, P_AWAY); } break;
	case P_AWAY: if (q->t >= T_AWAY) q->st = P_GONE; break;
	case P_BURNT: q->y = ramp(q->y0, Y_REST, q->t, T_LIFT); q->scale = ramp(1, 0.5f, q->t, 3); break;
	}
}

void cook01_update(u32 down, u32 held)
{
	if (g.st == G_OFF || ui_start_reading()) return;
	const float dt = 1.0f / 30.0f;
	(void)down;
	g.t += dt;
	g.flare += (g.flare_to - g.flare) * 0.25f;
	if (fabsf(g.flare_to - g.flare) < 0.05f) g.flare_to = 0.5f + rnd() * 0.5f;
	if (g.st == G_TITLE) { if (g.t >= TITLE_TIME) { g.st = G_GRILL; g.t = 0; } return; }
	if (g.st == G_DONE) {
		if (g.t < DONE_TIME) return;
		Sound *music = bgm;
		int stars = grill_stars(g.score, g.nf), dish = g.dish;
		close_all(true);
		cook_result_open(dish, stars, music);
		return;
	}
	g.left -= dt;
	touch(held);
	bool busy = false, over = true;
	for (int i = 0; i < g.np; i++) busy |= g.p[i].st == P_RISE || g.p[i].st == P_AWAY;
	for (int i = 0; i < g.np; i++) {
		Piece *q = &g.p[i];
		if (q->want && !busy) { q->want = false; busy = true; g.score += grill_grade(q->heat); go(q, P_RISE); }
		step(q, dt);
		over &= q->st == P_GONE || q->st == P_BURNT;
	}
	if (g.left <= 0) for (int i = 0; i < g.np; i++) if (g.p[i].want) g.score += grill_grade(g.p[i].heat); /* swiped in time, leaf busy */
	if (over || g.left <= 0) { g.left = g.left < 0 ? 0 : g.left; g.st = G_DONE; g.t = 0; }
}

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

void cook01_draw3d(C3D_RenderTarget *target)
{
	if (g.st == G_OFF) return;
	C3D_Mtx proj, view, mv;
	Mtx_PerspTilt(&proj, C3D_AngleFromDegrees(FOVY), C3D_AspectRatioBot, 0.5f, 500.0f, false);
	Mtx_LookAt(&view, FVec3_New(cam[0], cam[1], cam[2]), FVec3_New(cam[3], cam[4], cam[5]), FVec3_New(0, 1, 0), false);
	C3D_FrameDrawOn(target);
	render_begin3d(&proj);
	render_set_light((const float[3]){ 1.0f, 1.0f, 1.0f });
	render_set_alpha(1.0f);
	render_mesh(skel_mesh(mdl[M_BOARD]), &view);
	if (mdl[M_FLARE]) {
		render_set_alpha(clamp01(g.flare));
		render_mesh(skel_mesh(mdl[M_FLARE]), &view);
	}
	if (mdl[M_SCORCH]) { /* the slab blackens over the time limit (FUN_800db368) */
		render_set_alpha(clamp01(1.0f - g.left / limit[g.nf - 1]));
		render_mesh(skel_mesh(mdl[M_SCORCH]), &view);
	}
	for (int i = 0; i < g.np; i++) {
		const Piece *q = &g.p[i];
		if (q->st == P_GONE) continue;
		float away = q->st == P_AWAY ? ramp(0, 30, q->t, T_AWAY) : 0;
		if ((q->st == P_RISE || q->st == P_AWAY) && mdl[M_LEAF]) {
			mv = view;
			Mtx_Translate(&mv, q->x + away + (q->st == P_RISE ? ramp(20, 0, q->t, T_RISE) : 0), Y_LEAF, q->z, true);
			render_set_alpha(1.0f);
			render_mesh(skel_mesh(mdl[M_LEAF]), &mv);
		}
		mv = view;
		Mtx_Translate(&mv, q->x + away, q->y, q->z, true);
		Mtx_RotateZ(&mv, q->ang * (float)M_PI / 180.0f, true);
		Mtx_Scale(&mv, q->scale, q->scale, q->scale);
		/* FUN_800dbe14 */
		float c = 1.4f * q->look, cooked = 1, burnt;
		if (c >= 70) burnt = 0.02f * 0.6f * (q->look - 50) + 0.4f;
		else { cooked = 0.028f * c; burnt = c > 35.7143f ? 0.02f * 0.56f * (c - 35.7143f) : 0; }
		const float a[3] = { 1, clamp01(cooked), clamp01(burnt) };
		for (int j = 0; j < 3; j++) if (a[j] > 0) { render_set_alpha(a[j]); render_mesh(skel_mesh(piece[q->food][j]), &mv); }
	}
	render_set_alpha(1.0f);
}

static void img_c(C2D_SpriteSheet s, int i, float x, float y, float k)
{
	C2D_Image im = C2D_SpriteSheetGetImage(s, i);
	C2D_DrawImageAt(im, x - im.subtex->width * k / 2, y - im.subtex->height * k / 2, 0.5f, NULL, k, k);
}

/* The minigames' Time bar (sheet ui/cook01): the frame, then the time left as its three colour pieces end to end */
void time_bar_draw(C2D_SpriteSheet s, float left)
{
	const float bx = 149, by = 20, bw = 58, bh = 4;
	img_c(s, I_TIME, 160, 22, 0.3775f);
	float w = bw * clamp01(left);
	for (int k = 0; k < 3; k++) {
		float len = w - k * bw / 3;
		if (len <= 0) break;
		if (len > bw / 3) len = bw / 3;
		C2D_Image im = C2D_SpriteSheetGetImage(s, I_FILL + k);
		C2D_DrawImageAt(im, bx + k * bw / 3, by, 0.51f, NULL, len / im.subtex->width, bh / im.subtex->height);
	}
}

void cook01_draw(void)
{
	if (g.st == G_OFF) return;
	time_bar_draw(art, g.left / limit[g.nf - 1]);
	if (g.st == G_GRILL) { /* "!" over a side about to burn */
		C3D_FVec e, f, r, u;
		view_basis(&e, &f, &r, &u);
		float k = 120.0f / tanf(FOVY * (float)M_PI / 360.0f);
		for (int i = 0; i < g.np; i++) {
			const Piece *q = &g.p[i];
			if (q->st != P_REST || q->heat < 75) continue;
			C3D_FVec d = FVec3_Subtract(FVec3_New(q->x, q->y, q->z), e);
			float z = FVec3_Dot(d, f);
			img_c(art, I_EX, 160 + FVec3_Dot(d, r) / z * k, 120 - FVec3_Dot(d, u) / z * k - 12, 0.25f);
		}
	}
	if (g.st == G_TITLE) img_c(art, g.t < TITLE_TIME / 2 ? I_TITLE : I_ORDER, 160, 120, 0.5f);
	if (g.st == G_DONE) img_c(common, 2, 160, 120, 0.5f); /* G_F_KANSEI "Completed" */
}
