/* Building minigame "Carpentry" (CMiniGameCarpMix, vtable 0x802f56ec, minigame id 9): a paused touch-screen scene that
 * builds one stage of a project; here the suitcase raft's two (saw + tie, saw + pegs). Logic from main.dol:
 *   controller FUN_8015db54 / FUN_8015e56c: the steps stand 70 units apart (0x802da738); after each one the camera
 *     goes to the next step's camera in 1 s; all done -> "Completed", 80 s up (job table 0x802d6fa0) -> "Failed".
 *   lock-on: a step starts when the hand grabs its mark within 35 px (r2-0x5188) of the 640 x 480 canvas.
 *   saw CMinigameCarpMix00 FUN_8015fd2c, per 60 Hz frame while held: hand moving -> speed + 0.3 up to 8, else - 0.2;
 *     cut + 0.00125 x speed; the groove shows in 10 depths; past 1 the piece falls (cut anim) and the step is done.
 *   tie CMinigameCarpMix01 FUN_801617c0 / FUN_8016232c: every knot in turn: grab its mark, pull the way of its arrow
 *     (0 left, 1 right, 2 up, 3 down); the rope is pulled through (rope anim) and the knot stays.
 *   pegs CMinigameCarpMix02 FUN_80162f40: three pegs of 6-8 hits each (0x802da8f4), leaning up to 10 degrees, in any
 *     order; each downward swing lifts the hammer (anim x 4) and drives the peg 0.8 / hits deeper; 0.5 s after a
 *     peg's last hit the hammer lets go.
 * job.bin (tools/convert.py carp_assets): cameras, limits, saw path, beams, knots, planks, peg place, hits.
 * 3DS presentation: the pen is the hand: touch the ring and hold; rub = saw, a stroke = the pull or the hammer swing.
 * shortcut: the field of view is the grill's 35 degrees; the grab reach is a little wider for a finger; the saw's own
 * swing follows its anim at the speed, its exact link to the hand (the end of FUN_8015fd2c) is not ported. */
#include "common.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FOVY 35.0f
#define BGM_CH 23
#define SFX_CH 22
#define STEP_X 70.0f
#define GRAB_PX 24.0f /* 35 / 2 on this screen, + a finger's width */
#define KNOTS 8
#define PEGS 3
#define GROOVES 10
#define PULL_PX 22    /* pen travel that makes a pull */
#define SWING_PX 16   /* downward pen travel that makes a hammer swing */
#define ORDER_TIME 1.2f
#define END_TIME 1.5f
#define SOZAI_Y 3.8f  /* the tied beams' place, 0x802da8e8 */
#define SOZAI_Z -1.5f
enum { K_OFF, K_TITLE, K_WORK, K_SLIDE, K_DONE, K_FAIL };
enum { T_SAW, T_TIE, T_PEG };
enum { H_IDLE, H_IN, H_HOLD, H_ACT, H_ACT2, H_END, H_OUT };
enum { I_TITLE, I_LOCK, I_CUT, I_TIE, I_PEGS, I_INSERT, I_SHAFT, I_HEAD, I_KNOB, I_RING, I_FAILED };
enum { M_GROUND, M_SHADE, M_SAW, M_HAMMER, M_PEG, M_PIECE0, M_PIECE1, M_SHADOW, M_PULL, M_BEAM0, M_BEAM1, M_UNDER, M_PLANK, M_COUNT };
static const char *const mname[M_COUNT] = { "ground", "shade", "saw", "hammer", "peg", "piece0", "piece1", "shadow", "pull", "beam0", "beam1", "under", "plank" };
enum { A_SAW_IN, A_SAW_CUT, A_SAW_OUT, A_SAW_OFF, A_CUT, A_IN, A_UP, A_DOWN, A_OUT, A_PULL8, A_PULL9, A_PULL10, A_COUNT };
static const char *const aname[A_COUNT] = { "saw_in", "saw_cut", "saw_out", "saw_cutoff", "cut", "hammer_in", "hammer_up", "hammer_down", "hammer_out", "pull8", "pull9", "pull10" };

typedef struct {
	float cam[3][6], limit[2], saw_s[3], saw_e[3], beam[2][12];
	struct { float m[12], mark[3]; s32 anim, way; } knot[KNOTS];
	float node[1 + PEGS][12], peg[12];
	s32 hit_lo, hit_hi;
} Job; /* mg/carp/job.bin */
static Job job;

static struct {
	int st, stage, step, hand; /* H_*: what the hand (tool) does */
	float t, left, ht;         /* ht = time in this hand state */
	bool pen, fresh, fell;
	int px, py, lx, ly, sx, sy;
	float saw_x, saw_z, speed, cut, swing; int half;
	int knots;
	int hits[PEGS], need[PEGS], peg;
	float lean[PEGS][3], shift[PEGS];
} k;
static C2D_SpriteSheet art, common, timer;
static Skel *mdl[M_COUNT], *groove[GROOVES], *rope[KNOTS];
static Anim *anim[A_COUNT];
static Sound *bgm, *s_up, *s_down, *s_drop, *s_hit, *s_last, *s_tie;

bool carp_active(void) { return k.st != K_OFF; }
static float rnd(float a) { return ((float)rand() / RAND_MAX * 2 - 1) * a; }
static int tool(int step) { return step == 0 ? T_SAW : k.stage == 0 ? T_TIE : T_PEG; }
static void sfx(Sound *s) { if (s) sound_play(s, SFX_CH, false, 1.0f); }
static void hand(int h) { k.hand = h; k.ht = 0; }
static float len(int a) { return anim[a] ? anim_length(anim[a]) : 0.3f; }

static void end(void)
{
	sound_stop(BGM_CH); sound_stop(SFX_CH);
	Sound **all[] = { &bgm, &s_up, &s_down, &s_drop, &s_hit, &s_last, &s_tie };
	for (unsigned i = 0; i < sizeof(all) / sizeof(all[0]); i++) if (*all[i]) { sound_free(*all[i]); *all[i] = NULL; }
	C2D_SpriteSheet *sh[] = { &art, &common, &timer };
	for (int i = 0; i < 3; i++) if (*sh[i]) { C2D_SpriteSheetFree(*sh[i]); *sh[i] = NULL; }
	for (int i = 0; i < M_COUNT; i++) { skel_free(mdl[i]); mdl[i] = NULL; }
	for (int i = 0; i < GROOVES; i++) { skel_free(groove[i]); groove[i] = NULL; }
	for (int i = 0; i < KNOTS; i++) { skel_free(rope[i]); rope[i] = NULL; }
	for (int i = 0; i < A_COUNT; i++) { anim_free(anim[i]); anim[i] = NULL; }
	k.st = K_OFF;
}

static Skel *model(const char *name, const char *tex)
{
	char p[48], t[48];
	snprintf(p, sizeof(p), "romfs:/mg/carp/%s.cskn", name);
	snprintf(t, sizeof(t), "romfs:/mg/carp/%s", tex);
	Skel *s = skel_load(p, t);
	if (s) skel_pose(s, NULL, 0, false);
	return s;
}
static C2D_SpriteSheet sheet(const char *path)
{
	C2D_SpriteSheet s = C2D_SpriteSheetLoad(path);
	for (size_t i = 0; s && i < C2D_SpriteSheetCount(s); i++) C3D_TexSetFilter(C2D_SpriteSheetGetImage(s, i).tex, GPU_LINEAR, GPU_LINEAR);
	return s;
}

bool carp_start(int stage)
{
	memset(&k, 0, sizeof(k));
	size_t n;
	u8 *d = read_file("romfs:/mg/carp/job.bin", &n);
	bool ok = d && n == sizeof(job);
	if (ok) memcpy(&job, d, sizeof(job));
	free(d);
	if (!ok) return false;
	k.stage = stage;
	k.left = job.limit[stage];
	art = sheet("romfs:/ui/carp.t3x"); common = sheet("romfs:/ui/cook00.t3x"); timer = sheet("romfs:/ui/cook01.t3x");
	ok = art && common && timer;
	for (int i = 0; i < M_COUNT; i++) {
		if ((i >= M_SHADOW && i <= M_BEAM1 && stage) || ((i == M_HAMMER || i == M_PEG || i >= M_UNDER) && !stage)) continue; /* the other stage's */
		if (!(mdl[i] = model(mname[i], mname[i]))) ok = false;
	}
	char p[48];
	for (int i = 0; i < GROOVES; i++) { snprintf(p, sizeof(p), "groove%02d", i); if (!(groove[i] = model(p, "groove00"))) ok = false; }
	for (int i = 0; i < KNOTS && !stage; i++) { snprintf(p, sizeof(p), "rope%d", i); if (!(rope[i] = model(p, "rope0"))) ok = false; }
	for (int i = 0; i < A_COUNT; i++) { snprintf(p, sizeof(p), "romfs:/mg/carp/%s.canm", aname[i]); if (!(anim[i] = anim_load(p))) ok = false; }
	if (!ok) { end(); return false; }
	k.saw_x = rnd(3); k.saw_z = rnd(2);
	for (int i = 0; i < PEGS; i++) {
		k.need[i] = k.hits[i] = job.hit_lo + rand() % (job.hit_hi - job.hit_lo + 1);
		for (int a = 0; a < 3; a++) k.lean[i][a] = rnd(10) * (float)M_PI / 180.0f;
		k.lean[i][1] = rnd((float)M_PI); /* r2-0x5134: any way round */
		k.shift[i] = rnd(0.6f);
	}
	s_up = sound_load("romfs:/snd/carp_saw_up.cdsp"); s_down = sound_load("romfs:/snd/carp_saw_down.cdsp");
	s_drop = sound_load("romfs:/snd/carp_drop.cdsp"); s_hit = sound_load("romfs:/snd/carp_hit.cdsp");
	s_last = sound_load("romfs:/snd/carp_hit_end.cdsp"); s_tie = sound_load("romfs:/snd/carp_tie.cdsp");
	if ((bgm = sound_load("romfs:/bgm/b_carp.cpcm"))) sound_play(bgm, BGM_CH, true, 0.6f);
	k.st = K_TITLE;
	return true;
}

/* ---- where things are ---- */
static C3D_FVec apply(const float m[12], float x, float y, float z)
{
	return FVec3_New(m[0] * x + m[1] * y + m[2] * z + m[3], m[4] * x + m[5] * y + m[6] * z + m[7], m[8] * x + m[9] * y + m[10] * z + m[11]);
}
static float smooth(void) { return k.st == K_SLIDE ? (k.t < 1 ? k.t : 1) : 0; } /* towards the next step */
static void camera(float c[6])
{
	float f = smooth();
	const float *a = job.cam[tool(k.step)], *b = job.cam[tool(k.st == K_SLIDE ? k.step + 1 : k.step)];
	for (int i = 0; i < 6; i++) c[i] = a[i] + (b[i] - a[i]) * f;
	c[0] += (k.step + f) * STEP_X; c[3] += (k.step + f) * STEP_X;
}
static void project(C3D_FVec v, float *x, float *y)
{
	float c[6];
	camera(c);
	C3D_FVec e = FVec3_New(c[0], c[1], c[2]), f = FVec3_Normalize(FVec3_Subtract(FVec3_New(c[3], c[4], c[5]), e));
	C3D_FVec r = FVec3_Normalize(FVec3_Cross(f, FVec3_New(0, 1, 0))), u = FVec3_Cross(r, f), d = FVec3_Subtract(v, e);
	float s = 120.0f / tanf(FOVY * (float)M_PI / 360.0f) / FVec3_Dot(d, f);
	*x = 160 + FVec3_Dot(d, r) * s; *y = 120 - FVec3_Dot(d, u) * s;
}
static C3D_FVec blade(void) /* the saw's place in the cut */
{
	float f = k.cut > 1 ? 1 : k.cut;
	return FVec3_New(k.saw_x + job.saw_s[0], 15 + job.saw_s[1] + (job.saw_e[1] - job.saw_s[1]) * f, k.saw_z + job.saw_s[2] + (job.saw_e[2] - job.saw_s[2]) * f);
}
static C3D_FVec peg_base(int i)
{
	C3D_FVec p = apply(job.peg, 0, 0, 0);
	return apply(job.node[1 + i], p.x, p.y, p.z + k.shift[i]);
}
/* mark i of the current step (its own space + the step's place) */
static C3D_FVec mark(int i)
{
	C3D_FVec m = blade();
	if (tool(k.step) == T_TIE) m = FVec3_New(job.knot[i].mark[0], job.knot[i].mark[1] + SOZAI_Y, job.knot[i].mark[2] + SOZAI_Z);
	else if (tool(k.step) == T_PEG) { m = peg_base(i); m.y += 4.9f - 0.8f * (k.need[i] - k.hits[i]) / k.need[i]; }
	m.x += k.step * STEP_X;
	return m;
}
static bool on_mark(int i)
{
	float x, y;
	project(mark(i), &x, &y);
	return (x - k.px) * (x - k.px) + (y - k.py) * (y - k.py) <= GRAB_PX * GRAB_PX;
}

/* ---- the three tools, one 60 Hz frame each; true = the step is done ---- */
static bool do_saw(bool moving)
{
	const float dt = 1.0f / 60.0f;
	switch (k.hand) {
	case H_IDLE: if (k.fresh && on_mark(0)) { hand(H_IN); k.speed = 0; } break;
	case H_IN: if (k.ht * 2 >= len(A_SAW_IN)) hand(H_HOLD); break;
	case H_HOLD:
		if (!k.pen) { hand(H_OUT); break; }
		k.speed += moving ? 0.3f : -0.2f;
		if (k.speed > 8) k.speed = 8;
		if (k.speed < 0) k.speed = 0;
		k.cut += 0.00125f * k.speed;
		k.swing += dt * k.speed / 4; /* the anim's own time */
		if ((int)(k.swing / len(A_SAW_CUT) * 2) != k.half) { k.half = (int)(k.swing / len(A_SAW_CUT) * 2); sfx(k.half & 1 ? s_down : s_up); }
		if (k.cut > 1) { k.cut = 1; hand(H_ACT); k.fell = false; }
		break;
	case H_ACT:
		if (!k.fell && k.ht >= 0.2f) { k.fell = true; sfx(s_drop); }
		return k.ht >= len(A_CUT) + 0.4f;
	case H_OUT: if (k.ht * 2 >= len(A_SAW_OUT)) hand(H_IDLE); break;
	}
	return false;
}

static bool do_tie(void)
{
	const int i = k.knots;
	switch (k.hand) {
	case H_IDLE: if (k.fresh && on_mark(i)) { hand(H_HOLD); k.sx = k.px; k.sy = k.py; } break;
	case H_HOLD: {
		if (!k.pen) { hand(H_IDLE); break; }
		int dx = k.px - k.sx, dy = k.py - k.sy;
		if (abs(dx) < PULL_PX && abs(dy) < PULL_PX) break;
		int way = abs(dx) > abs(dy) ? dx > 0 : dy > 0 ? 3 : 2;
		if (way == job.knot[i].way) { hand(H_ACT); sfx(s_tie); }
		else { k.sx = k.px; k.sy = k.py; } /* the wrong way: nothing, try again from here */
		break;
	}
	case H_ACT:
		if (k.ht >= len(A_PULL8 + job.knot[i].anim - 8)) { hand(H_IDLE); return ++k.knots == KNOTS; }
		break;
	}
	return false;
}

static bool do_pegs(void)
{
	switch (k.hand) {
	case H_IDLE:
		if (!k.fresh) break;
		for (int i = 0; i < PEGS; i++) if (k.hits[i] && on_mark(i)) { k.peg = i; hand(H_IN); k.sy = k.py; break; }
		break;
	case H_IN: if (k.ht * 2 >= len(A_IN)) hand(H_HOLD); break;
	case H_HOLD:
		if (!k.pen) { hand(H_OUT); break; }
		if (k.py < k.sy) k.sy = k.py; /* the top of the stroke */
		if (k.py - k.sy >= SWING_PX) { hand(H_ACT); k.sy = k.py; }
		break;
	case H_ACT: if (k.ht * 4 >= len(A_UP)) hand(H_ACT2); break;
	case H_ACT2:
		if (k.ht * 4 < len(A_DOWN)) break;
		if (--k.hits[k.peg]) { sfx(s_hit); k.sy = k.py; hand(H_HOLD); }
		else { sfx(s_last); hand(H_END); }
		break;
	case H_END:
		if (k.ht < 0.5f) break;
		if (!k.hits[0] && !k.hits[1] && !k.hits[2]) return true;
		hand(H_OUT);
		break;
	case H_OUT: if (k.ht * 2 >= len(A_OUT)) hand(H_IDLE); break;
	}
	return false;
}

/* CARP_EV_DONE / CARP_EV_FAIL once, when it has closed. */
int carp_update(u32 held)
{
	if (k.st == K_OFF || ui_start_reading()) return CARP_EV_NONE;
	k.t += 1.0f / 30.0f;
	bool pen = held & KEY_TOUCH;
	touchPosition tp = { 0, 0 };
	if (pen) hidTouchRead(&tp);
	k.fresh = pen && !k.pen;
	k.lx = k.px; k.ly = k.py;
	if (pen) { k.px = tp.px; k.py = tp.py; }
	k.pen = pen;
	bool moving = pen && !k.fresh && abs(k.px - k.lx) + abs(k.py - k.ly) >= 3;
	switch (k.st) {
	case K_TITLE: if (k.t >= END_TIME) { k.st = K_WORK; k.t = 0; } break;
	case K_WORK: {
		k.left -= 1.0f / 30.0f;
		bool done = false;
		for (int f = 0; f < 2 && !done; f++) {
			k.ht += 1.0f / 60.0f;
			done = tool(k.step) == T_SAW ? do_saw(moving) : tool(k.step) == T_TIE ? do_tie() : do_pegs();
			k.fresh = false;
		}
		if (done) { k.st = k.step ? K_DONE : K_SLIDE; k.t = 0; }
		else if (k.left <= 0) { k.left = 0; k.st = K_FAIL; k.t = 0; }
		break;
	}
	case K_SLIDE: if (k.t >= 1) { k.step++; k.st = K_WORK; k.t = 0; hand(H_IDLE); } break;
	case K_DONE: if (k.t >= END_TIME) { end(); return CARP_EV_DONE; } break;
	case K_FAIL: if (k.t >= END_TIME) { end(); return CARP_EV_FAIL; } break;
	}
	return CARP_EV_NONE;
}

/* ---- drawing ---- */
static void put(Skel *s, const C3D_Mtx *view, const float m[12], float x, float y, float z)
{
	C3D_Mtx t, mv;
	Mtx_Identity(&t);
	if (m) for (int r = 0; r < 3; r++) { t.r[r].x = m[r * 4]; t.r[r].y = m[r * 4 + 1]; t.r[r].z = m[r * 4 + 2]; t.r[r].w = m[r * 4 + 3]; }
	t.r[0].w += x; t.r[1].w += y; t.r[2].w += z;
	Mtx_Multiply(&mv, view, &t);
	if (s) render_mesh(skel_mesh(s), &mv);
}

static void draw_step(int step, const C3D_Mtx *view)
{
	const float ox = step * STEP_X;
	const bool now = step == k.step;
	const int h = now ? k.hand : H_IDLE;
	if (step == 0) {
		bool off = !now || k.cut >= 1; /* cut through: the left piece falls away */
		float ft = !now ? 99 : k.hand == H_ACT ? k.ht : k.cut >= 1 ? 99 : 0;
		skel_pose(mdl[M_PIECE0], off ? anim[A_CUT] : NULL, ft, false);
		put(mdl[M_PIECE0], view, NULL, k.saw_x - 8.75f, 15, k.saw_z);
		put(mdl[M_PIECE1], view, NULL, k.saw_x + 8.75f, 15, k.saw_z);
		if (off) return;
		int g = (int)(k.cut * GROOVES);
		put(groove[g < GROOVES ? g : GROOVES - 1], view, NULL, k.saw_x, 15, k.saw_z);
		if (h == H_IDLE) return;
		C3D_FVec b = blade();
		skel_pose(mdl[M_SAW], anim[h == H_IN ? A_SAW_IN : h == H_OUT ? A_SAW_OUT : A_SAW_CUT], h == H_HOLD ? k.swing : k.ht * 2, h == H_HOLD);
		put(mdl[M_SAW], view, NULL, b.x, b.y, b.z);
	} else if (tool(step) == T_TIE) {
		for (int i = 0; i < 2; i++) put(mdl[M_BEAM0 + i], view, job.beam[i], ox, SOZAI_Y, SOZAI_Z);
		put(mdl[M_SHADOW], view, NULL, ox, SOZAI_Y, SOZAI_Z);
		int n = now ? k.knots : 0;
		for (int i = 0; i < n; i++) put(rope[i], view, NULL, ox, SOZAI_Y, SOZAI_Z);
		if (n < KNOTS) {
			skel_pose(mdl[M_PULL], anim[A_PULL8 + job.knot[n].anim - 8], h == H_ACT ? k.ht : 0, false);
			put(mdl[M_PULL], view, job.knot[n].m, ox, SOZAI_Y, SOZAI_Z);
		}
	} else {
		put(mdl[M_UNDER], view, job.node[0], ox, 0, 0);
		for (int i = 0; i < PEGS; i++) {
			C3D_FVec s = apply(job.node[1 + i], 0, 0, k.shift[i]), b = peg_base(i);
			float m[12];
			memcpy(m, job.node[1 + i], sizeof(m));
			m[3] = s.x; m[7] = s.y; m[11] = s.z;
			put(mdl[M_PLANK], view, m, ox, 0, 0);
			C3D_Mtx mv = *view;
			Mtx_Translate(&mv, b.x + ox, b.y, b.z, true);
			Mtx_RotateZ(&mv, k.lean[i][2], true);
			Mtx_RotateY(&mv, k.lean[i][1], true);
			Mtx_RotateX(&mv, k.lean[i][0], true);
			Mtx_Translate(&mv, 0, -0.8f * (k.need[i] - k.hits[i]) / k.need[i], 0, true);
			render_mesh(skel_mesh(mdl[M_PEG]), &mv);
		}
		if (h == H_IDLE) return;
		C3D_FVec t = mark(k.peg);
		int a = h == H_IN ? A_IN : h == H_OUT ? A_OUT : h == H_ACT ? A_UP : h == H_ACT2 || h == H_END ? A_DOWN : A_IN;
		skel_pose(mdl[M_HAMMER], anim[a], h == H_HOLD ? 99 : k.ht * (h == H_ACT || h == H_ACT2 || h == H_END ? 4 : 2), false);
		put(mdl[M_HAMMER], view, NULL, t.x, t.y, t.z);
	}
}

void carp_draw3d(C3D_RenderTarget *target)
{
	if (k.st == K_OFF) return;
	float c[6];
	camera(c);
	C3D_Mtx proj, view;
	Mtx_PerspTilt(&proj, C3D_AngleFromDegrees(FOVY), C3D_AspectRatioBot, 0.5f, 500.0f, false);
	Mtx_LookAt(&view, FVec3_New(c[0], c[1], c[2]), FVec3_New(c[3], c[4], c[5]), FVec3_New(0, 1, 0), false);
	C3D_FrameDrawOn(target);
	render_begin3d(&proj);
	render_set_light((const float[3]){ 1.0f, 1.0f, 1.0f });
	render_set_alpha(1.0f);
	put(mdl[M_GROUND], &view, NULL, 0, 0, 0);
	if (k.st == K_SLIDE) { draw_step(0, &view); draw_step(1, &view); }
	else draw_step(k.step, &view);
}

static void img_c(C2D_SpriteSheet s, int i, float x, float y, float sx, float sy, float rot)
{
	C2D_DrawImageAtRotated(C2D_SpriteSheetGetImage(s, i), x, y, 0.5f, rot, NULL, sx, sy);
}

void carp_draw(void)
{
	if (k.st == K_OFF) return;
	static const u8 order[3] = { I_CUT, I_TIE, I_PEGS };
	time_bar_draw(timer, k.left / job.limit[k.stage]);
	if (k.st == K_TITLE) { img_c(art, I_TITLE, 160, 120, 0.5f, 0.5f, 0); return; }
	if (k.st == K_DONE) { img_c(common, 2, 160, 120, 0.5f, 0.5f, 0); return; } /* G_F_KANSEI "Completed" */
	if (k.st == K_FAIL) { img_c(art, I_FAILED, 160, 120, 0.5f, 0.5f, 0); return; }
	if (k.st != K_WORK) return;
	float x, y;
	const int t = tool(k.step);
	if (k.hand == H_IDLE)
		for (int i = t == T_TIE ? k.knots : 0; i < (t == T_PEG ? PEGS : t == T_TIE ? k.knots + 1 : 1); i++) {
			if (t == T_PEG && !k.hits[i]) continue;
			project(mark(i), &x, &y);
			img_c(art, I_RING, x, y, 0.5f, 0.5f, 0);
		}
	if (t == T_TIE && k.hand <= H_HOLD && k.knots < KNOTS) { /* the arrow: which way to pull */
		static const float dir[4][3] = { { -1, 0, -1 }, { 1, 0, 1 }, { 0, -1, 0 }, { 0, 1, 2 } }; /* x, y, quarter turns from up */
		const float *d = dir[job.knot[k.knots].way], r = d[2] * (float)M_PI / 2;
		project(mark(k.knots), &x, &y);
		img_c(art, I_SHAFT, x + d[0] * 22, y + d[1] * 22, 0.4f, 0.8f, r);
		img_c(art, I_HEAD, x + d[0] * 46, y + d[1] * 46, 0.45f, 0.45f, r);
	}
	if (k.t < ORDER_TIME) img_c(art, order[t], 160, 212, 0.5f, 0.5f, 0);
}
