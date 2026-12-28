/* Area pick-ups and the bag. Placement comes from the Wii event list (tools/convert.py stage_items):
 * ground items on RANDOMOBJSET_ markers (FUN_800782a4, type 3) and items hung on palms/trees at their OBJ_<n>
 * nodes (type 4, they drop when the tree is shaken). Names: TextLink.bin section 5 (romfs:/item/names.txt). */
#include "common.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Picked item rising out of sight (reference video: it floats up and fades as Aidan takes it).
 * shortcut: rise and time by eye from the video; the Wii's item pick-up effect code is not traced. */
#define LIFT_SECONDS 0.6f
#define LIFT_RISE    8.0f
static int lift_i = -1;
static float lift_t;


#define MAX_PLACED 128
#define MAX_KINDS  32
#define NAME_COUNT 414 /* item kinds, sum of the per-category counts at 0x802c3018 */
/* Bag: one slot per item, stacking only up to the item's own limit (item row field 4 >> 24, 0x802b0af0: 1 for most,
 * 10 for arrows). INV_SLOTS = the 3 x 7 slots of the pause ITEM layout (Game2D group 30). */
#define INV_SLOTS  21
/* shortcut: reach, shake reach and fall gravity are 3DS stand-ins sized to Aidan (~28 units tall); the Wii
 * search code (CtuSearch3DItem / CtuSearchCatchItem) is not traced yet. Upgrade from those classes. */
#define PICK_R     18.0f /* user: easier to reach */
#define PICK_H     20.0f
#define SHAKE_R    40.0f /* crown search radius: the hung item's trunk is looked for this far from it */
#define SHAKE_REACH 7.0f /* user: closer (was ~2 m off the crown); Aidan within this of the trunk's bark */
#define FALL_G     0.6f /* units per frame^2 */

typedef struct { u16 kind; u8 on_obj, pad; float x, y, z, lift; } ItemRec; /* romfs:/item/area00.bin record */
typedef struct { ItemRec r; float y, vy; u8 state, hung; } Placed; /* hung: still on its palm/tree */
enum { RESTING, FALLING, TAKEN };

/* One table per converted area, all resident; the names below are the current area's. */
static const u8 area_ids[] = { 0, 4 };
#define N_AREAS (int)(sizeof(area_ids))
static Placed all_placed[N_AREAS][MAX_PLACED];
static int all_n[N_AREAS];
static int cur; /* index into area_ids */
#define placed all_placed[cur]
#define n_placed all_n[cur]
/* romfs:/item/area00_days.bin: days until an item first appears / comes back once taken (0 = never). Days left count
 * in r.pad while TAKEN (a spare byte, so older saves still load; their taken items have 0 there and are back the
 * next day). */
static u8 all_days[N_AREAS][MAX_PLACED][2];
#define days all_days[cur]
static int kinds[MAX_KINDS], n_kinds;
static Mesh meshes[MAX_KINDS];
static char names[NAME_COUNT][28];
static struct { u16 kind; u8 count; } inv[INV_SLOTS];
static int n_inv;
static u8 stack_max[NAME_COUNT], food_full[NAME_COUNT], food_drink[NAME_COUNT], edible[NAME_COUNT];
/* Make recipes (item/recipes.bin from 0x802b5f08): result kind + up to 5 ingredient kinds; tabs list recipe ids */
#define MAX_RECIPES 80
#define MAX_TABS 10
static s32 recipe[MAX_RECIPES][6];
static int n_recipes, tab_n[MAX_TABS], tab_r[MAX_TABS][24], n_tabs;

static int mesh_of(int kind)
{
	for (int i = 0; i < n_kinds; i++) if (kinds[i] == kind) return i;
	return -1;
}

static bool items_load_area(void)
{
	size_t size;
	char path[48];
	snprintf(path, sizeof(path), "romfs:/item/area%02d.bin", area_ids[cur]);
	u8 *d = read_file(path, &size);
	if (!d || size < 8 || memcmp(d, "CITM", 4)) { free(d); return false; }
	u32 n;
	memcpy(&n, d + 4, 4);
	n_placed = 0;
	for (u32 i = 0; i < n && n_placed < MAX_PLACED && 8 + (i + 1) * sizeof(ItemRec) <= size; i++) {
		Placed *p = &placed[n_placed++];
		memcpy(&p->r, d + 8 + i * sizeof(ItemRec), sizeof(ItemRec));
		if (mesh_of(p->r.kind) < 0 && n_kinds < MAX_KINDS) {
			char prefix[40];
			snprintf(prefix, sizeof(prefix), "romfs:/item/k%d", p->r.kind);
			snprintf(path, sizeof(path), "%s.cmsh", prefix);
			if (mesh_load_static(&meshes[n_kinds], path, prefix)) kinds[n_kinds++] = p->r.kind;
		}
	}
	free(d);
	snprintf(path, sizeof(path), "romfs:/item/area%02d_days.bin", area_ids[cur]);
	if ((d = read_file(path, &size))) memcpy(days, d, size < sizeof(days) ? size : sizeof(days));
	free(d);
	return true;
}

/* Aidan is in area n now */
void items_area(int n)
{
	for (int i = 0; i < N_AREAS; i++) if (area_ids[i] == n) cur = i;
	lift_i = -1;
}

bool items_load(void)
{
	size_t size;
	u8 *d;
	for (cur = 0; cur < N_AREAS; cur++) if (!items_load_area()) { cur = 0; return false; }
	cur = 0;
	FILE *f = fopen("romfs:/item/names.txt", "r");
	if (!f) return false;
	for (int i = 0; i < NAME_COUNT && fgets(names[i], sizeof(names[i]), f); i++) names[i][strcspn(names[i], "\r\n")] = 0;
	fclose(f);
	d = read_file("romfs:/item/recipes.bin", &size);
	if (!d || size < 8 || memcmp(d, "CRCP", 4)) { free(d); return false; }
	size_t o = 4;
	u32 v;
#define RD(x) do { if (o + 4 > size) { free(d); return false; } memcpy(&v, d + o, 4); o += 4; x = v; } while (0)
	RD(n_tabs);
	if (n_tabs > MAX_TABS) n_tabs = MAX_TABS;
	for (int t = 0; t < n_tabs; t++) {
		RD(tab_n[t]);
		for (u32 i = 0; i < (u32)tab_n[t]; i++) { u32 r; RD(r); if (i < 24) tab_r[t][i] = r; }
		if (tab_n[t] > 24) tab_n[t] = 24;
	}
	RD(n_recipes);
	if (n_recipes > MAX_RECIPES || o + n_recipes * 24 + 4 * NAME_COUNT > size) { free(d); return false; }
	memcpy(recipe, d + o, n_recipes * 24);
	o += n_recipes * 24;
	memcpy(stack_max, d + o, NAME_COUNT);
	memcpy(food_full, d + o + NAME_COUNT, NAME_COUNT);
	memcpy(food_drink, d + o + 2 * NAME_COUNT, NAME_COUNT);
	memcpy(edible, d + o + 3 * NAME_COUNT, NAME_COUNT);
#undef RD
	free(d);
	return true;
}

/* New game: every item back in place, empty bag. */
void items_reset(void)
{
	int here = cur;
	for (cur = 0; cur < N_AREAS; cur++) {
	for (int i = 0; i < n_placed; i++) { placed[i].state = RESTING; placed[i].hung = placed[i].r.on_obj; placed[i].y = placed[i].r.y; placed[i].vy = 0.0f; }
	for (int i = 0; i < n_placed; i++) if ((placed[i].r.pad = days[i][0])) placed[i].state = TAKEN; /* not there yet */
	}
	cur = here;
	n_inv = 0;
}

/* Dawn: FUN_800c42f4 counts every item's days down, FUN_800c743c puts it back at 0.
 * shortcut: the season / weather conditions (+0x14 / +0x15, FUN_800c7758) are 0 = always for all of Area00. */
void items_new_day(void)
{
	int here = cur;
	for (cur = 0; cur < N_AREAS; cur++)
	for (int i = 0; i < n_placed; i++) {
		Placed *p = &placed[i];
		if (p->state != TAKEN || (p->r.pad && --p->r.pad)) continue;
		p->state = RESTING; p->hung = p->r.on_obj; p->y = p->r.y; p->vy = 0.0f;
	}
	cur = here;
}

const char *item_name(int kind) { return kind >= 0 && kind < NAME_COUNT ? names[kind] : ""; }
int inv_count(void) { return n_inv; }
int inv_kind(int i) { return inv[i].kind; }
int inv_amount(int i) { return inv[i].count; }

int inv_capacity(void) { return INV_SLOTS; }

bool inv_add(int kind)
{
	int lim = stack_max[kind] ? stack_max[kind] : 1;
	for (int i = 0; i < n_inv; i++)
		if (inv[i].kind == kind && inv[i].count < lim) { inv[i].count++; return true; }
	if (n_inv >= INV_SLOTS) return false;
	inv[n_inv].kind = kind;
	inv[n_inv++].count = 1;
	return true;
}

int inv_total(int kind)
{
	int n = 0;
	for (int i = 0; i < n_inv; i++) if (inv[i].kind == kind) n += inv[i].count;
	return n;
}

/* Remove one of kind (last slot holding it first); empty slots close up. */
bool inv_take(int kind)
{
	for (int i = n_inv - 1; i >= 0; i--)
		if (inv[i].kind == kind) {
			if (--inv[i].count == 0) { memmove(&inv[i], &inv[i + 1], (n_inv - i - 1) * sizeof(inv[0])); n_inv--; }
			return true;
		}
	return false;
}

/* Eat / drink from the bag, FUN_8006f6e8 -> FUN_8006e6bc -> FUN_8006e904: hydration += row field 9, fullness +=
 * field 8; Red Medicine (330) adds 50 strength and Yellow Medicine (331) 50 stamina (r2-0x7488 = 50.0).
 * shortcut: a drunk Water Bottle becomes the empty bottle listed before it (322 -> 321 plastic, 324 -> 323 glass),
 * read off the item list; the Wii bottle swap is not traced. Cooked dishes (kinds 181-261) are not handled yet. */
#define KIND_RED_MEDICINE    330
#define KIND_YELLOW_MEDICINE 331
#define EAT_MEDICINE         50.0f
int item_use(int slot)
{
	if (slot < 0 || slot >= n_inv) return 0;
	int k = inv[slot].kind;
	if (!edible[k]) return (k == 321 || k == 323) ? 2 : 0; /* empty plastic / glass bottle */
	survival_add(STAT_HYDRATION, food_drink[k]);
	survival_add(STAT_FULLNESS, food_full[k]);
	if (k == KIND_RED_MEDICINE) survival_add(STAT_STRENGTH, EAT_MEDICINE);
	if (k == KIND_YELLOW_MEDICINE) survival_add(STAT_STAMINA, EAT_MEDICINE);
	inv_take(k);
	if (k == 322 || k == 324) inv_add(k - 1);
	return 1;
}

/* a cooked dish's values (FUN_800d6e8c): the ingredients' row fields 9 (hydration) and 8 (fullness) summed */
void item_food_sum(const int *kinds, int n, int *drink, int *full)
{
	*drink = *full = 0;
	for (int i = 0; i < n; i++) if (kinds[i] >= 0 && kinds[i] < NAME_COUNT) { *drink += food_drink[kinds[i]]; *full += food_full[kinds[i]]; }
}

int make_tabs(void) { return n_tabs; }
int make_tab_count(int t) { return t >= 0 && t < n_tabs ? tab_n[t] : 0; }
int make_tab_recipe(int t, int i) { return tab_r[t][i]; }
int recipe_result(int r) { return recipe[r][0]; }
int recipe_ingredients(int r, int out[5])
{
	int n = 0;
	for (int i = 1; i < 6 && recipe[r][i] >= 0; i++) out[n++] = recipe[r][i];
	return n;
}

/* Every ingredient on hand (duplicates count separately) and room for the result. */
bool recipe_possible(int r)
{
	int ing[5], n = recipe_ingredients(r, ing);
	for (int i = 0; i < n; i++) {
		int need = 0;
		for (int j = 0; j < n; j++) need += ing[j] == ing[i];
		if (inv_total(ing[i]) < need) return false;
	}
	return true;
}

bool recipe_make(int r)
{
	if (!recipe_possible(r)) return false;
	int ing[5], n = recipe_ingredients(r, ing);
	for (int i = 0; i < n; i++) inv_take(ing[i]);
	if (!inv_add(recipe[r][0])) { for (int i = 0; i < n; i++) inv_add(ing[i]); return false; } /* bag full: undo */
	return true;
}

/* One frame. act = A pressed. Returns the kind picked up this frame, or -1. Taking: the nearest resting ground item
 * within reach; otherwise A under a palm/tree shakes loose the nearest item hung on it, which falls to the ground. */
/* Nearest resting ground item within reach (*best) and nearest item hung on a palm/tree within shaking reach (*shake). */
static void in_reach(float px, float py, float pz, int *best, int *shake)
{
	*best = *shake = -1;
	float bd = PICK_R * PICK_R, sd = 1e30f;
	for (int i = 0; i < n_placed; i++) {
		Placed *p = &placed[i];
		if (p->state != RESTING) continue;
		float dx = p->r.x - px, dz = p->r.z - pz, d2 = dx * dx + dz * dz;
		if (!p->hung) { if (d2 < bd && fabsf(p->y - py) < PICK_H) { bd = d2; *best = i; } }
		else if (d2 < SHAKE_R * SHAKE_R) { /* reach from the trunk under it (its OBJCOL hull); no hull: from the item */
			float h[5], r = SHAKE_REACH;
			if (objcol_nearest(p->r.x, p->r.z, SHAKE_R, h)) { dx = h[0] - px; dz = h[1] - pz; r += h[4]; }
			float t2 = dx * dx + dz * dz;
			if (t2 < r * r && t2 < sd) { sd = t2; *shake = i; }
		}
	}
}

/* What A would do here: ITEM_ACT_PICK, ITEM_ACT_SHAKE or ITEM_ACT_NONE (for the context icon). */
#ifdef DEBUG_ITEMS
void items_debug(float px, float pz, char *out, int n)
{
	float bd = 1e9f; int bi = -1;
	for (int i = 0; i < n_placed; i++) { float dx = placed[i].r.x - px, dz = placed[i].r.z - pz, d = dx * dx + dz * dz; if (d < bd) { bd = d; bi = i; } }
	snprintf(out, n, "n=%d near=%d d=%.1f st=%d hung=%d y=%.1f", n_placed, bi, sqrtf(bd), bi >= 0 ? placed[bi].state : -1, bi >= 0 ? placed[bi].hung : -1, bi >= 0 ? placed[bi].y : 0.0f);
}
#endif
int items_shake_kind(float px, float py, float pz)
{
	int best, shake;
	in_reach(px, py, pz, &best, &shake);
	return shake >= 0 ? (int)placed[shake].r.kind : -1;
}

int items_action(float px, float py, float pz)
{
	int best, shake;
	in_reach(px, py, pz, &best, &shake);
	return best >= 0 ? ITEM_ACT_PICK : shake >= 0 ? ITEM_ACT_SHAKE : ITEM_ACT_NONE;
}

int items_update(float px, float py, float pz, bool act, int *event)
{
	*event = ITEM_EV_NONE;
	for (int i = 0; i < n_placed; i++) {
		Placed *p = &placed[i];
		if (p->state != FALLING) continue;
		p->vy -= FALL_G;
		p->y += p->vy;
		float gy;
		if (ground_height(p->r.x, p->r.z, p->y + 50.0f, &gy) && p->y <= gy + p->r.lift) {
			p->y = gy + p->r.lift;
			p->state = RESTING;
			*event = ITEM_EV_LAND;
			p->hung = 0; /* lies on the ground now */
		}
	}
	if (!act) return -1;
	int best, shake;
	in_reach(px, py, pz, &best, &shake);
	if (best >= 0) {
		if (!inv_add(placed[best].r.kind)) { *event = ITEM_EV_FULL; return -1; } /* bag full: leave it */
		placed[best].state = TAKEN;
		placed[best].r.pad = days[best][1] ? days[best][1] : 0xff; /* FUN_800788c8: 0 days -> -1 */
		lift_i = best; lift_t = 0.0f;
		*event = ITEM_EV_PICK;
		return placed[best].r.kind;
	}
	if (shake >= 0) { placed[shake].state = FALLING; placed[shake].vy = 0.0f; *event = ITEM_EV_SHAKE; }
	return -1;
}

void items_draw(const C3D_Mtx *view)
{
	C3D_Mtx model, mv;
	if (lift_i >= 0) lift_t += 1.0f / 30.0f;
	for (int i = 0; i < n_placed; i++) {
		const Placed *p = &placed[i];
		int m = mesh_of(p->r.kind);
		float k = (i == lift_i && lift_t < LIFT_SECONDS) ? lift_t / LIFT_SECONDS : -1.0f; /* just picked: floats up, fades */
		if ((p->state == TAKEN && k < 0.0f) || m < 0) continue;
		Mtx_Identity(&model);
		Mtx_Translate(&model, p->r.x, p->y + (k > 0.0f ? LIFT_RISE * k : 0.0f), p->r.z, true);
		Mtx_Multiply(&mv, view, &model);
		if (k >= 0.0f) render_set_alpha(1.0f - k);
		render_mesh(&meshes[m], &mv);
		if (k >= 0.0f) render_set_alpha(1.0f);
	}
}

/* Save data: every placed item's state of Aidan's Island (area 0, wherever he is) and the bag, as raw bytes (save.c). */
size_t items_state(void *out)
{
	int here = cur;
	cur = 0;
	size_t n = sizeof(placed) + sizeof(n_placed) + sizeof(inv) + sizeof(n_inv);
	if (out) {
		u8 *o = out;
		memcpy(o, placed, sizeof(placed)); o += sizeof(placed);
		memcpy(o, &n_placed, sizeof(n_placed)); o += sizeof(n_placed);
		memcpy(o, inv, sizeof(inv)); o += sizeof(inv);
		memcpy(o, &n_inv, sizeof(n_inv));
	}
	cur = here;
	return n;
}
void items_restore(const void *in)
{
	const u8 *p = in;
	int n;
	cur = 0; /* items_area() follows once the area is known */
	memcpy(&n, p + sizeof(placed), sizeof(n));
	if (n != n_placed) return; /* different item layout (older save): keep the fresh island */
	memcpy(placed, p, sizeof(placed)); p += sizeof(placed) + sizeof(n_placed);
	memcpy(inv, p, sizeof(inv)); p += sizeof(inv);
	memcpy(&n_inv, p, sizeof(n_inv));
}

/* The other areas: {state, days left, hung} per record. A falling item is saved as resting where it lands. */
size_t items_state_far(void *out)
{
	u8 (*o)[MAX_PLACED][3] = out;
	for (int a = 1; out && a < N_AREAS; a++)
		for (int i = 0; i < MAX_PLACED; i++) {
			const Placed *p = &all_placed[a][i];
			o[a - 1][i][0] = p->state; o[a - 1][i][1] = p->r.pad; o[a - 1][i][2] = p->hung;
		}
	return (N_AREAS - 1) * MAX_PLACED * 3;
}
void items_restore_far(const void *in)
{
	const u8 (*o)[MAX_PLACED][3] = in;
	for (int a = 1; a < N_AREAS; a++)
		for (int i = 0; i < all_n[a]; i++) {
			Placed *p = &all_placed[a][i];
			p->state = o[a - 1][i][0] <= TAKEN ? o[a - 1][i][0] : RESTING;
			p->r.pad = o[a - 1][i][1];
			p->hung = o[a - 1][i][2] && p->r.on_obj;
			p->y = p->r.y; p->vy = 0.0f;
			if (p->r.on_obj && !p->hung && p->state == RESTING) p->state = FALLING; /* shaken down: settles again */
		}
}

/* First-person pointing (3DS: the view centre is the Wii pointer): the coconut hung on a palm that the view points at
 * within the cone cos_max and range, or -1. Coconut kind 140 (item names, TextLink section 5): palms are the
 * "Coconut Tree" pointing objects (main.dol name table 0x802eedd8 index 1). */
#define KIND_COCONUT 140
int items_aim(float ex, float ey, float ez, float dx, float dy, float dz, float cos_max, float range)
{
	int best = -1;
	float bc = cos_max;
	for (int i = 0; i < n_placed; i++) {
		const Placed *p = &placed[i];
		if (!p->hung || p->state != RESTING || p->r.kind != KIND_COCONUT) continue;
		float vx = p->r.x - ex, vy = p->y - ey, vz = p->r.z - ez, l = sqrtf(vx * vx + vy * vy + vz * vz);
		if (l < 1.0f || l > range) continue;
		float c = (vx * dx + vy * dy + vz * dz) / l;
		if (c > bc) { bc = c; best = i; }
	}
	return best;
}

void items_hung_pos(int i, float out[3]) { out[0] = placed[i].r.x; out[1] = placed[i].y; out[2] = placed[i].r.z; }
bool items_still_hung(int i) { return i >= 0 && i < n_placed && placed[i].hung && placed[i].state == RESTING; }
/* knocked loose from the crown: falls like a shaken item */
void items_knock(int i) { if (items_still_hung(i)) { placed[i].state = FALLING; placed[i].vy = 0.0f; } }
