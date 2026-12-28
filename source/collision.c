/* Ground height from the stage collision model (Stage/AreaNN.bin entry 2, bound as a CzanModel by stage init
 * FUN_80036014 and handed to FUN_80066b94). shortcut: vertical raycast against its triangles in a uniform XZ grid;
 * the Wii collision query itself (FUN_80066b94 / FUN_80047e98) is not ported yet. */
#include "common.h"
#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define GRID 64

static Vertex *tri;
static int ntri;
static u32 *tri_attr; /* surface code per triangle (romfs:/stage/area00_col.atr, by CMSH batch) */
static float minx, minz, cellx, cellz;
static int *cell_start, *cell_list;

bool ground_load(const char *path)
{
	size_t size;
	u8 *d = read_file(path, &size);
	if (!d || memcmp(d, "CMSH", 4)) { free(d); return false; }
	free(tri); free(tri_attr); free(cell_start); free(cell_list); /* the area before this one */
	tri = NULL; tri_attr = NULL; cell_start = cell_list = NULL;
	u32 ntex, nbatch;
	memcpy(&ntex, d + 8, 4);
	memcpy(&nbatch, d + 12, 4);
	size_t voff = 16 + ntex * 32 + nbatch * sizeof(Batch);
	ntri = (size - voff) / sizeof(Vertex) / 3;
	tri = malloc(ntri * 3 * sizeof(Vertex));
	memcpy(tri, d + voff, ntri * 3 * sizeof(Vertex));
	/* surface codes: one per batch, batches cover consecutive triangles */
	tri_attr = calloc(ntri ? ntri : 1, sizeof(u32));
	size_t an;
	u8 *a = read_file(area_file("_col.atr"), &an);
	u32 na = 0;
	if (a && an >= 8 && !memcmp(a, "CATR", 4)) memcpy(&na, a + 4, 4);
	for (u32 b = 0; b < nbatch && b < na && 8 + (b + 1) * 4 <= an; b++) {
		Batch bt;
		memcpy(&bt, d + 16 + ntex * 32 + b * sizeof(Batch), sizeof(Batch));
		u32 attr;
		memcpy(&attr, a + 8 + b * 4, 4);
		for (u32 t = bt.first / 3; t < (bt.first + bt.count) / 3 && t < (u32)ntri; t++) tri_attr[t] = attr;
	}
	free(a);
	free(d);

	float maxx = -FLT_MAX, maxz = -FLT_MAX;
	minx = minz = FLT_MAX;
	for (int i = 0; i < ntri * 3; i++) {
		if (tri[i].pos[0] < minx) minx = tri[i].pos[0];
		if (tri[i].pos[0] > maxx) maxx = tri[i].pos[0];
		if (tri[i].pos[2] < minz) minz = tri[i].pos[2];
		if (tri[i].pos[2] > maxz) maxz = tri[i].pos[2];
	}
	cellx = (maxx - minx) / GRID + 1e-3f;
	cellz = (maxz - minz) / GRID + 1e-3f;
	int *count = calloc(GRID * GRID + 1, sizeof(int));
	for (int pass = 0; pass < 2; pass++) {
		for (int t = 0; t < ntri; t++) {
			float x0 = FLT_MAX, x1 = -FLT_MAX, z0 = FLT_MAX, z1 = -FLT_MAX;
			for (int k = 0; k < 3; k++) {
				const float *p = tri[t * 3 + k].pos;
				if (p[0] < x0) x0 = p[0];
				if (p[0] > x1) x1 = p[0];
				if (p[2] < z0) z0 = p[2];
				if (p[2] > z1) z1 = p[2];
			}
			for (int cz = (int)((z0 - minz) / cellz); cz <= (int)((z1 - minz) / cellz) && cz < GRID; cz++)
				for (int cx = (int)((x0 - minx) / cellx); cx <= (int)((x1 - minx) / cellx) && cx < GRID; cx++) {
					int c = cz * GRID + cx;
					if (pass == 0) count[c + 1]++;
					else cell_list[cell_start[c] + count[c]++] = t;
				}
		}
		if (pass == 0) {
			cell_start = calloc(GRID * GRID + 1, sizeof(int));
			for (int c = 0; c < GRID * GRID; c++) cell_start[c + 1] = cell_start[c] + count[c + 1];
			cell_list = malloc(cell_start[GRID * GRID] * sizeof(int));
			memset(count, 0, (GRID * GRID + 1) * sizeof(int));
		}
	}
	free(count);
	return true;
}

/* Highest surface at (x, z) at or below from_y; *out_attr (may be NULL) gets its surface code. */
static bool ground_query(float x, float z, float from_y, float *out_y, u32 *out_attr)
{
	if (!tri) return false;
	int cx = (int)((x - minx) / cellx), cz = (int)((z - minz) / cellz);
	if (cx < 0 || cz < 0 || cx >= GRID || cz >= GRID) return false;
	int c = cz * GRID + cx;
	bool hit = false;
	float best = -FLT_MAX;
	for (int i = cell_start[c]; i < cell_start[c + 1]; i++) {
		const float *a = tri[cell_list[i] * 3].pos, *b = tri[cell_list[i] * 3 + 1].pos, *p = tri[cell_list[i] * 3 + 2].pos;
		float d = (b[0] - a[0]) * (p[2] - a[2]) - (p[0] - a[0]) * (b[2] - a[2]);
		if (d == 0.0f) continue;
		float u = ((x - a[0]) * (p[2] - a[2]) - (p[0] - a[0]) * (z - a[2])) / d;
		float v = ((b[0] - a[0]) * (z - a[2]) - (x - a[0]) * (b[2] - a[2])) / d;
		if (u < 0 || v < 0 || u + v > 1) continue;
		float y = a[1] + u * (b[1] - a[1]) + v * (p[1] - a[1]);
		if (y <= from_y && y > best) { best = y; hit = true; if (out_attr) *out_attr = tri_attr[cell_list[i]]; }
	}
	if (hit) *out_y = best;
	return hit;
}

static float cliff_of_log = -1e9f; /* the cliff-top level beside where the log stood */
#define LOG_SUNK 8.0f /* the standing log sat up to ~6 units into the cliff top (bounds y 19..31, top ~25) */
bool ground_height(float x, float z, float from_y, float *out_y)
{
	float b[6];
	bool cut = log_cut(x, z, b);
	if (cut) { /* the rolled-away log's place: the cliff top beside it, never the baked log */
		static float cliff;
		static bool have;
		if (!have) {
			float y1 = -1e9f, y2 = -1e9f, cx = (b[0] + b[3]) / 2;
			ground_query(cx, b[2] - 3.0f, b[4] + 50.0f, &y1, NULL);
			ground_query(cx, b[5] + 3.0f, b[4] + 50.0f, &y2, NULL);
			float lc[3];
			log_center(lc); /* the side level with where the log stood (the other may be the rock face or the beach) */
			cliff = fabsf(y1 - lc[1]) < fabsf(y2 - lc[1]) ? y1 : y2;
			have = true;
			cliff_of_log = cliff;
		}
		if (from_y >= cliff - 1.0f) from_y = cliff + 1.0f; /* skip the baked log above the cliff top */
	}
	bool ok = ground_query(x, z, from_y, out_y, NULL);
	/* where it was sunk into the cliff top (solid just below): cliff level; where it hung over the edge: the real ground */
	if (cut && ok && *out_y < cliff_of_log && *out_y > cliff_of_log - LOG_SUNK) *out_y = cliff_of_log;
	float ly;
	if (log_ground(x, z, from_y, &ly) && (!ok || ly > *out_y)) { *out_y = ly; ok = true; } /* the fallen log's top */
	return ok;
}

u32 ground_attr(float x, float z, float from_y)
{
	float y;
	u32 a = 0;
	ground_query(x, z, from_y, &y, &a);
	return a;
}

/* Placed-object hulls (romfs:/stage/area00_objcol.bin, tools/convert.py stage_objects): the OBJCOL_ hulls of the
 * trees, palms and bushes as vertical cylinders {x, z, radius, y_min, y_max}. */
static float (*cyl)[5];
static int ncyl;

bool objcol_load(const char *path)
{
	size_t n;
	u8 *d = read_file(path, &n);
	if (!d || n < 8 || memcmp(d, "COLC", 4)) { free(d); return false; }
	u32 c;
	memcpy(&c, d + 4, 4);
	free(cyl); cyl = NULL; ncyl = 0;
	if (8 + (size_t)c * 20 > n || !(cyl = malloc(c * 20 + 1))) { free(d); return false; }
	memcpy(cyl, d + 8, c * 20);
	ncyl = c;
	free(d);
	return true;
}

/* Nearest hull to (x, z) within max_d: out = {centre x, z, y_min, y_max, radius}. */
bool objcol_nearest(float x, float z, float max_d, float out[5])
{
	int best = -1;
	float bd = max_d * max_d;
	for (int i = 0; i < ncyl; i++) {
		float dx = x - cyl[i][0], dz = z - cyl[i][1], d2 = dx * dx + dz * dz;
		if (d2 < bd) { bd = d2; best = i; }
	}
	if (best < 0) return false;
	out[0] = cyl[best][0]; out[1] = cyl[best][1]; out[2] = cyl[best][3]; out[3] = cyl[best][4]; out[4] = cyl[best][2];
	return true;
}

/* Push a body of radius r standing at (x, y, z) out of every hull it overlaps.
 * shortcut: radial push against cylinders; the Wii hull-triangle resolution is not traced. */
void objcol_push(float *x, float *z, float y, float r)
{
	for (int i = 0; i < ncyl; i++) {
		const float *c = cyl[i];
		if (y > c[4] || y + r * 4.0f < c[3]) continue; /* body below or above the hull */
		float dx = *x - c[0], dz = *z - c[1], d2 = dx * dx + dz * dz, m = c[2] + r;
		if (d2 >= m * m) continue;
		float d = sqrtf(d2);
		if (d < 1e-3f) { dx = 1.0f; dz = 0.0f; d = 1.0f; }
		*x = c[0] + dx / d * m;
		*z = c[1] + dz / d * m;
	}
	camp_push(x, z, y, r); /* the camp's pit and rock, while shown */
}
