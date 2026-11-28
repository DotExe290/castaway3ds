/* Island sky from Stage/bg.bin (tools/convert.py sky()): dome + two cloud layers, drawn before the stage.
 * Wii main.dol: 0x80081870 (load), 0x80081ca8 (dome draw), 0x80081d7c (cloud draw), called from skyDraw in
 * 0x800d438c via 0x8008a1fc / 0x8008a214. The draw tint is white (0x802c34e0) with alpha = crossfade weight. */
#include "common.h"
#include <stdio.h>

static Skel *dome, *cloud[2], *sea;
static Anim *cloud_anim[2];

bool sky_load(int entry)
{
	char m[48], a[48], t[48];
	snprintf(m, sizeof(m), "romfs:/sky/k%d_dome.cskn", entry);
	snprintf(t, sizeof(t), "romfs:/sky/k%d_dome", entry);
	if (!(dome = skel_load(m, t))) return false;
	for (int c = 0; c < 2; c++) {
		snprintf(m, sizeof(m), "romfs:/sky/k%d_cloud%d.cskn", entry, c);
		snprintf(a, sizeof(a), "romfs:/sky/k%d_cloud%d.canm", entry, c);
		if (!(cloud[c] = skel_load(m, "romfs:/sky/cloud")) || !(cloud_anim[c] = anim_load(a))) return false;
	}
	/* Area00 sea surface (stage entry 3, ZDRAW_zat* layers with animated wave/sun-glint textures) */
	return (sea = skel_load("romfs:/stage/area00_sea.cskn", "romfs:/stage/area00_sea")) != NULL;
}

/* Sea layers after the opaque stage: depth-tested, no depth writes, texture animation on the stage clock.
 * shortcut: drawn at the stage origin with the bind pose; the stage init's per-layer settings (FUN_80036014
 * entries +0x4.. +0x14 groups) are not applied yet. */
void sea_draw(const C3D_Mtx *view)
{
	static float t;
	t += 1.0f / 30.0f;
	skel_tex_anim(sea, t);
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_COLOR);
	render_mesh(skel_mesh(sea), view);
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
}

/* The dome (radius ~10964) follows the eye (FUN_80089f48 builds the sky matrix from the camera); drawn without
 * depth writes so the stage always covers it. Call after render_begin3d. */
void sky_draw(const C3D_Mtx *view, float ex, float ey, float ez)
{
	static float t; /* cloud animation clock, one 30 fps step per drawn frame */
	t += 1.0f / 30.0f;
	C3D_Mtx model, mv;
	Mtx_Identity(&model);
	Mtx_Translate(&model, ex, ey, ez, true);
	Mtx_Multiply(&mv, view, &model);
	C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
	render_mesh(skel_mesh(dome), &mv);
	for (int c = 0; c < 2; c++) {
		skel_pose(cloud[c], cloud_anim[c], t, true);
		render_mesh(skel_mesh(cloud[c]), &mv);
	}
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL); /* render_begin3d's state */
}
