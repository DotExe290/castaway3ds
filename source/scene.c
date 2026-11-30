/* In-engine cutscene player, a port of the Wii CttScene system (main.dol), playing romfs/scene/<id>/scene.csc
 * written by tools/scene.py. Track maths and timing cite the Wii functions they follow; see docs/asset_map.md. */
#include "common.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { T_ROOT = 0, T_MDL = 1, T_EFF = 2, T_MSG = 3, T_CAM = 4, T_FADE = 5, T_SND = 6 };
#define POS_SCALE    10.0f   /* r2-0x5ec4: TSB translations are stored at 1/10 */
#define PROP_SCALE   0.1f    /* r2-0x5f44: FUN_8010d82c scales prop (kind -1) models */
#define FADE_MAX     255.0f  /* r2-0x5f78 */
#define VOLUME_MAX   100.0f  /* r2-0x5ee8 */
#define SCENE_FOVY   22.5f   /* r2-0x5fcc, CttScene init FUN_8010708c */
#define SCENE_NEAR   2.0f    /* r2-0x5fc0 */
#define FAR_SHIP     22000.0f/* r2-0x5fe8: area index 0x1a (Area71), FUN_801058a4 */
#define FAR_DEFAULT  11000.0f/* r2-0x5fe4 */
#define MAX_SLOTS    32
#define MAX_ANIMS    24
#define SND_CH_FIRST 1       /* scene Snd tracks use NDSP channels 1..13 (0 = SFX, 23 = BGM) */
#define SND_CH_COUNT 13 /* 1..13: 14-16 and 20-22 are grass, fire, rain and the beach ambience */

typedef struct { float t0, t1; u32 interp; s32 bone; u32 nkeys; s32 anim; u32 loop, blend, force, start, nexpr; const u8 *expr; const float *keys; } Seg;
typedef struct { float t0, t1; u32 a, b, c; } Entry;     /* Fade {type, enabled}, Snd {mode, volume, ramp} */
typedef struct { float t0, t1; u32 mode, speaker; const char *text; } Line;
typedef struct {
	u32 type; s32 parent, slot, clip;
	u32 nseg, n;
	Seg *seg; Entry *ent; Line *line;
	int cur;           /* active segment/entry, -1 none */
	float vol_prev;    /* Snd ramp start */
	Expr expr;         /* Mdl eye/mouth state (FUN_8010985c) */
	Mtx34 world, local; /* local: this track's own transform (bone-attached props redo the parent chain at draw) */
	bool has_world;
} Track;
typedef struct { s32 next; float dur; u32 n; Track *t; } Cut;
typedef struct { s32 kind; u32 nanims; Skel *model; Anim *anim[MAX_ANIMS]; int cur_anim; bool loop; float anim_t; } Slot;

static u8 *file;
static Cut *cuts;
static u32 ncuts, nslots;
static Slot slot[MAX_SLOTS];
static Sound *snd[32];
static int cut;
static float t, fade, far_plane;
static struct { bool ok; float p[3], yaw; } last_actor[8]; /* character kinds 0..7: last placement in any cut */
static float sky_w[4] = { 0.0f, 1.0f, 0.0f, 0.0f }; /* in-game scenes: the island's time-of-day sky weights */
void scene_set_sky(const float w[4]) { memcpy(sky_w, w, sizeof(sky_w)); }
static void (*extra_draw)(const C3D_Mtx *view); /* game objects drawn with the stage (the log) */
void scene_set_extra(void (*fn)(const C3D_Mtx *view)) { extra_draw = fn; }
static bool fade_white, done;
static const char *subtitle;
static int subtitle_speaker = -1;

static const u8 *rd(const u8 **p, size_t n) { const u8 *r = *p; *p += n; return r; }
static u32 rd32(const u8 **p) { u32 v; memcpy(&v, *p, 4); *p += 4; return v; }
static float rdf(const u8 **p) { float v; memcpy(&v, *p, 4); *p += 4; return v; }

static void parse_transform(Track *tr, const u8 **p, bool mdl)
{
	tr->nseg = rd32(p);
	tr->seg = calloc(tr->nseg, sizeof(Seg));
	for (u32 s = 0; s < tr->nseg; s++) {
		Seg *g = &tr->seg[s];
		g->t0 = rdf(p); g->t1 = rdf(p); g->interp = rd32(p); g->bone = rd32(p); g->nkeys = rd32(p);
		if (mdl) {
			g->anim = rd32(p); g->loop = rd32(p); g->blend = rd32(p); g->force = rd32(p); g->start = rd32(p);
			g->nexpr = rd32(p); g->expr = rd(p, g->nexpr * 40);
		}
		g->keys = (const float *)rd(p, g->nkeys * 32);
	}
}

void scene_unload(void)
{
	for (u32 c = 0; c < ncuts; c++) {
		for (u32 i = 0; i < cuts[c].n; i++) { free(cuts[c].t[i].seg); free(cuts[c].t[i].ent); free(cuts[c].t[i].line); }
		free(cuts[c].t);
	}
	free(cuts); cuts = NULL; ncuts = 0;
	for (u32 i = 0; i < nslots; i++) {
		skel_free(slot[i].model);
		for (u32 a = 0; a < slot[i].nanims; a++) anim_free(slot[i].anim[a]);
	}
	memset(slot, 0, sizeof(slot)); nslots = 0;
	for (int i = 0; i < SND_CH_COUNT; i++) sound_stop(SND_CH_FIRST + i);
	for (int i = 0; i < 32; i++) { sound_free(snd[i]); snd[i] = NULL; }
	free(file); file = NULL;
}

static void enter_cut(int c)
{
	cut = c;
	for (u32 i = 0; i < cuts[c].n; i++) { cuts[c].t[i].cur = -1; cuts[c].t[i].vol_prev = 0.0f; expr_reset(&cuts[c].t[i].expr); }
}

bool scene_load(const char *id)
{
	char path[96];
	scene_unload();
	snprintf(path, sizeof(path), "romfs:/scene/%s/scene.csc", id);
	size_t size;
	file = read_file(path, &size);
	if (!file || memcmp(file, "CSCN", 4)) return false;
	const u8 *p = file + 4;
	nslots = rd32(&p); ncuts = rd32(&p);
	u32 first = rd32(&p);
	if (nslots > MAX_SLOTS) return false;
	for (u32 i = 0; i < nslots; i++) {
		slot[i].kind = rd32(&p); slot[i].nanims = rd32(&p); slot[i].cur_anim = -1;
		if (slot[i].nanims > MAX_ANIMS) return false;
		char tex[96];
		if (slot[i].kind == -1) {
			snprintf(path, sizeof(path), "romfs:/scene/%s/slot_%02lu.cskn", id, (unsigned long)i);
			snprintf(tex, sizeof(tex), "romfs:/scene/%s/slot_%02lu", id, (unsigned long)i);
		} else {
			snprintf(path, sizeof(path), "romfs:/chr/kind%ld.cskn", (long)slot[i].kind);
			snprintf(tex, sizeof(tex), "romfs:/chr/kind%ld", (long)slot[i].kind);
		}
		slot[i].model = skel_load(path, tex); /* shortcut: kind 0x7f (external model) has no file and stays hidden */
		for (u32 a = 0; a < slot[i].nanims; a++) {
			snprintf(path, sizeof(path), "romfs:/scene/%s/slot_%02lu_%02lu.canm", id, (unsigned long)i, (unsigned long)a);
			slot[i].anim[a] = anim_load(path);
		}
	}
	for (int i = 0; i < 32; i++) {
		snprintf(path, sizeof(path), "romfs:/scene/%s/snd_%02d.cdsp", id, i);
		snd[i] = sound_load(path);
	}
	const u32 *offs = (const u32 *)p;
	cuts = calloc(ncuts, sizeof(Cut));
	for (u32 c = 0; c < ncuts; c++) {
		const u8 *q = file + offs[c];
		Cut *ct = &cuts[c];
		ct->next = rd32(&q); ct->dur = rdf(&q); ct->n = rd32(&q);
		ct->t = calloc(ct->n, sizeof(Track));
		for (u32 i = 0; i < ct->n; i++) {
			Track *tr = &ct->t[i];
			tr->type = rd32(&q); tr->parent = rd32(&q);
			switch (tr->type) {
			case T_ROOT: case T_CAM: parse_transform(tr, &q, false); break;
			case T_MDL: tr->slot = rd32(&q); parse_transform(tr, &q, true); break;
			case T_FADE:
				tr->n = rd32(&q); tr->ent = calloc(tr->n, sizeof(Entry));
				for (u32 k = 0; k < tr->n; k++) { tr->ent[k].t0 = rdf(&q); tr->ent[k].t1 = rdf(&q); tr->ent[k].a = rd32(&q); tr->ent[k].b = rd32(&q); }
				break;
			case T_SND:
				tr->clip = rd32(&q); tr->n = rd32(&q); tr->ent = calloc(tr->n, sizeof(Entry));
				for (u32 k = 0; k < tr->n; k++) {
					Entry *e = &tr->ent[k];
					e->t0 = rdf(&q); e->t1 = rdf(&q); e->a = rd32(&q); e->b = rd32(&q); e->c = rd32(&q);
				}
				break;
			case T_MSG:
				tr->n = rd32(&q); tr->line = calloc(tr->n, sizeof(Line));
				for (u32 k = 0; k < tr->n; k++) {
					Line *l = &tr->line[k];
					l->t0 = rdf(&q); l->t1 = rdf(&q); l->mode = rd32(&q); l->speaker = rd32(&q);
					u32 len = rd32(&q);
					l->text = (const char *)rd(&q, len);
				}
				break;
			default: break; /* Eff / Light: not ported yet */
			}
		}
	}
	far_plane = (id[0] == '7' && id[1] == '1') ? FAR_SHIP : FAR_DEFAULT;
	t = 0.0f; fade = 0.0f; fade_white = false; done = false; subtitle = NULL;
	memset(last_actor, 0, sizeof(last_actor));
	enter_cut(first);
	return true;
}

/* Sample a transform segment, FUN_8010d03c: Hermite (interp 1) or linear position, C_QUATSlerp rotation. */
static void sample_segment(const Seg *g, float time, Mtx34 *out)
{
	int nk = g->nkeys, i = 0;
	const float *k = g->keys;
	if (nk == 1) i = 0;
	else if (time >= g->t1) i = nk - 2;
	else while (i < nk - 2 && k[(i + 1) * 8] <= time) i++;
	const float *a = k + i * 8, *b = k + (nk > 1 ? i + 1 : i) * 8;
	float span = b[0] - a[0];
	float f = span > 0.0f ? (time - a[0]) / span : 0.0f;
	if (f < 0.0f) f = 0.0f;
	if (f > 1.0f) f = 1.0f;
	float pos[3];
	if (g->interp && nk > 1) {
		float f2 = f * f, f3 = f2 * f;
		float h01 = 3.0f * f2 - 2.0f * f3, h00 = 1.0f - h01, h10 = f3 - 2.0f * f2 + f, h11 = f3 - f2;
		for (int c = 0; c < 3; c++) {
			float d = b[1 + c] - a[1 + c];
			float m1 = (i + 1 == nk - 1) ? d : (b[8 + 1 + c] - a[1 + c]) * (span / (b[8] - a[0]));
			float m0 = (i == 0) ? d : (b[1 + c] - a[-8 + 1 + c]) * (span / (b[0] - a[-8]));
			pos[c] = h11 * m1 + h10 * m0 + h00 * a[1 + c] + h01 * b[1 + c];
		}
	} else {
		for (int c = 0; c < 3; c++) pos[c] = a[1 + c] + (b[1 + c] - a[1 + c]) * f;
	}
	float qa[4], qb[4], q[4];
	memcpy(qa, a + 4, 16); memcpy(qb, b + 4, 16);
	if (qa[0] + qa[1] + qa[2] + qa[3] == 0.0f) qa[3] = 1.0f; /* all-zero quaternion = identity */
	if (qb[0] + qb[1] + qb[2] + qb[3] == 0.0f) qb[3] = 1.0f;
	quat_slerp(q, qa, qb, f);
	mtx_quat(out, q);
	for (int r = 0; r < 3; r++) out->m[r][3] = pos[r] * POS_SCALE;
}

static int active(float t0, float t1) { return t >= t0 && t <= t1; }

static void set_anim(Slot *s, const Seg *g)
{
	/* FUN_8010ab68: restart only when the clip changes or 'force' is set.
	 * shortcut: no crossfade (blend frames x 2.0, r2-0x5f20); start frame / 30 assumes the 30 fps logic rate. */
	if (g->anim == s->cur_anim && !g->force) return;
	s->cur_anim = g->anim;
	s->loop = g->loop != 0;
	s->anim_t = g->start / 30.0f;
}

/* Returns false once the last cut has finished. */
static float tex_t; /* material texture-animation clock (runs across cuts) */

static void note_actors(void)
{
	const Cut *ct = &cuts[cut];
	for (u32 i = 0; i < ct->n; i++) {
		const Track *tr = &ct->t[i];
		if (tr->type != T_MDL || !tr->has_world || tr->cur < 0 || tr->slot < 0 || (u32)tr->slot >= nslots) continue;
		int k = slot[tr->slot].kind;
		if (k < 0 || k >= 8) continue;
		for (int c = 0; c < 3; c++) last_actor[k].p[c] = tr->world.m[c][3];
		last_actor[k].yaw = atan2f(tr->world.m[0][2], tr->world.m[2][2]);
		last_actor[k].ok = true;
	}
}

bool scene_update(float dt)
{
	if (done || !cuts) return false;
	t += dt;
	tex_t += dt;
	while (t >= cuts[cut].dur) { /* Root end -> next cut (CttScene calc FUN_80107538) */
		t -= cuts[cut].dur;
		if (cuts[cut].next < 0 || (u32)cuts[cut].next >= ncuts) { done = true; return false; }
		enter_cut(cuts[cut].next);
	}
	Cut *ct = &cuts[cut];
	for (u32 i = 0; i < ct->n; i++) {
		Track *tr = &ct->t[i];
		Track *par = (tr->parent >= 0 && (u32)tr->parent < i) ? &ct->t[tr->parent] : NULL;
		if (tr->type == T_ROOT || tr->type == T_CAM || tr->type == T_MDL) {
			int s = -1;
			for (u32 k = 0; k < tr->nseg; k++) if (active(tr->seg[k].t0, tr->seg[k].t1)) { s = k; break; }
			Mtx34 local;
			if (s >= 0) sample_segment(&tr->seg[s], t, &local);
			else { memset(&local, 0, sizeof(local)); local.m[0][0] = local.m[1][1] = local.m[2][2] = 1.0f; }
			tr->local = local; /* bone-attached segments are re-parented to the parent model's bone when drawn */
			if (par && par->has_world) mtx_mul(&tr->world, &par->world, &local);
			else tr->world = local;
			tr->has_world = true;
			if (tr->type == T_MDL && tr->slot >= 0 && (u32)tr->slot < nslots) {
				Slot *sl = &slot[tr->slot];
				if (s >= 0 && s != tr->cur) { set_anim(sl, &tr->seg[s]); tr->expr.entry = -1; tr->expr.mode = 0; } /* segment change resets expressions (+0x10c/+0x10d) */
				if (s >= 0 && sl->cur_anim >= 0) sl->anim_t += dt;
				if (s >= 0) expr_update(&tr->expr, tr->seg[s].expr, tr->seg[s].nexpr, t, dt);
			}
			tr->cur = s;
		} else if (tr->type == T_FADE) { /* FUN_80108c50 */
			int e = -1;
			for (u32 k = 0; k < tr->n; k++) if (active(tr->ent[k].t0, tr->ent[k].t1)) { e = k; break; }
			if (e < 0 && tr->cur >= 0) { /* leaving an entry holds its end value */
				const Entry *o = &tr->ent[tr->cur];
				fade = (o->b != 1) ? 0.0f : (o->a == 0 || o->a == 2) ? 0.0f : FADE_MAX;
			}
			if (e >= 0) {
				const Entry *n = &tr->ent[e];
				float f = (t - n->t0) / (n->t1 - n->t0);
				fade = (n->b != 1) ? 0.0f : (n->a == 0 || n->a == 2) ? FADE_MAX - FADE_MAX * f : FADE_MAX * f;
				fade_white = n->a >= 2; /* shortcut: types 2/3 as white is inferred from the +0x9e8 colour flag */
			}
			tr->cur = e;
		} else if (tr->type == T_SND) { /* FUN_8010c93c */
			int e = -1, ch = SND_CH_FIRST + (int)(i % SND_CH_COUNT);
			for (u32 k = 0; k < tr->n; k++) if (active(tr->ent[k].t0, tr->ent[k].t1)) { e = k; break; }
			if (e >= 0 && e != tr->cur) {
				const Entry *n = &tr->ent[e];
				if (n->a == 2) sound_stop(ch);
				else if (!n->c && tr->clip >= 0 && tr->clip < 32) sound_play(snd[tr->clip], ch, n->a == 1, n->b / VOLUME_MAX);
			}
			if (e >= 0 && tr->ent[e].c) { /* volume ramp from the previous entry's level */
				const Entry *n = &tr->ent[e];
				float v = tr->vol_prev + (n->b - tr->vol_prev) * (t - n->t0) / (n->t1 - n->t0);
				if (n->b == 0 && v <= 0.0f) sound_stop(ch); else sound_volume(ch, v / VOLUME_MAX);
			}
			if (e >= 0) tr->vol_prev = tr->ent[e].b;
			tr->cur = e;
		} else if (tr->type == T_MSG) { /* FUN_8010b0bc / FUN_8010b354: mode 0 opens a line, 1 closes */
			for (u32 k = 0; k < tr->n; k++)
				if (active(tr->line[k].t0, tr->line[k].t1) && (int)k != tr->cur) {
					subtitle = tr->line[k].mode == 0 && tr->line[k].text[0] ? tr->line[k].text : NULL;
					subtitle_speaker = (int)tr->line[k].speaker;
					tr->cur = k;
				}
		}
	}
	note_actors(); /* where each character stands, for play to resume there */
	return true;
}

void scene_draw(C3D_RenderTarget *top, const Mesh *stage, const Mesh *objs)
{
	Cut *ct = &cuts[cut];
	const Track *cam = NULL;
	for (u32 i = 0; i < ct->n && !cam; i++) if (ct->t[i].type == T_CAM && ct->t[i].has_world) cam = &ct->t[i];
	C3D_Mtx proj, view, model, mv;
	Mtx_PerspTilt(&proj, C3D_AngleFromDegrees(SCENE_FOVY), C3D_AspectRatioTop, SCENE_NEAR, far_plane, false);
	if (cam) { /* FUN_80107538: eye = translation, looks along +Z, up = Y (axes normalised, FUN_8010d89c) */
		const Mtx34 *w = &cam->world;
		C3D_FVec eye = FVec3_New(w->m[0][3], w->m[1][3], w->m[2][3]);
		C3D_FVec z = FVec3_Normalize(FVec3_New(w->m[0][2], w->m[1][2], w->m[2][2]));
		C3D_FVec y = FVec3_Normalize(FVec3_New(w->m[0][1], w->m[1][1], w->m[2][1]));
		Mtx_LookAt(&view, eye, FVec3_Add(eye, z), y, false);
	} else Mtx_Identity(&view);

	C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
	C3D_FrameDrawOn(top);
	render_begin3d(&proj);
	if (!stage && cam) { /* the opening (ship, lifeboat, open sea) is at night: the island's night sky, entry 3 (stars) */
		static const float night[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		sky_draw(&view, cam->world.m[0][3], cam->world.m[1][3], cam->world.m[2][3], night);
	}
	if (stage) {
		/* in-game scenes play at the island's current time of day, as gameplay does (sky, stage light, character light)
		 * shortcut: CttSceneLight tracks are not ported; the gameplay light mix (FUN_800c8958) is used */
		float lit[3];
		if (cam) sky_draw(&view, cam->world.m[0][3], cam->world.m[1][3], cam->world.m[2][3], sky_w);
		light_mix(0, sky_w, lit);
		render_set_light(lit);
		render_texanim(osGetTime(), true);
		/* A low shot from under the sand (0005 cut 5, camera 3 below the root, looking up at Aidan): the Wii culls the
		 * terrain's back faces (GX front = clockwise, as the stage's winding vs its normals shows), so the ground is
		 * see-through from below. shortcut: per-material GX cull mode is not ported; back faces are culled on the
		 * whole stage, only while the camera is under the ground. */
		float gy;
		bool under = cam && ground_height(cam->world.m[0][3], cam->world.m[2][3], cam->world.m[1][3] + 200.0f, &gy) && cam->world.m[1][3] < gy;
		if (under) C3D_CullFace(GPU_CULL_FRONT_CCW); /* the 3DS projection mirrors screen winding: the Wii back faces are CW here */
		render_mesh(stage, &view);
		if (under) C3D_CullFace(GPU_CULL_NONE);
		render_texanim(0, false);
		if (objs) render_mesh(objs, &view);
		if (extra_draw) extra_draw(&view);
		sea_draw(&view);
		light_mix(1, sky_w, lit);
		render_set_light(lit);
	}
	for (u32 i = 0; i < ct->n; i++) {
		const Track *tr = &ct->t[i];
		if (tr->type != T_MDL || tr->cur < 0 || tr->slot < 0 || (u32)tr->slot >= nslots) continue;
		Slot *sl = &slot[tr->slot];
		if (!sl->model) continue;
		const Anim *a = (sl->cur_anim >= 0 && (u32)sl->cur_anim < sl->nanims) ? sl->anim[sl->cur_anim] : NULL;
		skel_pose(sl->model, a, sl->anim_t, sl->loop); /* no clip (held props such as the coconut in 0002): bind pose, so the skinned mesh is built */
		skel_set_expression(sl->model, tr->expr.frame[0], tr->expr.frame[1]);
		skel_tex_anim(sl->model, tex_t);
		float s = sl->kind == -1 ? PROP_SCALE : 1.0f;
		Mtx34 w = tr->world;
		const Seg *sg = &tr->seg[tr->cur];
		if (sg->bone >= 0 && tr->parent >= 0 && (u32)tr->parent < i) { /* held prop: parent world x its bone x local */
			const Track *pt = &ct->t[tr->parent];
			Mtx34 bw, pw;
			if (pt->type == T_MDL && pt->slot >= 0 && (u32)pt->slot < nslots && slot[pt->slot].model
			    && skel_bone_world(slot[pt->slot].model, sg->bone, &bw)) {
				mtx_mul(&pw, &pt->world, &bw);
				mtx_mul(&w, &pw, &tr->local);
			}
		}
		Mtx_Identity(&model);
		for (int r = 0; r < 3; r++) {
			model.r[r].x = w.m[r][0] * s; model.r[r].y = w.m[r][1] * s;
			model.r[r].z = w.m[r][2] * s; model.r[r].w = w.m[r][3];
		}
		Mtx_Multiply(&mv, &view, &model);
		render_mesh(skel_mesh(sl->model), &mv);
	}
	render_set_light((const float[3]){ 1.0f, 1.0f, 1.0f });
	C2D_Prepare();
	C2D_SceneBegin(top);
	if (fade > 0.0f) {
		u8 c = fade_white ? 255 : 0;
		C2D_DrawRectSolid(0, 0, 0.9f, 400, 240, C2D_Color32(c, c, c, (u8)fade));
	}
}

const char *scene_subtitle(void) { return subtitle; }
int scene_subtitle_speaker(void) { return subtitle_speaker; }

/* Where a character (slot kind, 0 = Aidan, 2 = Hobo) stands in the last updated cut: world position and facing
 * (atan2 of its model z axis, the player's yaw convention). The story places the player there after the scene. */
bool scene_actor_pos(int kind, float out[3], float *yaw)
{
	if (kind < 0 || kind >= 8 || !last_actor[kind].ok) return false;
	memcpy(out, last_actor[kind].p, sizeof(last_actor[kind].p));
	*yaw = last_actor[kind].yaw;
	return true;
}

/* Debug skip: jump to the last cut's end so the scene's final positions are what play resumes from. */
void scene_skip_to_end(void)
{
	if (!cuts) return;
	for (int guard = 0; guard < 64; guard++) { /* each remaining cut at its last frame: placements are noted */
		t = cuts[cut].dur - 0.001f;
		scene_update(0.0f);
		if (cuts[cut].next < 0 || (u32)cuts[cut].next >= ncuts) break;
		enter_cut(cuts[cut].next);
	}
	done = true;
}
