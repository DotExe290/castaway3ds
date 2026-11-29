/* Hobo, Aidan's monkey (Saru01, romfs:/chr/kind2.cskn; pet motions from Character/chr_mot_pet.bin set 000).
 * Follows Aidan: runs when far behind, walks when close, sits idle facing him once beside him.
 * shortcut: the Wii pet AI is not traced yet; the follow distances, walk speed and start offset below are 3DS
 * stand-ins sized to the monkey. Movement reuses the player step (FUN_8004d3dc: PC_STEP per frame, facing blend
 * 0.15). Upgrade from the pet controller once found (callers of the chr_mot_pet archive loaded by FUN_800682d0). */
#include "common.h"
#include <math.h>
#include <stdio.h>

#define HOBO_STEP_RUN   2.5f   /* = PC_STEP (r2-0x7ac4) */
#define HOBO_STEP_WALK  1.0f
#define HOBO_TURN_BLEND 0.15f  /* = PC_TURN_BLEND (r2-0x7aa4) */
#define HOBO_RUN_FROM   60.0f
#define HOBO_WALK_FROM  28.0f
#define HOBO_STOP_AT    20.0f
#define HOBO_RADIUS     2.5f
#define HOBO_START_BACK 24.0f  /* starts this far behind Aidan */
#define HOBO_DRAW_SCALE 1.3f   /* 3DS: drawn larger so he reads on the small screen (user) */

static Skel *pet;
static Anim *a_idle, *a_walk, *a_run;
static struct { float x, y, z, yaw, t; const Anim *cur; } h;

bool hobo_load(void)
{
	return (pet = skel_load("romfs:/chr/kind2.cskn", "romfs:/chr/kind2"))
	    && (a_idle = anim_load("romfs:/anim/hobo_idle.canm"))
	    && (a_walk = anim_load("romfs:/anim/hobo_walk.canm"))
	    && (a_run = anim_load("romfs:/anim/hobo_run.canm"));
}

static float wrap(float a)
{
	while (a > (float)M_PI) a -= 2.0f * (float)M_PI;
	while (a < -(float)M_PI) a += 2.0f * (float)M_PI;
	return a;
}

void hobo_start(float px, float py, float pz, float pyaw)
{
	h.x = px - sinf(pyaw) * HOBO_START_BACK;
	h.z = pz - cosf(pyaw) * HOBO_START_BACK;
	h.y = py;
	ground_height(h.x, h.z, py + 50.0f, &h.y);
	h.yaw = pyaw;
	h.t = 0.0f;
	h.cur = a_idle;
}

void hobo_update(float px, float pz)
{
	float dx = px - h.x, dz = pz - h.z, d = sqrtf(dx * dx + dz * dz);
	const Anim *want = h.cur;
	float step = 0.0f;
	if (d > HOBO_RUN_FROM) want = a_run;
	else if (d > HOBO_WALK_FROM && h.cur == a_idle) want = a_walk;
	else if (d < HOBO_STOP_AT) want = a_idle;
	if (want == a_run) step = HOBO_STEP_RUN;
	else if (want == a_walk) step = HOBO_STEP_WALK;
	if (want == a_run && d < HOBO_WALK_FROM) want = a_walk, step = HOBO_STEP_WALK; /* ease back down when caught up */
	if (d > 0.01f) h.yaw += wrap(atan2f(dx, dz) - h.yaw) * HOBO_TURN_BLEND;
	if (step > 0.0f) {
		float nx = h.x + sinf(h.yaw) * step, nz = h.z + cosf(h.yaw) * step, ny;
		objcol_push(&nx, &nz, h.y, HOBO_RADIUS);
		if (ground_height(nx, nz, h.y + 50.0f, &ny)) { h.x = nx; h.z = nz; h.y = ny; }
	}
	if (want != h.cur) { h.cur = want; h.t = 0.0f; }
	h.t += 1.0f / 30.0f;
	skel_pose(pet, h.cur, h.t, true);
}

/* Ground point under his body: the posed root bone (Bip01) turned by his facing, as the player's head bone is.
 * The monkey's motions keep Bip01 a couple of units off the model origin, so the origin alone misses him. */
void hobo_pos(float out[3])
{
	float b[3] = { 0.0f, 0.0f, 0.0f };
	skel_bone_pos(pet, "Bip01", b);
	float c = cosf(h.yaw), s = sinf(h.yaw);
	out[0] = h.x + c * b[0] + s * b[2];
	out[1] = h.y;
	out[2] = h.z - s * b[0] + c * b[2];
}

/* Lowest point of the posed monkey (model space), so his feet stand on the ground whatever the motion does. */
static float pose_floor(void)
{
	const Mesh *m = skel_mesh(pet);
	float lo = 0.0f;
	if (m->idx) return lo;
	u32 n = 0;
	for (int i = 0; i < m->nbatch; i++) if (m->batch[i].first + m->batch[i].count > n) n = m->batch[i].first + m->batch[i].count;
	for (u32 i = 0; i < n; i++) if (m->vbo[i].pos[1] < lo) lo = m->vbo[i].pos[1];
	return lo;
}

void hobo_draw(const C3D_Mtx *view)
{
	C3D_Mtx model, mv;
	Mtx_Identity(&model);
	Mtx_Translate(&model, h.x, h.y - pose_floor() * HOBO_DRAW_SCALE, h.z, true); /* user: no feet in the ground */
	Mtx_RotateY(&model, h.yaw, true);
	Mtx_Scale(&model, HOBO_DRAW_SCALE, HOBO_DRAW_SCALE, HOBO_DRAW_SCALE);
	Mtx_Multiply(&mv, view, &model);
	render_mesh(skel_mesh(pet), &mv);
}

#ifdef DEBUG_HOBO_CLIPS
/* debug: Hobo in front of the camera playing each of his 20 clips for 2 s, to match them against the reference video */
int hobo_debug_clips(float px, float py, float pz, float cam_yaw)
{
	static Anim *clip[20];
	static int k = -1;
	static float t;
	if (k < 0) {
		char path[48];
		for (int i = 0; i < 20; i++) { snprintf(path, sizeof(path), "romfs:/anim/hobo_%02d.canm", i); clip[i] = anim_load(path); }
		k = 0; t = 0.0f;
	}
	float rx = cosf(cam_yaw), rz = -sinf(cam_yaw); /* camera right */
	h.x = px - rx * 16.0f; h.z = pz - rz * 16.0f; h.y = py; /* beside Aidan, not behind him */
	ground_height(h.x, h.z, py + 50.0f, &h.y);
	h.yaw = cam_yaw; /* faces the camera */
	t += 1.0f / 30.0f;
	if (t >= 2.0f) { t = 0.0f; k = (k + 1) % 20; }
	if (clip[k]) skel_pose(pet, clip[k], t, true);
	return k;
}
#endif
