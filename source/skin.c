/* Skeletal animation + CPU skinning, ported from the Wii zan engine (main.dol). */
#include "common.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char name[32]; s32 parent; float local[12]; } BoneFile;
typedef struct { float sv[3], sn[3], uv[2]; u8 rgba[4]; u8 bone[4]; float w[4]; } SkinVert; /* 56 B, tools/zmb.py */

struct Skel {
	int nbones, nvert, nidx;
	BoneFile *bones;
	Mtx34 *inv_bind, *local, *world, *prev_skin; /* prev_skin: last frame's skin matrices (change detection) */
	Mtx34 *last_local; /* last frame's posed locals, for crossfades */
	float fade, fade_step; /* crossfade weight of last_local, falling to 0 */
	u8 *changed;
	bool posed;
	SkinVert *src;
	Mesh mesh;
	u32 (*expr)[2 + 2 * SKIN_MAX_FRAMES]; /* per batch: channel (1 eyes, 2 mouth, 0 free-running), count, frames, key end ticks */
	Vertex *vbo[2];
	int cur;
};

typedef struct { char name[48]; u32 count[3], off[3]; } TrackFile;
struct Anim { float length; u32 ntracks; TrackFile *tracks; u8 *data; };

void mtx_mul(Mtx34 *o, const Mtx34 *a, const Mtx34 *b) /* PSMTXConcat 0x80214278 */
{
	Mtx34 r;
	for (int i = 0; i < 3; i++)
		for (int j = 0; j < 4; j++)
			r.m[i][j] = a->m[i][0] * b->m[0][j] + a->m[i][1] * b->m[1][j] + a->m[i][2] * b->m[2][j] + (j == 3 ? a->m[i][3] : 0.0f);
	*o = r;
}

static void mtx_inverse(Mtx34 *o, const Mtx34 *a) /* PSMTXInverse 0x80214394 */
{
	float det = a->m[0][0] * (a->m[1][1] * a->m[2][2] - a->m[1][2] * a->m[2][1])
	          - a->m[0][1] * (a->m[1][0] * a->m[2][2] - a->m[1][2] * a->m[2][0])
	          + a->m[0][2] * (a->m[1][0] * a->m[2][1] - a->m[1][1] * a->m[2][0]);
	float id = 1.0f / det;
	Mtx34 r;
	for (int i = 0; i < 3; i++)
		for (int j = 0; j < 3; j++)
			r.m[i][j] = (a->m[(j + 1) % 3][(i + 1) % 3] * a->m[(j + 2) % 3][(i + 2) % 3]
			           - a->m[(j + 1) % 3][(i + 2) % 3] * a->m[(j + 2) % 3][(i + 1) % 3]) * id;
	for (int i = 0; i < 3; i++)
		r.m[i][3] = -(r.m[i][0] * a->m[0][3] + r.m[i][1] * a->m[1][3] + r.m[i][2] * a->m[2][3]);
	*o = r;
}

/* PSMTXQuat 0x802147f8: quaternion (x, y, z, w) -> rotation part, translation zeroed. */
void mtx_quat(Mtx34 *o, const float q[4])
{
	float x = q[0], y = q[1], z = q[2], w = q[3];
	float s = 2.0f / (x * x + y * y + z * z + w * w);
	o->m[0][0] = 1 - s * (y * y + z * z); o->m[0][1] = s * (x * y - w * z); o->m[0][2] = s * (x * z + w * y); o->m[0][3] = 0;
	o->m[1][0] = s * (x * y + w * z); o->m[1][1] = 1 - s * (x * x + z * z); o->m[1][2] = s * (y * z - w * x); o->m[1][3] = 0;
	o->m[2][0] = s * (x * z - w * y); o->m[2][1] = s * (y * z + w * x); o->m[2][2] = 1 - s * (x * x + y * y); o->m[2][3] = 0;
}

/* C_QUATSlerp 0x802157a4: flips on negative dot (r2-0x3c4c = 0.0), linear when dot > 0.99999 (r2-0x3c44). */
void quat_slerp(float o[4], const float a[4], const float b[4], float t)
{
	float cosom = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
	float tq = 1.0f, ta, tb;
	if (cosom < 0.0f) { cosom = -cosom; tq = -tq; }
	if (cosom > 0.99999f) { ta = 1.0f - t; tb = tq * t; }
	else {
		float om = acosf(cosom), sinom = sinf(om);
		ta = sinf((1.0f - t) * om) / sinom;
		tb = tq * (sinf(t * om) / sinom);
	}
	for (int i = 0; i < 4; i++) o[i] = ta * a[i] + tb * b[i];
}

/* Key sampler shared by FUN_801d3078 (T), FUN_801d3218 (R), FUN_801d33cc (S).
 * Keys are {t, v[n]}; holds the single/last key, interpolates between keys, and when looping
 * blends last -> first over (length - t_last). */
static void sample(const float *keys, int count, int n, float t, float length, bool loop, float *out)
{
	int stride = n + 1, k = 0;
	while (k < count && keys[k * stride] <= t) k++;
	k = k > 0 ? k - 1 : 0;
	const float *a = keys + k * stride, *b;
	float f;
	if (count < 2) { memcpy(out, keys + 1, n * sizeof(float)); return; }
	if (k < count - 1) { b = a + stride; f = (t - a[0]) / (b[0] - a[0]); }
	else if (!loop) { memcpy(out, a + 1, n * sizeof(float)); return; }
	else { b = keys; f = (t - a[0]) / (length - a[0]); }
	if (t < a[0]) f = 0.0f;
	if (n == 4) quat_slerp(out, a + 1, b + 1, f);
	else for (int i = 0; i < n; i++) out[i] = a[i + 1] + (b[i + 1] - a[i + 1]) * f; /* FUN_801bff10 */
}

Skel *skel_load(const char *path, const char *tex_prefix)
{
	size_t size;
	u8 *d = read_file(path, &size);
	if (!d || memcmp(d, "CSKN", 4)) { free(d); return NULL; }
	u32 h[6];
	memcpy(h, d + 4, sizeof(h)); /* ver, nbones, ntex, nbatch, nvert, nidx */
	Skel *s = calloc(1, sizeof(Skel));
	s->nbones = h[1]; s->nvert = h[4]; s->nidx = h[5];
	u8 *p = d + 28;
	s->bones = malloc(s->nbones * sizeof(BoneFile));
	memcpy(s->bones, p, s->nbones * sizeof(BoneFile)); p += s->nbones * sizeof(BoneFile);
	p += h[2] * 32; /* texture names */
	s->mesh.nbatch = h[3];
	s->mesh.batch = malloc(h[3] * sizeof(Batch));
	memcpy(s->mesh.batch, p, h[3] * sizeof(Batch)); p += h[3] * sizeof(Batch);
	s->src = malloc(s->nvert * sizeof(SkinVert));
	memcpy(s->src, p, s->nvert * sizeof(SkinVert)); p += s->nvert * sizeof(SkinVert);
	s->mesh.idx = linearAlloc((s->nidx ? s->nidx : 1) * sizeof(u16)); /* camera rigs have no geometry */
	if (!s->mesh.idx) { free(d); skel_free(s); return NULL; } /* out of GPU memory: fail the load, never write NULL */
	memcpy(s->mesh.idx, p, s->nidx * sizeof(u16));
	GSPGPU_FlushDataCache(s->mesh.idx, s->nidx * sizeof(u16));
	p += s->nidx * sizeof(u16);
	s->expr = malloc(h[3] * sizeof(*s->expr));
	if ((size_t)(p - d) + h[3] * sizeof(*s->expr) <= size) memcpy(s->expr, p, h[3] * sizeof(*s->expr));
	else memset(s->expr, 0, h[3] * sizeof(*s->expr));
	free(d);

	s->local = malloc(s->nbones * sizeof(Mtx34));
	s->world = malloc(s->nbones * sizeof(Mtx34));
	s->inv_bind = malloc(s->nbones * sizeof(Mtx34));
	s->prev_skin = malloc(s->nbones * sizeof(Mtx34));
	s->last_local = calloc(s->nbones ? s->nbones : 1, sizeof(Mtx34));
	s->changed = malloc(s->nbones ? s->nbones : 1);
	/* bind pose world, inverted once: FUN_801ccc88 captures it with PSMTXInverse on first calc */
	for (int i = 0; i < s->nbones; i++) {
		memcpy(s->local[i].m, s->bones[i].local, sizeof(Mtx34));
		if (s->bones[i].parent >= 0) mtx_mul(&s->world[i], &s->world[s->bones[i].parent], &s->local[i]);
		else s->world[i] = s->local[i];
		mtx_inverse(&s->inv_bind[i], &s->world[i]);
	}
	for (int i = 0; i < 2; i++) s->vbo[i] = linearAlloc((s->nvert ? s->nvert : 1) * sizeof(Vertex));
	if (!s->vbo[0] || !s->vbo[1]) { skel_free(s); return NULL; }
	s->mesh.vbo = s->vbo[0];
	BufInfo_Init(&s->mesh.buf);
	BufInfo_Add(&s->mesh.buf, s->vbo[0], sizeof(Vertex), 4, 0x3210);
	/* the frame lists can reach past the header's texture count (Aidan: 24 names, last mouth frame = texture 24):
	 * load every texture a frame uses, or that mouth frame drew untextured (user: mouth flicker in cutscenes) */
	int ntex = h[2];
	for (u32 i = 0; i < h[3]; i++)
		for (u32 k = 0; k < s->expr[i][1] && k < SKIN_MAX_FRAMES; k++)
			if ((int)s->expr[i][2 + k] >= ntex) ntex = s->expr[i][2 + k] + 1;
	mesh_load_textures(&s->mesh, tex_prefix, ntex);
	/* Eye / mouth frames are a second pass over the whole head on UV set 2 (FUN_801c7e58); only their own patch may
	 * show, so they clamp to a clear border instead of repeating (repeating tiled the eyes onto the mouth). */
	for (int i = 0; i < s->mesh.nbatch; i++) {
		u32 ch = s->expr[i][0], n = s->expr[i][1];
		if (ch != 1 && ch != 2) continue;
		for (u32 k = 0; k < n && k < SKIN_MAX_FRAMES; k++) {
			u32 t = s->expr[i][2 + k];
			if (t < (u32)s->mesh.ntex && s->mesh.tex_ok[t]) {
				s->mesh.tex[t].border = 0;
				C3D_TexSetWrap(&s->mesh.tex[t], GPU_CLAMP_TO_BORDER, GPU_CLAMP_TO_BORDER);
			}
		}
	}
	skel_pose(s, NULL, 0.0f, false);
	return s;
}

Anim *anim_load(const char *path)
{
	size_t size;
	u8 *d = read_file(path, &size);
	if (!d || memcmp(d, "CANM", 4)) { free(d); return NULL; }
	Anim *a = calloc(1, sizeof(Anim));
	memcpy(&a->length, d + 4, 4);
	memcpy(&a->ntracks, d + 8, 4);
	a->tracks = (TrackFile *)(d + 12);
	a->data = d;
	return a;
}

float anim_length(const Anim *a) { return a ? a->length : 0.0f; }

/* Pose evaluation, FUN_801cb3a8 / FUN_801cbaa0: local = PSMTXQuat(R) * scale(S); translation column = T keys,
 * or the bind translation when the track has none. Then world = parent * local, skin = world * inverse(bind)
 * (FUN_801ccc88) and per-vertex weighted blend (FUN_801c7c38). */
void skel_pose(Skel *s, const Anim *a, float t, bool loop)
{
	for (int i = 0; i < s->nbones; i++) memcpy(s->local[i].m, s->bones[i].local, sizeof(Mtx34));
	if (a) {
		if (loop && a->length > 0.0f) t = fmodf(t, a->length);
		else if (t > a->length) t = a->length;
		for (u32 k = 0; k < a->ntracks; k++) {
			const TrackFile *tr = &a->tracks[k];
			int bi = -1;
			for (int i = 0; i < s->nbones; i++)
				if (!strncmp(tr->name, s->bones[i].name, 31)) { bi = i; break; }
			if (bi < 0) continue;
			Mtx34 *m = &s->local[bi];
			float v[4];
			if (tr->count[1]) {
				float tx = m->m[0][3], ty = m->m[1][3], tz = m->m[2][3];
				sample((const float *)(a->data + tr->off[1]), tr->count[1], 4, t, a->length, loop, v);
				mtx_quat(m, v);
				m->m[0][3] = tx; m->m[1][3] = ty; m->m[2][3] = tz;
			}
			if (tr->count[2]) {
				sample((const float *)(a->data + tr->off[2]), tr->count[2], 3, t, a->length, loop, v);
				for (int r = 0; r < 3; r++) for (int c = 0; c < 3; c++) m->m[r][c] *= v[c];
			}
			if (tr->count[0]) {
				sample((const float *)(a->data + tr->off[0]), tr->count[0], 3, t, a->length, loop, v);
				m->m[0][3] = v[0]; m->m[1][3] = v[1]; m->m[2][3] = v[2];
			}
		}
	}
	if (s->fade > 0.0f) { /* crossfade from the last pose (component lerp: fine for the short blend) */
		for (int i = 0; i < s->nbones; i++)
			for (int r = 0; r < 3; r++) for (int c = 0; c < 4; c++)
				s->local[i].m[r][c] += (s->last_local[i].m[r][c] - s->local[i].m[r][c]) * s->fade;
		s->fade -= s->fade_step;
	}
	memcpy(s->last_local, s->local, s->nbones * sizeof(Mtx34));
	for (int i = 0; i < s->nbones; i++) {
		if (s->bones[i].parent >= 0) mtx_mul(&s->world[i], &s->world[s->bones[i].parent], &s->local[i]);
		else s->world[i] = s->local[i];
	}
	Mtx34 *skin = s->local; /* reuse: locals are no longer needed this frame */
	bool any = !s->posed;
	for (int i = 0; i < s->nbones; i++) {
		mtx_mul(&skin[i], &s->world[i], &s->inv_bind[i]);
		s->changed[i] = !s->posed || memcmp(&skin[i], &s->prev_skin[i], sizeof(Mtx34)) != 0;
		any |= s->changed[i];
	}
	if (!any) return; /* nothing moved: keep the current vertex buffer */
	memcpy(s->prev_skin, skin, s->nbones * sizeof(Mtx34));

	/* 3DS: only vertices bound to a moved bone are re-skinned; the rest are copied from the previous buffer
	 * (title beach: two rotating cloud layers out of 5.9k vertices). */
	const Vertex *prev = s->vbo[s->cur];
	bool full = !s->posed;
	s->posed = true;
	s->cur ^= 1;
	Vertex *out = s->vbo[s->cur];
	for (int v = 0; v < s->nvert; v++) {
		const SkinVert *sv = &s->src[v];
		if (!full) {
			bool moved = false;
			for (int k = 0; k < 4; k++) if (sv->w[k] != 0.0f && s->changed[sv->bone[k]]) { moved = true; break; }
			if (!moved) { out[v] = prev[v]; continue; }
		}
		float p[3] = {0}, n[3] = {0};
		for (int k = 0; k < 4; k++) {
			float w = sv->w[k];
			if (w == 0.0f) continue;
			const Mtx34 *m = &skin[sv->bone[k]];
			for (int r = 0; r < 3; r++) {
				p[r] += w * (m->m[r][0] * sv->sv[0] + m->m[r][1] * sv->sv[1] + m->m[r][2] * sv->sv[2] + m->m[r][3]);
				n[r] += w * (m->m[r][0] * sv->sn[0] + m->m[r][1] * sv->sn[1] + m->m[r][2] * sv->sn[2]);
			}
		}
		memcpy(out[v].pos, p, sizeof(p));
		memcpy(out[v].nrm, n, sizeof(n));
		memcpy(out[v].uv, sv->uv, sizeof(sv->uv));
		memcpy(out[v].rgba, sv->rgba, 4);
	}
	GSPGPU_FlushDataCache(out, s->nvert * sizeof(Vertex));
	s->mesh.vbo = out; /* CPU readers (ground lifts, bounds) see the pose just skinned */
	BufInfo_Init(&s->mesh.buf);
	BufInfo_Add(&s->mesh.buf, out, sizeof(Vertex), 4, 0x3210);
}

const Mesh *skel_mesh(const Skel *s) { return &s->mesh; }

void skel_free(Skel *s)
{
	if (!s) return;
	for (int i = 0; i < s->mesh.ntex; i++) if (s->mesh.tex_ok[i]) C3D_TexDelete(&s->mesh.tex[i]);
	free(s->mesh.tex); free(s->mesh.tex_ok); free(s->mesh.batch); free(s->mesh.box);
	linearFree(s->mesh.idx);
	linearFree(s->vbo[0]); linearFree(s->vbo[1]);
	free(s->bones); free(s->src); free(s->local); free(s->world); free(s->inv_bind); free(s->expr); free(s->prev_skin); free(s->last_local); free(s->changed);
	free(s);
}

void anim_free(Anim *a)
{
	if (!a) return;
	free(a->data);
	free(a);
}

/* FUN_801d1a04: lock every material on channel (eyes 1, mouth 2) to a frame of its texture list. */
void skel_set_expression(Skel *s, int eye, int mouth)
{
	for (int i = 0; i < s->mesh.nbatch; i++) {
		u32 ch = s->expr[i][0], n = s->expr[i][1];
		if (!n || (ch != 1 && ch != 2)) continue;
		int f = ch == 1 ? eye : mouth;
		if (f < 0) continue; /* Mdl calc only applies frames >= 0 (FUN_80109084) */
		if ((u32)f >= n) f = n - 1;
		s->mesh.batch[i].tex = s->expr[i][2 + f];
	}
}

/* Free-running material texture animation (Wii main.dol: 0x801ccee8): material +0x30 key count, +0x34 key end
 * ticks at 60/s; the frame is the first key whose end tick is past the looped time. */
void skel_tex_anim(Skel *s, float t)
{
	for (int i = 0; i < s->mesh.nbatch; i++) {
		u32 ch = s->expr[i][0], n = s->expr[i][1];
		const u32 *frames = &s->expr[i][2], *keys = &s->expr[i][2 + SKIN_MAX_FRAMES];
		if (ch != 0 || n < 2 || !keys[n - 1]) continue;
		u32 tick = (u32)(t * 60.0f) % keys[n - 1], k = 0;
		while (k < n - 1 && tick >= keys[k]) k++;
		s->mesh.batch[i].tex = frames[k];
	}
}

/* Cull bounds for a model drawn in its current (static) pose: one box around every vertex, padded by pad on each
 * side (sway room), shared by all its batches (render_mesh skips it when the box is off screen). */
void skel_set_cull_box(Skel *s, float pad)
{
	float b[6] = { 1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f };
	const Vertex *v = s->vbo[s->cur];
	for (int i = 0; i < s->nvert; i++)
		for (int k = 0; k < 3; k++) { if (v[i].pos[k] < b[k]) b[k] = v[i].pos[k]; if (v[i].pos[k] > b[k + 3]) b[k + 3] = v[i].pos[k]; }
	for (int k = 0; k < 3; k++) { b[k] -= pad; b[k + 3] += pad; }
	free(s->mesh.box);
	if (!s->nvert || !(s->mesh.box = malloc(s->mesh.nbatch * sizeof(*s->mesh.box)))) { s->mesh.box = NULL; return; }
	for (int i = 0; i < s->mesh.nbatch; i++) memcpy(s->mesh.box[i], b, sizeof(b));
}

/* World translation of a named node after the last skel_pose. */
bool skel_bone_pos(const Skel *s, const char *name, float out[3])
{
	for (int i = 0; i < s->nbones; i++)
		if (!strncmp(s->bones[i].name, name, 31)) {
			for (int r = 0; r < 3; r++) out[r] = s->world[i].m[r][3];
			return true;
		}
	return false;
}

/* Expression timing, FUN_8010985c. Default (no scripted entry): eye blink sequence [0,2,5,2,0] (r2-0x5f60),
 * 1/30 s per frame (r2-0x5f48) after a 2.0 s wait (r2-0x5f50), timed in seconds. Scripted entries
 * (40 B: t0, t1, eye/mouth period, eye/mouth delay, eye seq[5], mouth seq[7], counts) are timed in 30 fps frames. */
static const u8 default_blink[5] = {0, 2, 5, 2, 0};

void expr_reset(Expr *e)
{
	memset(e, 0, sizeof(*e));
	e->entry = -1;
}

void expr_update(Expr *e, const u8 *entries, int n, float t, float dt)
{
	bool fresh = false;
	int idx = -1;
	for (int k = 0; k < n; k++) {
		float t0, t1;
		memcpy(&t0, entries + k * 40, 4); memcpy(&t1, entries + k * 40 + 4, 4);
		if ((int)(30.0f * t0) <= (int)(30.0f * t) && (int)(30.0f * t) <= (int)(30.0f * t1)) { idx = k; break; }
	}
	if (idx > e->entry) { e->entry = idx; fresh = true; e->mode = 0; }
	if (idx < 0 && e->mode == 2) e->mode = 0;
	if (e->mode == 0) {
		if (fresh) {
			const u8 *en = entries + idx * 40;
			float f[6];
			memcpy(f, en, sizeof(f));
			e->mode = 2;
			e->seq[0] = en + 0x18; e->count[0] = en[0x24]; e->period[0] = f[2]; e->delay[0] = f[4];
			e->seq[1] = en + 0x1d; e->count[1] = en[0x25]; e->period[1] = f[3]; e->delay[1] = f[5];
		} else {
			e->mode = 1;
			e->seq[0] = default_blink; e->count[0] = 5; e->period[0] = 1.0f / 30.0f; e->delay[0] = 2.0f;
			e->count[1] = 0;
		}
		e->timer[0] = e->timer[1] = 0.0f;
	}
	for (int c = 0; c < 2; c++) {
		if (!e->count[c] || e->period[c] <= 0.0f) { e->frame[c] = 0; continue; }
		e->timer[c] += e->mode == 1 ? dt : dt * 30.0f;
		if (e->timer[c] >= e->delay[c]) {
			int i = (int)(e->timer[c] / e->period[c]);
			e->frame[c] = (s8)e->seq[c][i % e->count[c]]; /* 0xff = -1: leave the frame unchanged */
			if (e->period[c] * e->count[c] <= e->timer[c] - e->delay[c]) e->timer[c] = 0.0f;
		}
	}
}

/* Blend the next poses in from the current one over 'frames' frames (motion changes without a pop). */
void skel_crossfade(Skel *s, int frames)
{
	if (!s->posed || frames <= 0) return;
	s->fade = 1.0f;
	s->fade_step = 1.0f / frames;
}

/* Posed world matrix of bone index b (model space), for props held in a character's hand (scene bone attach). */
bool skel_bone_world(const Skel *s, int b, Mtx34 *out)
{
	if (b < 0 || b >= s->nbones) return false;
	*out = s->world[b];
	return true;
}
