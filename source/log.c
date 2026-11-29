/* The pushable log on the cliff top (Area00 OBJSET_rolltree01_01, model entry 26). Before the push it rests at its
 * layout place (frame 0 of its stage motion, entry 68 OBJ_M_rolltree01); once pushed (scene 0005 shows the roll) it
 * lies at the bottom (the motion's last frame) for good, and its top is ground Aidan can stand on.
 * shortcut: the fallen log's standing surface is its posed bounding box top (the Wii collision for it is not traced). */
#include "common.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static Skel *lg;
static Anim *roll;
static float W[12];        /* layout world matrix, rows of 4 */
static bool down, box_ok;
static float frame;        /* 60 Hz frame into the roll motion: 0..105 pushed along, 105..150 falls, settles by 198 */
static float box[6];       /* fallen log world bounds: min xyz, max xyz */
static float up_box[6];    /* standing log world bounds (frame 0) */
static float settle;       /* fallen log moved down onto the sand (its motion stops it halfway down the cliff) */
static bool up_ok;

bool log_load(void)
{
	size_t n;
	u8 *d = read_file("romfs:/stage/log.bin", &n);
	if (!d || n < 52 || memcmp(d, "CLOG", 4)) { free(d); return false; }
	memcpy(W, d + 4, sizeof(W));
	free(d);
	return (lg = skel_load("romfs:/stage/log.cskn", "romfs:/stage/log")) && (roll = anim_load("romfs:/anim/log_roll.canm"));
}

bool log_is_down(void) { return down; }
void log_set_down(bool d) { down = d; box_ok = false; settle = 0.0f; frame = d ? 198.0f : 0.0f; }
void log_set_frame(float f) { frame = f; }
float log_frame(void) { return frame; }
void log_center(float out[3]) { out[0] = W[3]; out[1] = W[7]; out[2] = W[11]; }

static void pose(void)
{
	float t = frame / 60.0f, len = anim_length(roll);
	skel_pose(lg, roll, t < len ? t : len * 0.999f, false);
}

/* How far the log has moved from its layout place (world space), for Aidan to follow it while pushing. */
void log_offset(float out[3])
{
	float p0[3] = {0}, p[3] = {0}, f = frame;
	frame = 0.0f; pose(); skel_bone_pos(lg, "OBJ_M_rolltree01", p0);
	frame = f; pose(); skel_bone_pos(lg, "OBJ_M_rolltree01", p);
	for (int r = 0; r < 3; r++) out[r] = W[r * 4] * (p[0] - p0[0]) + W[r * 4 + 1] * (p[1] - p0[1]) + W[r * 4 + 2] * (p[2] - p0[2]);
}

static void world_box(void)
{
	const Mesh *m = skel_mesh(lg);
	for (int c = 0; c < 3; c++) { box[c] = 1e9f; box[3 + c] = -1e9f; }
	for (int i = 0; i < m->nbatch; i++)
		for (u32 k = m->batch[i].first; k < m->batch[i].first + m->batch[i].count; k++) {
			const float *p = m->vbo[m->idx ? m->idx[k] : k].pos;
			for (int r = 0; r < 3; r++) {
				float v = W[r * 4] * p[0] + W[r * 4 + 1] * p[1] + W[r * 4 + 2] * p[2] + W[r * 4 + 3];
				if (v < box[r]) box[r] = v;
				if (v > box[3 + r]) box[3 + r] = v;
			}
		}
	box_ok = true;
}

void log_draw(const C3D_Mtx *view)
{
	if (!up_ok) { /* the standing log's bounds, once */
		float f = frame; frame = 0.0f; pose(); world_box(); memcpy(up_box, box, sizeof(box)); up_ok = true; frame = f; box_ok = false;
	}
	pose();
	if (down && !box_ok) {
		/* shortcut: the roll motion ends with the log hanging against the cliff (user diagrams); it is settled so its
		 * bottom sits on the sand found under its middle. The Wii landing (motion + collision) is not traced. */
		world_box();
		float gy;
		if (ground_height((box[0] + box[3]) / 2, (box[2] + box[5]) / 2, (box[1] + box[4]) / 2, &gy)) settle = gy - box[1];
		box[1] += settle; box[4] += settle;
	}
	C3D_Mtx model, mv;
	Mtx_Identity(&model);
	for (int r = 0; r < 3; r++) { model.r[r].x = W[r * 4]; model.r[r].y = W[r * 4 + 1]; model.r[r].z = W[r * 4 + 2]; model.r[r].w = W[r * 4 + 3]; }
	if (down) model.r[1].w += settle;
	Mtx_Multiply(&mv, view, &model);
	render_mesh(skel_mesh(lg), &mv);
}

/* The fallen log's top as ground (for ground_height): true if (x, z) is on it and its top is below from_y. */
bool log_ground(float x, float z, float from_y, float *y)
{
	if (!down || !box_ok) return false;
	if (x < box[0] || x > box[3] || z < box[2] || z > box[5] || box[1] > from_y) return false; /* above its bottom: on top (never inside it) */
	*y = box[4];
	return true;
}

#ifdef AUTOSTART_LOG
/* debug: the posed log's world bounds this frame */
void log_debug(char *out, int n)
{
	pose();
	world_box();
	if (down) { box[1] += settle; box[4] += settle; }
	snprintf(out, n, "log %.0f %.0f %.0f / %.0f %.0f %.0f nb %d", box[0], box[1], box[2], box[3], box[4], box[5], skel_mesh(lg)->nbatch);
	box_ok = down;
}
#endif

/* The standing log is also baked into the island's ground mesh (COL_base01) as a bump with only the log's own surfaces
 * under it, so once it has rolled away its old place needs the cliff top's level instead (out = that place's bounds). */
bool log_cut(float x, float z, float out[6])
{
	if (!down || !up_ok || x < up_box[0] || x > up_box[3] || z < up_box[2] || z > up_box[5]) return false;
	if (box_ok && x >= box[0] && x <= box[3] && z >= box[2] && z <= box[5]) return false; /* over the fallen log: its top rules */
	memcpy(out, up_box, sizeof(up_box));
	return true;
}
