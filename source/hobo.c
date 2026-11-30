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
static Anim *a_idle, *a_walk, *a_run, *a_leap, *a_climb, *a_down, *a_jump;
/* Coconut fetch (3DS pointing + A): run to the palm, leap on (clip 11), climb (clip 12) with the climb-mode
 * acceleration of the animal AI FUN_801500ac (+0x1b88 = 1: speed += 0.03 x frame step, r2-0x52e8), knock the coconut
 * loose at the top, come down (clip 13) under the fall gravity (0.05 x frame step, r2-0x52ec). Frame step 2 = the
 * Wii's 60 Hz steps at 30 fps. Clip roles from filming all 20 pet clips (clip = motion id, FUN_8003e360).
 * shortcut: trunk offset, the top's height below the coconut and the hand-off between states are 3DS stand-ins;
 * the Wii pet command code that drives this is not found yet. */
#define FETCH_CLIMB_ACC (0.03f * 2.0f)
#define FETCH_FALL_ACC  (0.05f * 2.0f)
#define FETCH_TRUNK     3.0f  /* clings this far out from the trunk centre */
#define FETCH_BELOW     8.0f  /* stops this far under the coconut */
enum { F_NONE, F_RUN, F_LEAP, F_CLIMB, F_DOWN };
#define FETCH_FIND_TRUNK 40.0f /* the palm's trunk hull is looked for this far from the coconut */
/* The trunk as a line (palms lean): through the hull's middle (mx, my, mz) and the coconut (tx, ty, tz), so Hobo
 * climbs along it instead of straight up under the coconut (user: he floated beside the trunk; video 8:22 shows him
 * pressed to it). */
static struct { int st, item; float tx, ty, tz, mx, my, mz, top, v, climb; } fe;
static void trunk_at(float y, float *x, float *z)
{
	float k = fe.ty != fe.my ? (y - fe.my) / (fe.ty - fe.my) : 0.0f;
	*x = fe.mx + (fe.tx - fe.mx) * k;
	*z = fe.mz + (fe.tz - fe.mz) * k;
}
static struct { float x, y, z, yaw, t; const Anim *cur; } h;
/* Riding: Hobo hangs on Aidan's back whenever he isn't fetching or left on the ground by a scene (user; the whole
 * reference video). As the scenes do it (0004 / 0005 / 7105 Mdl tracks): attached to Aidan's bone 43 chr_01_Bone01
 * (chr01.cskn = kind0.cskn bone order) with an identity local transform, playing pet clip 0, at scale 1.
 * He jumps on with pet clip 16 (one of the filmed jumps). */
#define RIDE_BONE 43
#define MOUNT_ARC 8.0f /* shortcut: peak of the jump above the straight line, by eye (pet hop code not found) */
static bool riding;
static float mount_t = -1.0f, mount_from[3]; /* jumping up onto Aidan's back: clip 16 time, start point */
static float ride_m[12]; /* his world 3x4 while riding, from the last draw (the dismount starts there) */
bool hobo_riding(void) { return riding; }

bool hobo_load(void)
{
	return (pet = skel_load("romfs:/chr/kind2.cskn", "romfs:/chr/kind2"))
	    && (a_idle = anim_load("romfs:/anim/hobo_idle.canm"))
	    && (a_walk = anim_load("romfs:/anim/hobo_walk.canm"))
	    && (a_run = anim_load("romfs:/anim/hobo_run.canm"))
	    && (a_leap = anim_load("romfs:/anim/hobo_11.canm")) && (a_climb = anim_load("romfs:/anim/hobo_12.canm"))
	    && (a_down = anim_load("romfs:/anim/hobo_13.canm")) && (a_jump = anim_load("romfs:/anim/hobo_16.canm"));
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
	riding = true; /* starts on Aidan's back */
	mount_t = -1.0f;
	h.cur = a_idle;
}

bool hobo_busy(void) { return fe.st != F_NONE; }

bool hobo_fetch(int item)
{
	if (fe.st != F_NONE || !items_still_hung(item)) return false;
	if (mount_t >= 0.0f) { mount_t = -1.0f; ground_height(h.x, h.z, h.y + 20.0f, &h.y); } /* called off mid-jump */
	if (riding) { /* off Aidan's back onto the ground under where he hung */
		riding = false;
		h.x = ride_m[3]; h.z = ride_m[11];
		ground_height(h.x, h.z, ride_m[7] + 20.0f, &h.y);
	}
	float p[3];
	items_hung_pos(item, p);
	fe.st = F_RUN; fe.item = item; fe.tx = p[0]; fe.ty = p[1]; fe.tz = p[2]; fe.top = p[1] - FETCH_BELOW; fe.v = 0.0f; fe.climb = 0.0f;
	float hull[5];
	if (objcol_nearest(p[0], p[2], FETCH_FIND_TRUNK, hull)) { fe.mx = hull[0]; fe.mz = hull[1]; fe.my = (hull[2] + hull[3]) / 2; }
	else { fe.mx = p[0]; fe.mz = p[2]; fe.my = p[1]; } /* no hull: straight up under the coconut */
	return true;
}

/* One fetch frame; returns true when the coconut was knocked loose this frame. */
static bool fetch_update(void)
{
	bool knocked = false;
	float bx, bz;
	trunk_at(h.y + fe.climb, &bx, &bz); /* the trunk at his height */
	float dx = bx - h.x, dz = bz - h.z, d = sqrtf(dx * dx + dz * dz);
	if (fe.st == F_RUN) {
		if (d > 0.01f) h.yaw += wrap(atan2f(dx, dz) - h.yaw) * HOBO_TURN_BLEND;
		if (d > FETCH_TRUNK + 1.0f) {
			float nx = h.x + sinf(h.yaw) * HOBO_STEP_RUN, nz = h.z + cosf(h.yaw) * HOBO_STEP_RUN, ny;
			if (ground_height(nx, nz, h.y + 50.0f, &ny)) { h.x = nx; h.z = nz; h.y = ny; }
			if (h.cur != a_run) { h.cur = a_run; h.t = 0.0f; }
		} else { fe.st = F_LEAP; h.yaw = atan2f(dx, dz); h.cur = a_leap; h.t = 0.0f; }
	} else if (fe.st == F_LEAP) {
		if (h.t >= anim_length(a_leap)) { fe.st = F_CLIMB; h.cur = a_climb; h.t = 0.0f; }
	} else if (fe.st == F_CLIMB) {
		float top = fe.top - h.y;
		fe.v += FETCH_CLIMB_ACC;
		fe.climb += fe.v;
		if (fe.climb >= top) {
			fe.climb = top > 0.0f ? top : 0.0f;
			items_knock(fe.item); knocked = true;
			fe.st = F_DOWN; fe.v = 0.0f; h.cur = a_down; h.t = 0.0f;
		}
	} else if (fe.st == F_DOWN) {
		fe.v -= FETCH_FALL_ACC;
		fe.climb += fe.v;
		if (fe.climb <= 0.0f) { fe.climb = 0.0f; fe.st = F_NONE; h.cur = a_idle; h.t = 0.0f; }
	}
	h.t += 1.0f / 30.0f;
	skel_pose(pet, h.cur, h.t, h.cur == a_run || h.cur == a_climb);
	if (fe.st == F_CLIMB || fe.st == F_DOWN) {
		/* his BODY (Bip01) against the trunk at his height, facing it: the climb clips keep the body well off the model
		 * origin, so placing the origin there left him floating beside the tree (user) */
		float b[3] = { 0.0f, 0.0f, 0.0f };
		skel_bone_pos(pet, "Bip01", b);
		float c = cosf(h.yaw), s = sinf(h.yaw), ox = (c * b[0] + s * b[2]) * HOBO_DRAW_SCALE, oz = (-s * b[0] + c * b[2]) * HOBO_DRAW_SCALE;
		trunk_at(h.y + fe.climb, &bx, &bz);
		h.x = bx - s * FETCH_TRUNK - ox; h.z = bz - c * FETCH_TRUNK - oz;
	}
	return knocked;
}

bool hobo_update(float px, float pz)
{
	if (fe.st != F_NONE) return fetch_update();
	if (riding) {
		if (h.cur != a_idle) { h.cur = a_idle; h.t = 0.0f; }
		h.t += 1.0f / 30.0f;
		skel_pose(pet, a_idle, h.t, true);
		return false;
	}
	float dx = px - h.x, dz = pz - h.z, d = sqrtf(dx * dx + dz * dz);
	if (mount_t >= 0.0f) { /* the jump: clip 16 while he arcs from where he took off to Aidan's back */
		mount_t += 1.0f / 30.0f;
		float len = anim_length(a_jump), k = mount_t / len;
		if (k >= 1.0f) { mount_t = -1.0f; riding = true; h.cur = a_idle; h.t = 0.0f; skel_pose(pet, a_idle, 0.0f, true); return false; }
		h.x = mount_from[0] + (ride_m[3] - mount_from[0]) * k;
		h.z = mount_from[2] + (ride_m[11] - mount_from[2]) * k;
		h.y = mount_from[1] + (ride_m[7] - mount_from[1]) * k + MOUNT_ARC * 4.0f * k * (1.0f - k);
		h.yaw += wrap(atan2f(dx, dz) - h.yaw) * HOBO_TURN_BLEND;
		h.cur = a_jump; h.t = mount_t;
		skel_pose(pet, a_jump, mount_t, false);
		return false;
	}
	if (d < HOBO_STOP_AT) { mount_t = 0.0f; mount_from[0] = h.x; mount_from[1] = h.y; mount_from[2] = h.z; return false; } /* caught up: jump on */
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
	return false;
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
	float lo = 1e9f;
	for (int i = 0; i < m->nbatch; i++) /* indexed or not: every vertex the batches draw */
		for (u32 k = m->batch[i].first; k < m->batch[i].first + m->batch[i].count; k++) {
			float y = m->vbo[m->idx ? m->idx[k] : k].pos[1];
			if (y < lo) lo = y;
		}
	return lo < 1e8f ? lo : 0.0f;
}

void hobo_draw(const C3D_Mtx *view, const Skel *aidan, float ax, float ay, float az, float ayaw)
{
	C3D_Mtx model, mv;
	Mtx34 bw;
	if (skel_bone_world(aidan, RIDE_BONE, &bw)) { /* Aidan's placement x his back bone (kept for the jump target) */
		C3D_Mtx a, b;
		Mtx_Identity(&a);
		Mtx_Translate(&a, ax, ay, az, true);
		Mtx_RotateY(&a, ayaw, true);
		Mtx_Identity(&b);
		for (int r = 0; r < 3; r++) { b.r[r].x = bw.m[r][0]; b.r[r].y = bw.m[r][1]; b.r[r].z = bw.m[r][2]; b.r[r].w = bw.m[r][3]; }
		Mtx_Multiply(&model, &a, &b);
		for (int r = 0; r < 3; r++) { ride_m[r * 4] = model.r[r].x; ride_m[r * 4 + 1] = model.r[r].y; ride_m[r * 4 + 2] = model.r[r].z; ride_m[r * 4 + 3] = model.r[r].w; }
		if (riding) {
			Mtx_Multiply(&mv, view, &model);
			render_mesh(skel_mesh(pet), &mv);
			return;
		}
	}
	Mtx_Identity(&model);
	float lift = mount_t >= 0.0f ? 0.0f : fe.climb - pose_floor() * HOBO_DRAW_SCALE; /* mid-jump: h.y is the arc itself */
	Mtx_Translate(&model, h.x, h.y + lift, h.z, true); /* lowest point on the ground (or at his climb height) */
	Mtx_RotateY(&model, h.yaw, true);
	float sc = mount_t >= 0.0f ? HOBO_DRAW_SCALE + (1.0f - HOBO_DRAW_SCALE) * (mount_t / anim_length(a_jump)) : HOBO_DRAW_SCALE; /* to the riding scale 1 */
	Mtx_Scale(&model, sc, sc, sc);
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
	h.x = px; h.z = pz; h.y = py; /* in Aidan's place (he is hidden in this viewer) */
	ground_height(h.x, h.z, py + 50.0f, &h.y);
	h.yaw = cam_yaw + 0.6f; /* three-quarter view towards the camera */
	t += 1.0f / 30.0f;
	if (t >= 2.5f) { t = 0.0f; k = (k + 1) % 20; }
	if (clip[k]) skel_pose(pet, clip[k], t, true);
	return k;
}
#endif

/* Hobo exactly at (x, z) facing yaw, on the ground (where a scene leaves him). */
void hobo_place(float x, float y, float z, float yaw)
{
	hobo_start(x, y, z, yaw);
	h.x = x; h.z = z; h.y = y;
	ground_height(h.x, h.z, y + 50.0f, &h.y);
	riding = false; /* a scene left him on the ground: he runs back and hops on */
	mount_t = -1.0f;
}
