/* The camp's story props under the rock: bed, fire pit, kitchen rock (shown once the camp spot is found, scene 0004
 * / chapter 0 step 4) and the flames + their light while the camp fire burns. Models and placement from
 * Stage/Area00.bin (tools/convert.py camp_objects: romfs:/stage/camp_<name>.cskn, camp.bin world matrices).
 * The layout parks bed / pit / rock at y -300 until the story switches them on (object state, FUN_8003a25c); here
 * they are set on the ground under their marker.
 * shortcut: shown from scene 0004 on (step 4 also sets object group 0xd state 5; which objects that group holds is not
 * traced), the light model is drawn see-through at half alpha (its GX blend is not ported). */
#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { C_BED, C_PIT, C_ROCK, C_FIRE, C_LIGHT, C_COUNT };
static const char *const names[C_COUNT] = { "basebed", "basecamp", "baserock", "basefire", "campfirelig" };
static Skel *mdl[C_COUNT];
static float W[C_COUNT][12];
static bool placed;

bool camp_load(void)
{
	size_t n;
	u8 *d = read_file("romfs:/stage/camp.bin", &n);
	if (!d || n < 8 + sizeof(W) || memcmp(d, "CCMP", 4)) { free(d); return false; }
	memcpy(W, d + 8, sizeof(W));
	free(d);
	char p[64], t[64];
	for (int i = 0; i < C_COUNT; i++) {
		snprintf(p, sizeof(p), "romfs:/stage/camp_%s.cskn", names[i]);
		snprintf(t, sizeof(t), "romfs:/stage/camp_%s", names[i]);
		if ((mdl[i] = skel_load(p, t))) skel_pose(mdl[i], NULL, 0, false);
	}
	return true;
}

static void draw(int i, const C3D_Mtx *view)
{
	if (!mdl[i]) return;
	C3D_Mtx model, mv;
	Mtx_Identity(&model);
	for (int r = 0; r < 3; r++) { model.r[r].x = W[i][r * 4]; model.r[r].y = W[i][r * 4 + 1]; model.r[r].z = W[i][r * 4 + 2]; model.r[r].w = W[i][r * 4 + 3]; }
	Mtx_Multiply(&mv, view, &model);
	render_mesh(skel_mesh(mdl[i]), &mv);
}

void camp_draw(const C3D_Mtx *view, bool found, bool lit)
{
	if (!placed) { /* parked props onto the ground (the fire's own marker height is the camp floor's level) */
		for (int i = 0; i < C_COUNT; i++) {
			float gy;
			if (W[i][7] < -100.0f && ground_height(W[i][3], W[i][11], W[C_FIRE][7] + 30.0f, &gy)) W[i][7] = gy;
		}
		placed = true;
	}
	if (found) { draw(C_BED, view); draw(C_PIT, view); draw(C_ROCK, view); }
	if (lit && mdl[C_FIRE]) {
		Mesh *m = (Mesh *)skel_mesh(mdl[C_FIRE]);
		u32 f = (u32)(osGetTime() * 30 / 1000);
		for (int b = 0; b < m->nbatch; b++) m->batch[b].tex = f % (m->ntex ? m->ntex : 1); /* fireloopA_00..47 at 30 fps */
		draw(C_FIRE, view);
		render_set_alpha(0.5f);
		draw(C_LIGHT, view);
		render_set_alpha(1.0f);
	}
}
