/* Tree and palm ground shadows that follow the sun (Area00 treeshdw01 / yashisdw01 / yashisdw02: skinned models whose
 * Dummy bones sweep the shadow parts, ZAB entries 69-71; tools/convert.py SUN_SHADOWS). The ZAB keys run sunrise ->
 * noon -> sunset over their 200 frames: the parts swing from one side of the trunk to the other and are shortest at
 * frame ~100.
 * shortcut: the clock -> frame mapping is 06:00 -> frame 0 .. 18:00 -> last frame, and the shadows fade out with the
 * night sky weight; read off the key data, the Wii stage code that drives these ZABs is not traced yet. */
#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SUNRISE_MS  (6u * 3600000u)
#define SUNSET_MS   (18u * 3600000u)

static const char *names[] = { "treeshdw01", "yashisdw01", "yashisdw02" };
#define KINDS (sizeof(names) / sizeof(names[0]))
static struct { Skel *skel; Anim *anim; u32 n; float (*m)[12]; } kind[KINDS];

bool sunshadow_load(void)
{
	char path[64], prefix[48];
	for (unsigned k = 0; k < KINDS; k++) {
		snprintf(prefix, sizeof(prefix), "romfs:/stage/shd_%s", names[k]);
		snprintf(path, sizeof(path), "%s.cskn", prefix);
		kind[k].skel = skel_load(path, prefix);
		snprintf(path, sizeof(path), "romfs:/anim/shd_%s.canm", names[k]);
		kind[k].anim = anim_load(path);
		snprintf(path, sizeof(path), "%s.bin", prefix);
		size_t n;
		u8 *d = read_file(path, &n);
		if (!kind[k].skel || !kind[k].anim || !d || n < 8 || memcmp(d, "CINS", 4)) { free(d); return false; }
		memcpy(&kind[k].n, d + 4, 4);
		if (8 + kind[k].n * 48 > n || !(kind[k].m = malloc(kind[k].n * 48 + 1))) { free(d); return false; }
		memcpy(kind[k].m, d + 8, kind[k].n * 48);
		free(d);
	}
	return true;
}

void sunshadow_draw(const C3D_Mtx *view, const float sky_w[4])
{
	float day = 1.0f - sky_w[3]; /* sky entry 3 = night */
	if (day <= 0.0f || area_now()) return; /* area 4 has no sun-shadow models */
	u32 ms = survival_time_ms();
	float f = ms <= SUNRISE_MS ? 0.0f : ms >= SUNSET_MS ? 1.0f : (float)(ms - SUNRISE_MS) / (SUNSET_MS - SUNRISE_MS);
	C3D_Mtx model, mv;
	render_set_alpha(day);
	for (unsigned k = 0; k < KINDS; k++) {
		skel_pose(kind[k].skel, kind[k].anim, f * anim_length(kind[k].anim) * 0.999f, false);
		for (u32 i = 0; i < kind[k].n; i++) {
			const float *w = kind[k].m[i];
			Mtx_Identity(&model);
			for (int r = 0; r < 3; r++) { model.r[r].x = w[r * 4]; model.r[r].y = w[r * 4 + 1]; model.r[r].z = w[r * 4 + 2]; model.r[r].w = w[r * 4 + 3]; }
			Mtx_Multiply(&mv, view, &model);
			render_mesh(skel_mesh(kind[k].skel), &mv);
		}
	}
	render_set_alpha(1.0f);
}
