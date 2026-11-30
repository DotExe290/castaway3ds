/* The camp's story props under the rock: bed, fire pit, kitchen rock (shown once the camp spot is found, scene 0004
 * / chapter 0 step 4) and the flames + their light while the camp fire burns. Models and placement from
 * Stage/Area00.bin (tools/convert.py camp_objects: romfs:/stage/camp_<name>.cskn, camp.bin world matrices).
 * Bed / pit / rock are modelled 300 up and their markers sit at y -300, so marker x model lands them on the floor.
 * The flames (OBJ_S_basefire, one upright card) turn about y to face the camera.
 * shortcut: shown from scene 0004 on (step 4 also sets object group 0xd state 5; which objects that group holds is not
 * traced); the fire's light volume (campfirelig, 130 units of white.tga) is not drawn, its GX blend is not ported. */
#include "common.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { C_BED, C_PIT, C_ROCK, C_FIRE, C_LIGHT, C_COUNT };
static const char *const names[C_COUNT] = { "basebed", "basecamp", "baserock", "basefire", "campfirelig" };
static Skel *mdl[C_COUNT];
static float W[C_COUNT][12];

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

static void draw(int i, const C3D_Mtx *view, float yaw)
{
	if (!mdl[i]) return;
	C3D_Mtx model, mv;
	Mtx_Identity(&model);
	for (int r = 0; r < 3; r++) { model.r[r].x = W[i][r * 4]; model.r[r].y = W[i][r * 4 + 1]; model.r[r].z = W[i][r * 4 + 2]; model.r[r].w = W[i][r * 4 + 3]; }
	if (yaw != 0.0f) Mtx_RotateY(&model, yaw, true);
	Mtx_Multiply(&mv, view, &model);
	render_mesh(skel_mesh(mdl[i]), &mv);
}

void camp_draw(const C3D_Mtx *view, bool found, bool lit)
{
	if (found) { draw(C_BED, view, 0.0f); draw(C_PIT, view, 0.0f); draw(C_ROCK, view, 0.0f); }
	if (lit && mdl[C_FIRE]) {
		Mesh *m = (Mesh *)skel_mesh(mdl[C_FIRE]);
		u32 f = (u32)(osGetTime() * 30 / 1000);
		for (int b = 0; b < m->nbatch; b++) m->batch[b].tex = f % (m->ntex ? m->ntex : 1); /* fireloopA_00..47 at 30 fps */
		/* camera position from the view matrix (-R^T t), then face the card (+z) toward it */
		float cx = -(view->r[0].x * view->r[0].w + view->r[1].x * view->r[1].w + view->r[2].x * view->r[2].w);
		float cz = -(view->r[0].z * view->r[0].w + view->r[1].z * view->r[1].w + view->r[2].z * view->r[2].w);
		draw(C_FIRE, view, atan2f(cx - W[C_FIRE][3], cz - W[C_FIRE][11]));
	}
}
