/* The camp's story props under the rock (Stage/Area00.bin models placed by the layout's OBJSET_<name>_01 markers;
 * tools/convert.py camp_objects: romfs:/stage/camp_<name>.cskn, camp.bin world matrices + OBJCOL_ hull cylinders).
 * When they show (chapter 0 step function FUN_8018cab4):
 *   kitchen rock: step 4 (scene 0004, "Let's camp here") switches object group 0xd on (FUN_8003a25c -> FUN_8007a73c,
 *     +0x98 = 1) - the one camp piece in 0004's camp shot (reference video 18:05);
 *   fire pit + bed: step 5 (the log is down) switches the camp object on (FUN_8003a558 -> FUN_8007da9c, object
 *     +0x210, +0x98 = 1); they are there in 0006 at the fire;
 *   flames: while the camp fire burns (fire manager, main.c).
 * Bed / pit / rock are modelled 300 up with their markers at y -300, so marker x model lands them on the floor. The
 * flames (OBJ_S_basefire, one upright card) turn about y to face the camera. The fire's light (campfirelig: orange
 * vertex colour, alpha 0..76 fading outward) is added onto the scene without writing depth.
 * shortcut: which object indices group 0xd / +0x210 hold is read off the video and the models, not the object table;
 * the light's GX blend mode is not traced (additive is used).
 * The suitcase raft's place by EVBOX_106: object group 0x18 (the suitcase), 0x1b (one stage built, suitcase02), 0x19
 * (done, suitcaseraft). The area setup FUN_8007dc20 hides 0x19 / 0x1b and gives the suitcase state 9: there from the
 * start, solid, but FUN_8007a9d0 finds no action on it until scene 0007 opens the project (state 0).
 * Also the island on the horizon (model 24 OBJ_M_iland / ilanddown, a flat card at the OBJSET_iland_01 marker far out
 * to sea): group 0xd, hidden by FUN_8007dc20 until step 4, scene 0004's "Land, ho!". */
#include "common.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { C_BED, C_PIT, C_ROCK, C_FIRE, C_LIGHT, C_ISLAND, C_CASE, C_CASE2, C_RAFT, C_COUNT };
static const char *const names[C_COUNT] = { "basebed", "basecamp", "baserock", "basefire", "campfirelig", "iland", "suitcase", "suitcase02", "suitcaseraft" };
static Skel *mdl[C_COUNT];
static float W[C_COUNT][12], hull[C_COUNT][5];
static bool shown[C_COUNT];

bool camp_load(void)
{
	size_t n;
	u8 *d = read_file("romfs:/stage/camp.bin", &n);
	if (!d || n < 8 + sizeof(W) + sizeof(hull) || memcmp(d, "CCMP", 4)) { free(d); return false; }
	memcpy(W, d + 8, sizeof(W));
	memcpy(hull, d + 8 + sizeof(W), sizeof(hull));
	free(d);
	char p[64], t[64];
	for (int i = 0; i < C_COUNT; i++) {
		snprintf(p, sizeof(p), "romfs:/stage/camp_%s.cskn", names[i]);
		snprintf(t, sizeof(t), "romfs:/stage/camp_%s", names[i]);
		if ((mdl[i] = skel_load(p, t))) skel_pose(mdl[i], NULL, 0, false);
	}
	return true;
}

/* Each frame from the story state: rock after scene 0004, pit and bed once the log is down, flames while lit. */
void camp_set(bool rock, bool camp, bool lit, int raft) /* raft: stages built, -1 = hidden */
{
	for (int i = 0; i < 3; i++) shown[C_CASE + i] = raft == i;
	shown[C_ROCK] = rock;
	shown[C_PIT] = shown[C_BED] = camp;
	shown[C_FIRE] = shown[C_LIGHT] = lit;
	shown[C_ISLAND] = rock; /* both from step 4 */
}

/* True when (x, z) is up against the fire pit from any side: its hull (fire, else the pit) plus reach. The Wii event
 * box EVBOX_1 is a rectangle the pit's round hull keeps Aidan out of on some sides (user: fire not reachable from
 * certain angles). shortcut: reach by eye, a 3DS stand-in for the Wii's action-box test. */
bool camp_near_fire(float x, float z, float reach)
{
	const float *c = hull[C_FIRE][2] > 0.0f ? hull[C_FIRE] : hull[C_PIT];
	if (!shown[C_PIT] || c[2] <= 0.0f) return false;
	float dx = x - c[0], dz = z - c[1], m = c[2] + reach;
	return dx * dx + dz * dz <= m * m;
}
/* The same for the kitchen rock: its hull keeps Aidan out of EVBOX_2 (user: couldn't open Cooking at the rock). */
static bool near_hull(int i, float x, float z, float reach)
{
	const float *c = hull[i];
	if (!shown[i] || c[2] <= 0.0f) return false;
	float dx = x - c[0], dz = z - c[1], m = c[2] + reach;
	return dx * dx + dz * dz <= m * m;
}
bool camp_near_rock(float x, float z, float reach) { return near_hull(C_ROCK, x, z, reach); }
bool camp_near_raft(float x, float z, float reach)
{
	return near_hull(C_CASE, x, z, reach) || near_hull(C_CASE2, x, z, reach) || near_hull(C_RAFT, x, z, reach);
}

/* Push a body out of the shown pieces' hulls (called from objcol_push, so Aidan and Hobo both). */
void camp_push(float *x, float *z, float y, float r)
{
	for (int i = 0; i < C_COUNT; i++) {
		const float *c = hull[i];
		if (!shown[i] || c[2] <= 0.0f || y > c[4] || y + r * 4.0f < c[3]) continue;
		float dx = *x - c[0], dz = *z - c[1], d2 = dx * dx + dz * dz, m = c[2] + r;
		if (d2 >= m * m) continue;
		float d = sqrtf(d2);
		if (d < 1e-3f) { dx = 1.0f; dz = 0.0f; d = 1.0f; }
		*x = c[0] + dx / d * m;
		*z = c[1] + dz / d * m;
	}
}

static void draw(int i, const C3D_Mtx *view, float yaw)
{
	if (!mdl[i] || !shown[i]) return;
	C3D_Mtx model, mv;
	Mtx_Identity(&model);
	for (int r = 0; r < 3; r++) { model.r[r].x = W[i][r * 4]; model.r[r].y = W[i][r * 4 + 1]; model.r[r].z = W[i][r * 4 + 2]; model.r[r].w = W[i][r * 4 + 3]; }
	if (yaw != 0.0f) Mtx_RotateY(&model, yaw, true);
	Mtx_Multiply(&mv, view, &model);
	render_mesh(skel_mesh(mdl[i]), &mv);
}

void camp_draw(const C3D_Mtx *view)
{
	draw(C_BED, view, 0.0f);
	draw(C_PIT, view, 0.0f);
	draw(C_ROCK, view, 0.0f);
	draw(C_ISLAND, view, 0.0f);
	for (int i = C_CASE; i <= C_RAFT; i++) draw(i, view, 0.0f);
	if (!shown[C_FIRE] || !mdl[C_FIRE]) return;
	Mesh *m = (Mesh *)skel_mesh(mdl[C_FIRE]);
	u32 f = (u32)(osGetTime() * 30 / 1000);
	for (int b = 0; b < m->nbatch; b++) m->batch[b].tex = f % (m->ntex ? m->ntex : 1); /* fireloopA_00..47 at 30 fps */
	/* camera position from the view matrix (-R^T t), then face the card (+z) toward it */
	float cx = -(view->r[0].x * view->r[0].w + view->r[1].x * view->r[1].w + view->r[2].x * view->r[2].w);
	float cz = -(view->r[0].z * view->r[0].w + view->r[1].z * view->r[1].w + view->r[2].z * view->r[2].w);
	draw(C_FIRE, view, atan2f(cx - W[C_FIRE][3], cz - W[C_FIRE][11]));
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_COLOR);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE, GPU_SRC_ALPHA, GPU_ONE);
	draw(C_LIGHT, view, 0.0f);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
}
