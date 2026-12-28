/* The small bushes (Stage/Area00.bin bush01 / bush02 and the bush-height minitree01-04 at their OBJSET markers; tools/convert.py stage_objects writes
 * romfs:/stage/areaNN_bush_<name>.cskn + .bin {world[12], touch radius from the OBJCOL_ hull}). User request: Aidan walks
 * through them; a bush he moves into rustles (PC_ACT_GRASS, the game's moving-through-grass sound) and sways.
 * shortcut: the stage has no bush sway animation (its ZABs are the island, the rolling log and the sun shadows), so the
 * sway (a damped tilt away from Aidan's step) is a 3DS presentation. */
#include "common.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BUSH_KINDS   6 /* = tools/convert.py WALKTHROUGH_BUSHES */
#define SWAY_ANGLE   0.18f  /* radians at full kick */
#define SWAY_SPEED   11.0f  /* rad / s of the wobble */
#define SWAY_DECAY   0.93f  /* per frame */
#define GRASS_CH     14
typedef struct { float w[12], r, amp, t, ax, az; bool inside; } Bush;
static Skel *mdl[BUSH_KINDS];
static Bush *bush[BUSH_KINDS];
static int nbush[BUSH_KINDS];
static Sound *snd;

bool bush_load(void)
{
	static const char *names[BUSH_KINDS] = { "bush01", "bush02", "minitree01", "minitree02", "minitree03", "minitree04" };
	char p[64], t[64];
	for (int k = 0; k < BUSH_KINDS; k++) { skel_free(mdl[k]); mdl[k] = NULL; free(bush[k]); bush[k] = NULL; nbush[k] = 0; } /* the last area's */
	for (int k = 0; k < BUSH_KINDS; k++) {
		snprintf(p, sizeof(p), "romfs:/stage/area%02d_bush_%s.cskn", area_now(), names[k]);
		snprintf(t, sizeof(t), "romfs:/stage/area%02d_bush_%s", area_now(), names[k]);
		if ((mdl[k] = skel_load(p, t))) { skel_pose(mdl[k], NULL, 0, false); skel_set_cull_box(mdl[k], 5.0f); } /* 5: room for the sway tilt (0.18 rad x ~25 tall) */
		snprintf(p, sizeof(p), "romfs:/stage/area%02d_bush_%s.bin", area_now(), names[k]);
		size_t n;
		u8 *d = read_file(p, &n);
		u32 c = 0;
		if (d && n >= 8 && !memcmp(d, "CBSH", 4)) memcpy(&c, d + 4, 4);
		if (c && 8 + c * 13 * sizeof(float) <= n && (bush[k] = calloc(c, sizeof(Bush)))) {
			for (u32 i = 0; i < c; i++) { memcpy(bush[k][i].w, d + 8 + i * 52, 48); memcpy(&bush[k][i].r, d + 8 + i * 52 + 48, 4); }
			nbush[k] = c;
		}
		free(d);
	}
	if (!snd) snd = sound_load("romfs:/snd/grass.cdsp");
	return true;
}

/* Once a frame: (x, z) Aidan, (dx, dz) his step this frame. */
void bush_update(float x, float z, float dx, float dz)
{
	bool moving = dx * dx + dz * dz > 0.01f;
	for (int k = 0; k < BUSH_KINDS; k++)
		for (int i = 0; i < nbush[k]; i++) {
			Bush *b = &bush[k][i];
			float ox = x - b->w[3], oz = z - b->w[11];
			bool in = ox * ox + oz * oz < b->r * b->r;
			if (in && moving) {
				if (!b->inside && snd) sound_play(snd, GRASS_CH, false, 0.5f); /* once per entry; half volume (user: too loud) */
				b->amp = 1.0f;
				float l = sqrtf(dx * dx + dz * dz);
				b->ax = dz / l; b->az = -dx / l; /* tilt about the axis across his step */
			}
			b->inside = in;
			if (b->amp > 0.001f) { b->t += 1.0f / 30.0f; b->amp *= SWAY_DECAY; } else b->amp = 0.0f;
		}
}

void bush_draw(const C3D_Mtx *view)
{
	for (int k = 0; k < BUSH_KINDS; k++) {
		if (!mdl[k]) continue;
		for (int i = 0; i < nbush[k]; i++) {
			const Bush *b = &bush[k][i];
			C3D_Mtx model, mv;
			Mtx_Identity(&model);
			if (b->amp > 0.0f) { /* world-space tilt about the bush's base, then its placement */
				float a = SWAY_ANGLE * b->amp * sinf(b->t * SWAY_SPEED);
				Mtx_Translate(&model, b->w[3], b->w[7], b->w[11], true);
				Mtx_Rotate(&model, FVec3_New(b->ax, 0.0f, b->az), a, true);
				Mtx_Translate(&model, -b->w[3], -b->w[7], -b->w[11], true);
			}
			C3D_Mtx place;
			Mtx_Identity(&place);
			for (int r = 0; r < 3; r++) { place.r[r].x = b->w[r * 4]; place.r[r].y = b->w[r * 4 + 1]; place.r[r].z = b->w[r * 4 + 2]; place.r[r].w = b->w[r * 4 + 3]; }
			Mtx_Multiply(&model, &model, &place);
			Mtx_Multiply(&mv, view, &model);
			render_mesh(skel_mesh(mdl[k]), &mv);
		}
	}
}
