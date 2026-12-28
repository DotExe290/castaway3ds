/* Lucy leading the way (chapter step 201, FUN_8019030c with the row 0x802db7f8): she stands at the Rocky Shoreline's
 * CHR_02, goes along the layout's path ROOTMOVE_00 towards the open exit and beckons at its end (FUN_8003e658, motion
 * 0x26) until Aidan follows. Model chr/kind1, motions Character/chr_mot_12.bin set 1.
 * shortcut: she runs at Aidan's step; the Wii's gait on the path is not traced. No collision with Aidan. */
#include "common.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define STEP 2.5f       /* = PC_STEP (r2-0x7ac4) */
#define TURN_BLEND 0.15f /* = PC_TURN_BLEND (r2-0x7aa4) */
enum { A_STAND, A_RUN, A_BECKON, A_COUNT };
static Skel *body;
static Anim *anim[A_COUNT];
static float (*route)[3];
static int n_route, leg;
static struct { float x, y, z, yaw, t; int a; } l;

void lucy_area(int n) /* loads her in the area she leads through, frees her elsewhere */
{
	static const char *const name[A_COUNT] = { "romfs:/anim/lucy_00.canm", "romfs:/anim/lucy_01.canm", "romfs:/anim/lucy_39.canm" };
	skel_free(body); body = NULL;
	for (int i = 0; i < A_COUNT; i++) { anim_free(anim[i]); anim[i] = NULL; }
	free(route); route = NULL; n_route = 0;
	if (n != 4) return;
	size_t sz;
	route = (float (*)[3])read_file(area_file("_route.bin"), &sz); /* f32 x, y, z each */
	n_route = route ? sz / sizeof(*route) : 0;
	if (n_route) body = skel_load("romfs:/chr/kind1.cskn", "romfs:/chr/kind1");
	for (int i = 0; body && i < A_COUNT; i++) anim[i] = anim_load(name[i]);
	if (!body) return;
	leg = 1;
	l.x = route[0][0]; l.y = route[0][1]; l.z = route[0][2]; l.t = 0; l.a = A_STAND;
	l.yaw = n_route > 1 ? atan2f(route[1][0] - l.x, route[1][2] - l.z) : 0;
	ground_height(l.x, l.z, l.y + 20.0f, &l.y);
	skel_pose(body, anim[l.a], 0, true);
}

void lucy_update(float px, float pz)
{
	if (!body) return;
	int want = A_BECKON;
	float tx = px, tz = pz;
	if (leg < n_route) {
		tx = route[leg][0]; tz = route[leg][2];
		want = A_RUN;
	}
	float dx = tx - l.x, dz = tz - l.z, d = atan2f(dx, dz) - l.yaw;
	while (d > (float)M_PI) d -= 2 * (float)M_PI;
	while (d < -(float)M_PI) d += 2 * (float)M_PI;
	l.yaw += d * TURN_BLEND;
	if (want == A_RUN) {
		float r = sqrtf(dx * dx + dz * dz), y;
		if (r <= STEP) leg++;
		else if (ground_height(l.x + dx / r * STEP, l.z + dz / r * STEP, l.y + 20.0f, &y)) { l.x += dx / r * STEP; l.z += dz / r * STEP; l.y = y; }
		else { leg = n_route; want = A_BECKON; } /* the path goes on past the area's ground: she waits at its edge */
	}
	if (want != l.a) { l.a = want; l.t = 0; }
	l.t += 1.0f / 30.0f;
	skel_pose(body, anim[l.a], l.t, true);
}

void lucy_draw(const C3D_Mtx *view)
{
	if (!body) return;
	C3D_Mtx model, mv;
	Mtx_Identity(&model);
	Mtx_Translate(&model, l.x, l.y, l.z, true);
	Mtx_RotateY(&model, l.yaw, true);
	Mtx_Multiply(&mv, view, &model);
	render_mesh(skel_mesh(body), &mv);
}

bool lucy_pos(float out[3]) { out[0] = l.x; out[1] = l.y; out[2] = l.z; return body != NULL; }
