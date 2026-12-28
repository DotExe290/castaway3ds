/* Island sky from Stage/bg.bin (tools/convert.py sky()): dome + two cloud layers, drawn before the stage.
 * Wii main.dol: 0x80081870 (load), 0x80081ca8 (dome draw), 0x80081d7c (cloud draw), called from skyDraw in
 * 0x800d438c via 0x8008a1fc / 0x8008a214. The draw tint is white (0x802c34e0) with alpha = crossfade weight. */
#include "common.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

#define SEA_MAX_BATCH 8
typedef struct { float su, sv; u32 nk; float key[4][3]; } UvScroll;
static UvScroll uvs[SEA_MAX_BATCH];
static int n_uvs;
static float uv_off[SEA_MAX_BATCH][2];
#define SKY_ENTRIES 4 /* clear dawn / day / evening / night (sky table 0x802c31e0 entries 0-3) */
static Skel *dome[SKY_ENTRIES], *cloud[SKY_ENTRIES][2], *sea;
static Anim *cloud_anim[SKY_ENTRIES][2];
static Skel *rdome[SKY_ENTRIES], *rcloud[SKY_ENTRIES]; /* rain set: table entries 8-11, one still cloud layer */
static bool raining;
void sky_set_rain(bool r) { raining = r; }

bool sky_load(void)
{
	char m[48], a[48], t[48];
	for (int k = 0; k < SKY_ENTRIES; k++) {
		snprintf(m, sizeof(m), "romfs:/sky/k%d_dome.cskn", k);
		snprintf(t, sizeof(t), "romfs:/sky/k%d_dome", k);
		if (!(dome[k] = skel_load(m, t))) return false;
		for (int c = 0; c < 2; c++) {
			snprintf(m, sizeof(m), "romfs:/sky/k%d_cloud%d.cskn", k, c);
			snprintf(a, sizeof(a), "romfs:/sky/k%d_cloud%d.canm", k, c);
			if (!(cloud[k][c] = skel_load(m, "romfs:/sky/cloud")) || !(cloud_anim[k][c] = anim_load(a))) return false;
		}
	}
	for (int k = 0; k < SKY_ENTRIES; k++) {
		snprintf(m, sizeof(m), "romfs:/sky/r%d_dome.cskn", k);
		snprintf(t, sizeof(t), "romfs:/sky/r%d_dome", k);
		rdome[k] = skel_load(m, t);
		snprintf(m, sizeof(m), "romfs:/sky/r%d_cloud.cskn", k);
		snprintf(t, sizeof(t), "romfs:/sky/rcloud%d", k);
		rcloud[k] = skel_load(m, t);
		if (!rdome[k] || !rcloud[k]) return false;
		skel_pose(rcloud[k], NULL, 0, false);
		skel_pose(rdome[k], NULL, 0, false);
	}
	return true;
}

/* The current area's sea (freed first when the area changes) */
bool sea_load(void)
{
	skel_free(sea); sea = NULL; n_uvs = 0;
	/* sea surface (stage entry 3, ZDRAW_zat* layers with animated wave/sun-glint textures) */
	size_t n;
	u8 *d = read_file(area_file("_sea.uvs"), &n);
	if (d && n >= 8 && !memcmp(d, "CUVS", 4)) {
		u32 c;
		memcpy(&c, d + 4, 4);
		for (u32 i = 0; i < c && i < SEA_MAX_BATCH && 8 + (i + 1) * sizeof(UvScroll) <= n; i++) memcpy(&uvs[n_uvs++], d + 8 + i * sizeof(UvScroll), sizeof(UvScroll));
	}
	free(d);
	return (sea = skel_load(area_file("_sea.cskn"), area_file("_sea"))) != NULL;
}

/* Sea layers after the opaque stage: depth-tested, no depth writes, texture animation on the stage clock.
 * shortcut: drawn at the stage origin with the bind pose; the stage init's per-layer settings (FUN_80036014
 * entries +0x4.. +0x14 groups) are not applied yet. */
/* Sea layer texture scroll (Wii main.dol 0x801cc1a8; romfs:/stage/area00_sea.uvs from tools/convert.py
 * sea_uv_scroll): a key table loops its offsets (u negated, linear between keys) and replaces the plain scroll; else
 * u -= su and v += sv per 60 Hz tick, wrapped to (-1, 1). The two foam layers sliding at different rates are the
 * whitewash washing in and out. */

static void sea_scroll(float t)
{
	for (int i = 0; i < n_uvs; i++) {
		const UvScroll *s = &uvs[i];
		if (s->nk >= 2) {
			float t0 = s->key[0][0], span = s->key[s->nk - 1][0] - t0, lt = span > 0.0f ? t0 + fmodf(t, span) : t0;
			u32 k = 0;
			while (k + 2 < s->nk && lt >= s->key[k + 1][0]) k++;
			float f = (lt - s->key[k][0]) / (s->key[k + 1][0] - s->key[k][0]);
			uv_off[i][0] = -(s->key[k][1] + (s->key[k + 1][1] - s->key[k][1]) * f);
			uv_off[i][1] = s->key[k][2] + (s->key[k + 1][2] - s->key[k][2]) * f;
		} else {
			uv_off[i][0] = fmodf(-s->su * t * 60.0f, 1.0f);
			uv_off[i][1] = fmodf(s->sv * t * 60.0f, 1.0f);
		}
	}
}

void sea_draw(const C3D_Mtx *view)
{
	static float t;
	t += 1.0f / 30.0f;
	skel_tex_anim(sea, t);
	sea_scroll(t);
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_COLOR);
	render_set_uvofs((const float (*)[2])uv_off, n_uvs);
	render_mesh(skel_mesh(sea), view);
	render_set_uvofs(NULL, 0);
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
}

/* The dome (radius ~10964) follows the eye (FUN_80089f48 builds the sky matrix from the camera); drawn without
 * depth writes so the stage always covers it. Each entry with a non-zero weight is drawn with tint alpha = weight
 * (FUN_80081ca8 dome, FUN_80081d7c clouds), the weights coming from the clock (FUN_800c8170). Call after
 * render_begin3d. */
void sky_draw(const C3D_Mtx *view, float ex, float ey, float ez, const float weight[4])
{
	static float t; /* cloud animation clock, one 30 fps step per drawn frame */
	t += 1.0f / 30.0f;
	C3D_Mtx model, mv;
	Mtx_Identity(&model);
	Mtx_Translate(&model, ex, ey, ez, true);
	Mtx_Multiply(&mv, view, &model);
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	for (int k = 0; k < SKY_ENTRIES; k++) {
		if (weight[k] <= 0.0f) continue;
		render_set_alpha(weight[k]);
		if (raining) { /* the rain set: its dome and still cloud layer (entries with no cloud motion, ZAB -1) */
			render_mesh(skel_mesh(rdome[k]), &mv);
			render_mesh(skel_mesh(rcloud[k]), &mv);
			continue;
		}
		render_mesh(skel_mesh(dome[k]), &mv);
		for (int c = 0; c < 2; c++) {
			skel_pose(cloud[k][c], cloud_anim[k][c], t, true);
			render_mesh(skel_mesh(cloud[k][c]), &mv);
		}
	}
	render_set_alpha(1.0f);
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL); /* render_begin3d's state */
}
