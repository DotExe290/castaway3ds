/* Sea crossing on the suitcase raft, "Raft Paddling" (CMiniGameIkadaTrunk, minigame id 0x10, vtable 0x802f2340, variant 0
 * of 0x802c52e8): a touch-screen scene that takes Aidan from his island to the Rocky Shoreline. Logic from main.dol:
 *   FUN_800aff2c: a swing of the right / left hand (strength up to 3) paddles that side, once the stroke before is half
 *     done; motions: 0 / 3 stroke (left oar / right oar), 1 / 4 hold, 5 / 2 change side (speeds 2 and 2.4).
 *   FUN_800ae264, FUN_800ae1e4: each stroke is one of 8 slots {time, strength, side}; its push FUN_800ae0ac rises over
 *     1 s as 1 - (1 - t)^2, holds to 2.5 s and fades out by 4 s.
 *   FUN_800af8bc: heading += (right - left pushes, within +-2) x 0.2 degrees per 1/30 s, within +-60 degrees; the raft
 *     goes the sum of the pushes (at most 1) units per 1/30 s; past 35 units off course it stops going forward, turns
 *     twice as fast, takes no stroke further out, and the pushes drop to 0.2 once it is back; it rocks 2 degrees.
 *   FUN_800b0948: the goal is 900 units away. FUN_800b1890: goal -> "Success", 60 s up (0x802c3b38) -> "Failed".
 * 3DS presentation: a downward pen stroke is the swing, on the left half for the left oar, the right half for the right.
 * shortcut: the pen speed that counts as a full swing is by eye; no ripples, splashes or outlines. */
#include "common.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FOVY 45.0f    /* r2-0x72a0 */
#define BGM_CH 23
#define SFX_CH 22
#define SEA_CH 15
#define LIMIT 60.0f
#define GOAL 900.0f   /* r2-0x6da0 */
#define SIDE_X 35.0f  /* r2-0x6e30 */
#define STROKES 8
#define SWIPE_PX 18       /* pen travel that makes a swing */
#define FULL_SPEED 10.0f  /* pen pixels per frame of a full swing */
#define KEEP_SWING 0.25f  /* a swing made while the oar is busy waits this long */
#define END_TIME 1.5f
#define SHEET_TILE 64.0f  /* the water glints' tile, tools/convert.py */
enum { X_OFF, X_TITLE, X_ROW, X_DONE, X_FAIL };
enum { I_TITLE, I_PADDLE, I_BACK, I_GAUGE, I_S, I_G, I_MARK, I_SUCCESS, I_FAILED };
enum { M_SEA, M_LAND, M_FISH, M_RAFT, M_PADDLE, M_BAG, M_AIDAN, M_HOBO, M_COUNT };
static const char *const mname[M_COUNT] = { "sea", "land", "fish", "raft", "paddle", "bag", "aidan", "hobo" };

static struct { float eye[3], at[3], aidan[3], hobo[3], bag[3]; s32 hand; } geo; /* mg/cross/cross.bin */
static struct {
	int st;
	float t, left, idle;
	float x, z, head;       /* place, heading in degrees (+ = to the left) */
	int off;                /* 1 / 2 = off course on the left / right */
	struct { bool on; float t, push, power; int side; } stroke[STROKES]; /* side 0 = right oar, 1 = left */
	int mot, next, nside; float mt, mspeed, npower;
	bool pen, armed; int side, px, py, top; float peak;
	int want; float wpower, wt; /* a swing waiting for the oar */
} c;
static C2D_SpriteSheet art, timer;
static Skel *mdl[M_COUNT];
static Anim *row[6], *a_fish, *a_hobo;
static Mesh water;
static bool water_ok;
static Sound *bgm, *s_row, *s_hit, *s_sea;

bool cross_active(void) { return c.st != X_OFF; }
float cross_progress(void) { float p = -c.z / GOAL; return p < 0 ? 0 : p > 1 ? 1 : p; }

void cross_reset(void) /* pure state, also for the PC test */
{
	memset(&c, 0, sizeof(c));
	c.st = X_TITLE; c.left = LIMIT;
	c.mot = 1; c.next = -1; c.want = -1; c.mspeed = 2.0f;
}

#ifndef CROSS_TEST
static float mot_len(int m) { return row[m] ? anim_length(row[m]) : 0.5f; }

bool cross_start(void)
{
	if (!(art = C2D_SpriteSheetLoad("romfs:/ui/cross.t3x"))) return false;
	timer = C2D_SpriteSheetLoad("romfs:/ui/cook01.t3x");
	for (size_t i = 0; i < C2D_SpriteSheetCount(art); i++) C3D_TexSetFilter(C2D_SpriteSheetGetImage(art, i).tex, GPU_LINEAR, GPU_LINEAR);
	size_t n;
	u8 *d = read_file("romfs:/mg/cross/cross.bin", &n);
	if (d && n >= sizeof(geo)) memcpy(&geo, d, sizeof(geo));
	free(d);
	char p[48], t[48];
	for (int i = 0; i < M_COUNT; i++) {
		snprintf(p, sizeof(p), i == M_HOBO ? "romfs:/chr/kind2.cskn" : "romfs:/mg/cross/%s.cskn", mname[i]);
		snprintf(t, sizeof(t), i == M_HOBO ? "romfs:/chr/kind2" : i == M_AIDAN ? "romfs:/chr/chr01" : "romfs:/mg/cross/%s", mname[i]);
		if ((mdl[i] = skel_load(p, t))) skel_pose(mdl[i], NULL, 0, false);
	}
	for (int i = 0; i < 6; i++) { snprintf(p, sizeof(p), "romfs:/mg/cross/row%d.canm", i); row[i] = anim_load(p); }
	a_fish = anim_load("romfs:/mg/cross/fish.canm");
	a_hobo = anim_load("romfs:/mg/cross/hobo.canm");
	water_ok = mesh_load_static(&water, "romfs:/mg/cross/water.cmsh", "romfs:/mg/cross/water");
	s_row = sound_load("romfs:/snd/raft_row.cdsp");
	s_hit = sound_load("romfs:/snd/raft_hit.cdsp");
	if ((s_sea = sound_load("romfs:/snd/raft_sea.cdsp"))) sound_play(s_sea, SEA_CH, true, 1.0f);
	bgm = sound_load("romfs:/bgm/b_paddle.cpcm");
	if (bgm) sound_play(bgm, BGM_CH, true, 0.6f);
	cross_reset();
	return true;
}

static void end(void)
{
	sound_stop(BGM_CH); sound_stop(SFX_CH); sound_stop(SEA_CH);
	Sound **all[] = { &bgm, &s_row, &s_hit, &s_sea };
	for (int i = 0; i < 4; i++) if (*all[i]) { sound_free(*all[i]); *all[i] = NULL; }
	C2D_SpriteSheetFree(art); art = NULL;
	if (timer) C2D_SpriteSheetFree(timer);
	timer = NULL;
	for (int i = 0; i < M_COUNT; i++) { skel_free(mdl[i]); mdl[i] = NULL; }
	for (int i = 0; i < 6; i++) { anim_free(row[i]); row[i] = NULL; }
	anim_free(a_fish); anim_free(a_hobo); a_fish = a_hobo = NULL;
	if (water_ok) mesh_free(&water);
	water_ok = false;
	c.st = X_OFF;
}
static void sfx(Sound *s) { if (s) sound_play(s, SFX_CH, false, 1.0f); }
#else
static float mot_len(int m) { static const float f[6] = { 40, 100, 50, 40, 100, 50 }; return f[m] / 60.0f; }
#define s_row 0
#define s_hit 0
static void sfx(int s) { (void)s; }
#endif

/* FUN_800aff2c: may the oar on this side take a stroke now? */
static bool oar_free(int side)
{
	if (c.off == side + 1) return false; /* r2-0x6dd8: the stroke that pushes further off course */
	return c.mot == 1 || c.mot == 4 || ((c.mot == 0 || c.mot == 3) && c.mt >= 0.5f * mot_len(c.mot));
}

static void motion(int m, float speed)
{
	c.mot = m; c.mt = 0; c.mspeed = speed;
	if (m == 0 || m == 3) sfx(s_row);
}

static float pushes(float *turn) /* FUN_800ae190 and the turn sum of FUN_800af8bc */
{
	float s = 0, d = 0;
	for (int i = 0; i < STROKES; i++) { s += c.stroke[i].push; d += c.stroke[i].side ? -c.stroke[i].push : c.stroke[i].push; }
	*turn = d > 2 ? 2 : d < -2 ? -2 : d;
	return s > 1 ? 1 : s;
}

static void row_tick(void) /* one 1/60 s step */
{
	const float dt = 1.0f / 60.0f, k = 0.5f; /* k: per-1/30 s amounts */
	if (c.want >= 0 && c.next < 0 && oar_free(c.want)) {
		bool left = c.want == 1;
		c.next = left ? (c.mot == 3 || c.mot == 4 ? 5 : 0) : (c.mot < 2 ? 2 : 3);
		c.nside = c.want; c.npower = c.wpower; c.want = -1; c.idle = 0;
	}
	if (c.want >= 0 && (c.wt -= dt) <= 0) c.want = -1;
	c.idle += dt;
	c.mt += dt * c.mspeed;
	if (c.mot == 1 || c.mot == 4) {
		if (c.next >= 0) {
			motion(c.next, c.next == 2 || c.next == 5 ? 2.4f : 2.0f);
			for (int i = 0; i < STROKES; i++)
				if (!c.stroke[i].on) { c.stroke[i].on = true; c.stroke[i].t = c.stroke[i].push = 0; c.stroke[i].power = c.npower; c.stroke[i].side = c.nside; break; }
			c.next = -1;
		}
	} else if (c.mt >= mot_len(c.mot)) motion(c.mot == 0 ? 1 : c.mot == 3 ? 4 : c.mot == 2 ? 3 : 0, 2.0f);
	for (int i = 0; i < STROKES; i++) {
		if (!c.stroke[i].on) continue;
		float t = c.stroke[i].t;
		c.stroke[i].push = c.stroke[i].power * (t < 1 ? 1 - (1 - t) * (1 - t) : t < 2.5f ? 1 : 1 - (t - 2.5f) / 1.5f);
		if ((c.stroke[i].t += dt) > 4) { c.stroke[i].on = false; c.stroke[i].push = 0; }
	}
	float turn, go = pushes(&turn) * k;
	c.head += turn * (c.off ? 2 : 1) * 0.2f * k;
	c.head = c.head > 60 ? 60 : c.head < -60 ? -60 : c.head;
	float r = c.head * (float)M_PI / 180;
	c.x -= sinf(r) * go;
	if (!c.off) c.z -= cosf(r) * go;
	int hit = c.x <= -SIDE_X ? 1 : c.x >= SIDE_X ? 2 : 0;
	if (hit) c.x = hit == 1 ? -SIDE_X : SIDE_X;
	if (!c.off && hit) { c.off = hit; sfx(s_hit); }
	else if (c.off && !hit) {
		c.off = 0;
		for (int i = 0; i < STROKES; i++) c.stroke[i].power *= 0.2f;
	}
}

void cross_step(bool pen, int px, int py) /* one 1/30 s frame of play */
{
	if (pen && !c.pen) { c.armed = true; c.side = px < 160 ? 1 : 0; c.top = py; c.peak = 0; c.py = py; }
	if (pen) {
		int dy = py - c.py;
		if (dy > c.peak) c.peak = dy;
		if (c.armed && py - c.top >= SWIPE_PX) {
			c.want = c.side; c.wpower = c.peak / FULL_SPEED > 1 ? 1 : c.peak / FULL_SPEED; c.wt = KEEP_SWING;
			c.armed = false; c.top = py;
		} else if (!c.armed && py > c.top) c.top = py;
		else if (!c.armed && py <= c.top - SWIPE_PX / 2) { c.armed = true; c.top = py; c.peak = 0; c.side = px < 160 ? 1 : 0; } /* back up: the next swing */
		else if (c.armed && py < c.top) c.top = py;
		c.px = px; c.py = py;
	}
	c.pen = pen;
	c.t += 1.0f / 30.0f;
	if (c.st == X_TITLE) { if (c.t >= END_TIME) { c.st = X_ROW; c.t = 0; c.want = -1; } return; }
	if (c.st != X_ROW) return;
	c.left -= 1.0f / 30.0f;
	row_tick(); row_tick();
	if (-c.z >= GOAL) { c.st = X_DONE; c.t = 0; }
	else if (c.left <= 0) { c.left = 0; c.st = X_FAIL; c.t = 0; }
}

#ifndef CROSS_TEST
int cross_update(u32 held)
{
	if (c.st == X_OFF || ui_start_reading()) return CROSS_EV_NONE;
	touchPosition tp = { 0, 0 };
	if (held & KEY_TOUCH) hidTouchRead(&tp);
	cross_step(held & KEY_TOUCH, tp.px, tp.py);
	if (c.st == X_DONE && c.t >= END_TIME) { end(); return CROSS_EV_DONE; }
	if (c.st == X_FAIL && c.t >= END_TIME) { end(); return CROSS_EV_FAIL; }
	return CROSS_EV_NONE;
}

static void rot(Mtx34 *o, int axis, float a, const float p[3])
{
	float s = sinf(a), k = cosf(a);
	memset(o, 0, sizeof(*o));
	for (int i = 0; i < 3; i++) { o->m[i][i] = i == axis ? 1 : k; o->m[i][3] = p ? p[i] : 0; }
	int u = (axis + 1) % 3, v = (axis + 2) % 3;
	o->m[u][v] = -s; o->m[v][u] = s;
}
static void put(Skel *s, const C3D_Mtx *view, const Mtx34 *w)
{
	if (!s) return;
	C3D_Mtx t, mv;
	Mtx_Identity(&t);
	for (int r = 0; r < 3; r++) { t.r[r].x = w->m[r][0]; t.r[r].y = w->m[r][1]; t.r[r].z = w->m[r][2]; t.r[r].w = w->m[r][3]; }
	Mtx_Multiply(&mv, view, &t);
	render_mesh(skel_mesh(s), &mv);
}

void cross_draw3d(C3D_RenderTarget *target)
{
	if (c.st == X_OFF) return;
	static float t;
	t += 1.0f / 30.0f;
	C3D_Mtx proj, view, mv, mw;
	Mtx_PerspTilt(&proj, C3D_AngleFromDegrees(FOVY), C3D_AspectRatioBot, 1.0f, 1000.0f, false);
	float cz = c.z - 20.0f; /* FUN_800aee10: the camera follows 20 units ahead, never sideways */
	Mtx_LookAt(&view, FVec3_New(geo.eye[0], geo.eye[1], geo.eye[2] + cz), FVec3_New(geo.at[0], geo.at[1], geo.at[2] + cz), FVec3_New(0, 1, 0), false);
	C3D_FrameDrawOn(target);
	render_begin3d(&proj);
	render_set_light((const float[3]){ 1.0f, 1.0f, 1.0f });
	render_set_alpha(1.0f);
	const float zero[3] = { 0, 0, 0 };
	Mtx34 id, w, m, r;
	rot(&id, 1, 0, zero);
	put(mdl[M_SEA], &view, &id);
	if (mdl[M_FISH]) skel_pose(mdl[M_FISH], a_fish, t, true);
	put(mdl[M_FISH], &view, &id);
	if (mdl[M_LAND]) skel_tex_anim(mdl[M_LAND], t);
	put(mdl[M_LAND], &view, &id);
	const float at[3] = { c.x, 0, c.z };
	rot(&w, 1, c.head * (float)M_PI / 180, at);
	rot(&r, 2, 2.0f * (float)M_PI / 180 * sinf(t / 3 * 6.2831853f), zero); mtx_mul(&w, &w, &r); /* 0x801bf974 turns about z, twice */
	rot(&r, 2, 2.0f * (float)M_PI / 180 * cosf(t / 2 * 6.2831853f), zero); mtx_mul(&w, &w, &r);
	put(mdl[M_RAFT], &view, &w);
	rot(&r, 1, (float)M_PI, geo.aidan); mtx_mul(&m, &w, &r);
	if (mdl[M_AIDAN]) {
		skel_pose(mdl[M_AIDAN], row[c.mot], c.mt, c.mot == 1 || c.mot == 4);
		put(mdl[M_AIDAN], &view, &m);
		Mtx34 hand;
		if (skel_bone_world(mdl[M_AIDAN], geo.hand, &hand)) { mtx_mul(&hand, &m, &hand); put(mdl[M_PADDLE], &view, &hand); }
	}
	rot(&r, 1, (float)M_PI, geo.hobo); mtx_mul(&m, &w, &r);
	if (mdl[M_HOBO]) { skel_pose(mdl[M_HOBO], a_hobo, t, true); put(mdl[M_HOBO], &view, &m); }
	rot(&r, 1, 0, geo.bag); mtx_mul(&m, &w, &r);
	put(mdl[M_BAG], &view, &m);
	if (water_ok) {
		float ofs[2][2] = { { 0, 0 }, { sinf(t * 0.3f) * 0.1f, fmodf(-cz / SHEET_TILE + t * 0.03f, 1.0f) } };
		Mtx_Identity(&mw);
		Mtx_Translate(&mw, 0, 0, cz, true);
		Mtx_Multiply(&mv, &view, &mw);
		render_set_uvofs((const float (*)[2])ofs, 2);
		render_set_alpha(0.45f); /* shortcut: by eye */
		render_mesh(&water, &mv);
		render_set_alpha(1.0f);
		render_set_uvofs(NULL, 0);
	}
}

static void img_c(int i, float x, float y, float s) { C2D_DrawImageAtRotated(C2D_SpriteSheetGetImage(art, i), x, y, 0.5f, 0, NULL, s, s); }

/* 2D over it, at the Wii layouts' places (MG_IkadaTrunk_lang, 640 x 480 halved) */
void cross_draw(void)
{
	if (c.st == X_OFF) return;
	if (timer) time_bar_draw(timer, c.left / LIMIT);
	img_c(I_GAUGE, 288.5f, 120, 0.5f);
	img_c(I_S, 289, 181.5f, 0.5f);
	img_c(I_G, 289, 58.5f, 0.5f);
	img_c(I_MARK, 288.5f, 174 - 108 * cross_progress(), 0.5f);
	if (c.st == X_TITLE) img_c(I_TITLE, 160, 60, 0.5f);
	else if (c.st == X_DONE) img_c(I_SUCCESS, 160, 120, 0.5f);
	else if (c.st == X_FAIL) img_c(I_FAILED, 160, 120, 0.5f);
	else if (c.off) img_c(I_BACK, 160, 180, 0.5f);
	else if (c.t < 2 || c.idle > 3) img_c(I_PADDLE, 160, 180, 0.5f);
}
#endif
