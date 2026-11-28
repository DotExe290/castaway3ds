/* Area pick-ups and the bag. Placement comes from the Wii event list (tools/convert.py stage_items):
 * ground items on RANDOMOBJSET_ markers (FUN_800782a4, type 3) and items hung on palms/trees at their OBJ_<n>
 * nodes (type 4, they drop when the tree is shaken). Names: TextLink.bin section 5 (romfs:/item/names.txt). */
#include "common.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PLACED 128
#define MAX_KINDS  16
#define NAME_COUNT 414 /* item kinds, sum of the per-category counts at 0x802c3018 */
#define INV_SLOTS  16
#define INV_STACK  99
/* shortcut: reach, shake reach and fall gravity are 3DS stand-ins sized to Aidan (~28 units tall); the Wii
 * search code (CtuSearch3DItem / CtuSearchCatchItem) is not traced yet. Upgrade from those classes. */
#define PICK_R     14.0f
#define PICK_H     20.0f
#define SHAKE_R    26.0f
#define FALL_G     0.6f /* units per frame^2 */

typedef struct { u16 kind; u8 on_obj, pad; float x, y, z, lift; } ItemRec; /* romfs:/item/area00.bin record */
typedef struct { ItemRec r; float y, vy; u8 state, hung; } Placed; /* hung: still on its palm/tree */
enum { RESTING, FALLING, TAKEN };

static Placed placed[MAX_PLACED];
static int n_placed;
static int kinds[MAX_KINDS], n_kinds;
static Mesh meshes[MAX_KINDS];
static char names[NAME_COUNT][28];
static struct { u16 kind; u8 count; } inv[INV_SLOTS];
static int n_inv;

static int mesh_of(int kind)
{
	for (int i = 0; i < n_kinds; i++) if (kinds[i] == kind) return i;
	return -1;
}

bool items_load(void)
{
	size_t size;
	u8 *d = read_file("romfs:/item/area00.bin", &size);
	if (!d || size < 8 || memcmp(d, "CITM", 4)) { free(d); return false; }
	u32 n;
	memcpy(&n, d + 4, 4);
	n_placed = 0;
	for (u32 i = 0; i < n && n_placed < MAX_PLACED && 8 + (i + 1) * sizeof(ItemRec) <= size; i++) {
		Placed *p = &placed[n_placed++];
		memcpy(&p->r, d + 8 + i * sizeof(ItemRec), sizeof(ItemRec));
		if (mesh_of(p->r.kind) < 0 && n_kinds < MAX_KINDS) {
			char path[48], prefix[40];
			snprintf(prefix, sizeof(prefix), "romfs:/item/k%d", p->r.kind);
			snprintf(path, sizeof(path), "%s.cmsh", prefix);
			if (mesh_load_static(&meshes[n_kinds], path, prefix)) kinds[n_kinds++] = p->r.kind;
		}
	}
	free(d);
	FILE *f = fopen("romfs:/item/names.txt", "r");
	if (!f) return false;
	for (int i = 0; i < NAME_COUNT && fgets(names[i], sizeof(names[i]), f); i++) names[i][strcspn(names[i], "\r\n")] = 0;
	fclose(f);
	return true;
}

/* New game: every item back in place, empty bag. */
void items_reset(void)
{
	for (int i = 0; i < n_placed; i++) { placed[i].state = RESTING; placed[i].hung = placed[i].r.on_obj; placed[i].y = placed[i].r.y; placed[i].vy = 0.0f; }
	n_inv = 0;
}

const char *item_name(int kind) { return kind >= 0 && kind < NAME_COUNT ? names[kind] : ""; }
int inv_count(void) { return n_inv; }
int inv_kind(int i) { return inv[i].kind; }
int inv_amount(int i) { return inv[i].count; }

static bool inv_add(int kind)
{
	for (int i = 0; i < n_inv; i++)
		if (inv[i].kind == kind) { if (inv[i].count >= INV_STACK) return false; inv[i].count++; return true; }
	if (n_inv >= INV_SLOTS) return false;
	inv[n_inv].kind = kind;
	inv[n_inv++].count = 1;
	return true;
}

/* One frame. act = A pressed. Returns the kind picked up this frame, or -1. Taking: the nearest resting ground item
 * within reach; otherwise A under a palm/tree shakes loose the nearest item hung on it, which falls to the ground. */
int items_update(float px, float py, float pz, bool act)
{
	for (int i = 0; i < n_placed; i++) {
		Placed *p = &placed[i];
		if (p->state != FALLING) continue;
		p->vy -= FALL_G;
		p->y += p->vy;
		float gy;
		if (ground_height(p->r.x, p->r.z, p->y + 50.0f, &gy) && p->y <= gy + p->r.lift) {
			p->y = gy + p->r.lift;
			p->state = RESTING;
			p->hung = 0; /* lies on the ground now */
		}
	}
	if (!act) return -1;
	int best = -1, shake = -1;
	float bd = PICK_R * PICK_R, sd = SHAKE_R * SHAKE_R;
	for (int i = 0; i < n_placed; i++) {
		Placed *p = &placed[i];
		if (p->state != RESTING) continue;
		float dx = p->r.x - px, dz = p->r.z - pz, d2 = dx * dx + dz * dz;
		if (!p->hung) { if (d2 < bd && fabsf(p->y - py) < PICK_H) { bd = d2; best = i; } }
		else if (d2 < sd) { sd = d2; shake = i; }
	}
	if (best >= 0) {
		if (!inv_add(placed[best].r.kind)) return -1; /* bag full: leave it */
		placed[best].state = TAKEN;
		return placed[best].r.kind;
	}
	if (shake >= 0) { placed[shake].state = FALLING; placed[shake].vy = 0.0f; }
	return -1;
}

void items_draw(const C3D_Mtx *view)
{
	C3D_Mtx model, mv;
	for (int i = 0; i < n_placed; i++) {
		const Placed *p = &placed[i];
		int m = mesh_of(p->r.kind);
		if (p->state == TAKEN || m < 0) continue;
		Mtx_Identity(&model);
		Mtx_Translate(&model, p->r.x, p->y, p->r.z, true);
		Mtx_Multiply(&mv, view, &model);
		render_mesh(&meshes[m], &mv);
	}
}
