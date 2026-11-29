/* The pushable log on the cliff top (Area00 OBJSET_rolltree01_01, model entry 26). Before the push it rests at its
 * layout place (frame 0 of its stage motion, entry 68 OBJ_M_rolltree01); once pushed (scene 0005 shows the roll) it
 * lies at the bottom (the motion's last frame) for good, and its top is ground Aidan can stand on.
 * shortcut: the fallen log's standing surface is its posed bounding box top (the Wii collision for it is not traced). */
#include "common.h"
#include <stdlib.h>
#include <string.h>

static Skel *lg;
static Anim *roll;
static float W[12];        /* layout world matrix, rows of 4 */
static bool down, box_ok;
static float box[6];       /* fallen log world bounds: min xyz, max xyz */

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
void log_set_down(bool d) { down = d; box_ok = false; }
void log_center(float out[3]) { out[0] = W[3]; out[1] = W[7]; out[2] = W[11]; }

static void pose(void) { skel_pose(lg, roll, down ? anim_length(roll) * 0.999f : 0.0f, false); }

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
	pose();
	if (down && !box_ok) world_box();
	C3D_Mtx model, mv;
	Mtx_Identity(&model);
	for (int r = 0; r < 3; r++) { model.r[r].x = W[r * 4]; model.r[r].y = W[r * 4 + 1]; model.r[r].z = W[r * 4 + 2]; model.r[r].w = W[r * 4 + 3]; }
	Mtx_Multiply(&mv, view, &model);
	render_mesh(skel_mesh(lg), &mv);
}

/* The fallen log's top as ground (for ground_height): true if (x, z) is on it and its top is below from_y. */
bool log_ground(float x, float z, float from_y, float *y)
{
	if (!down || !box_ok) return false;
	if (x < box[0] || x > box[3] || z < box[2] || z > box[5] || box[4] > from_y) return false;
	*y = box[4];
	return true;
}
