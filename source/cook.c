/* Cooking rules (CysPauseMakeCookMethod / CysPauseMakeCook), from romfs:/item/cook.bin (tools/convert.py cook_data).
 * Methods m 0..5 = minigames Cook00 Cutting Board, 01 Grilling, 03 Pan-Frying, 04 Boiling, 05 Steaming,
 * 06 Deep-Frying (minigame ids 0x13, 0x14, 0x16-0x19); the item row byte +0x30 has bit m set when the
 * ingredient suits method m. */
#include "common.h"
#include <stdlib.h>
#include <string.h>

#define KINDS 414
#define GROUPS 9
#define FIRST_RECIPE 74
#define N_RECIPES 81
#define KIND_OIL   0x5b  /* 91 Oil: also takes Deep-Frying */
#define KIND_WATER 0x144 /* 324 Water Bottle: also takes Boiling / Steaming */

static u8 cat[KINDS], bits[KINDS];
static int list_n[6], *list[6], grp_n[GROUPS], *grp[GROUPS];
static int rec[N_RECIPES][6]; /* ingredient[5], dish kind */
static float factor[N_RECIPES]; /* 0x802b09a8 */

bool cook_load(void)
{
	size_t n, o = 4;
	u8 *d = read_file("romfs:/item/cook.bin", &n);
	if (!d || n < 4 + 2 * KINDS || memcmp(d, "CCOK", 4)) { free(d); return false; }
	memcpy(cat, d + o, KINDS); o += KINDS;
	memcpy(bits, d + o, KINDS); o += KINDS;
	for (int i = 0; i < 6 + GROUPS; i++) {
		u32 c;
		if (o + 4 > n) { free(d); return false; }
		memcpy(&c, d + o, 4); o += 4;
		if (o + c * 4 > n) { free(d); return false; }
		int *a = malloc(c * sizeof(int) + 1);
		memcpy(a, d + o, c * 4); o += c * 4;
		if (i < 6) { list_n[i] = c; list[i] = a; } else { grp_n[i - 6] = c; grp[i - 6] = a; }
	}
	if (o + sizeof(rec) > n) { free(d); return false; }
	memcpy(rec, d + o, sizeof(rec)); o += sizeof(rec);
	if (o + sizeof(factor) <= n) memcpy(factor, d + o, sizeof(factor));
	free(d);
#ifdef COOK_SELFTEST
	cook_selftest();
#endif
	return true;
}

int item_category(int kind) { return kind >= 0 && kind < KINDS ? cat[kind] : -1; }

/* Can bag item `kind` go on the Ingredients row (chosen[n] already there)? FUN_8017beb0, the cooking case: at most
 * four foods (categories 6 veg / fruit, 8 meat, 10 seafood) and one seasoning (7); then the ingredient must suit
 * the method, except one Oil for Deep-Frying and one Water Bottle for Boiling / Steaming. The row holds 5. */
bool cook_can_add(int m, int kind, const int *chosen, int n)
{
	if (n >= 5 || kind < 0 || kind >= KINDS) return false;
	int c = cat[kind], same = 0;
	bool food = c == 6 || c == 8 || c == 10;
	for (int i = 0; i < n; i++) {
		int ci = cat[chosen[i]];
		if (food ? (ci == 6 || ci == 8 || ci == 10) : (c == 7 && ci == 7)) same++;
	}
	if (food ? same > 3 : same > 0) return false;
	u8 b = 1 << m;
	if (bits[kind] & b) return true;
	int extra = b == 0x20 ? KIND_OIL : (b == 0x10 || b == 0x08) ? KIND_WATER : -1;
	if (kind != extra) return false;
	for (int i = 0; i < n; i++) if (chosen[i] == extra) return false;
	return true;
}

/* FUN_8017f408: the food class of every ingredient (1 veg + mushrooms, 2 fruit, 3 meat + egg, 4 seafood, 0 other);
 * classes that differ make 0. */
static int food_class(int k)
{
	if ((k >= 0x71 && k <= 0x78) || (k >= 0x7a && k <= 0x8b)) return 1;
	if (k >= 0x8c && k <= 0x99) return 2;
	if (k >= 0x9f && k <= 0xb4) return 3;
	if (k >= 0x119 && k <= 0x140) return 4;
	return 0;
}
static int mixed_class(const int *k, int n)
{
	int c = 0;
	for (int i = 0; i < n; i++) {
		int d = food_class(k[i]);
		if (i == 0 || c == 0) c = d;
		else if (d && c != d) return 0;
	}
	return c;
}

static bool in_ingredient(int want, int kind) /* a kind, or an ingredient group 1000-1008 */
{
	if (want < 1000) return want == kind;
	int g = want - 1000;
	for (int i = 0; g < GROUPS && i < grp_n[g]; i++) if (grp[g][i] == kind) return true;
	return false;
}

/* The dish for method m from the n chosen kinds. FUN_8017cbb8: the first recipe of the method's list whose
 * ingredient count equals n and whose every ingredient takes one chosen kind; else (FUN_8017e8a0) the method's
 * generic dish by food class: ??? / Veggie / ... records 125 + 5m + {0, 1, 3, 2, 4}[class]. */
int cook_dish(int m, const int *kinds, int n)
{
	for (int i = 0; i < list_n[m]; i++) {
		const int *r = rec[list[m][i] - FIRST_RECIPE];
		int need = 0;
		while (need < 5 && r[need] != -1) need++;
		if (need != n) continue;
		int left[5], hit = 0;
		memcpy(left, r, sizeof(left));
		for (int j = 0; j < n; j++)
			for (int s = 0; s < 5; s++)
				if (left[s] != -1 && in_ingredient(left[s], kinds[j])) { left[s] = -1; hit++; break; }
		if (hit == n) return r[5];
	}
	static const int off[5] = { 0, 1, 3, 2, 4 };
	return rec[125 + 5 * m + off[mixed_class(kinds, n)] - FIRST_RECIPE][5];
}

/* FUN_8018e4dc, eating the cooked dish: fullness / hydration = the ingredients' row fields 8 / 9 summed (in a byte),
 * then v + v x stars x factor[recipe] (truncated), shared by the eaters (Aidan alone here). */
void cook_dish_values(int dish, const int *kinds, int n, int stars, int *full, int *drink)
{
	int f = 0, h = 0;
	item_food_sum(kinds, n, &h, &f);
	f &= 255; h &= 255;
	float k = 0.0f;
	for (int r = 0; r < N_RECIPES; r++) if (rec[r][5] == dish) { k = factor[r]; break; }
	*full = (int)(f * stars * k + f);
	*drink = (int)(h * stars * k + h);
}

#ifdef COOK_SELFTEST
#include <assert.h>
void cook_selftest(void) /* the reference video: seaweed + red fruit + seaweed cut, two clams grilled */
{
	int salad[3] = { 139, 150, 139 }, clams[2] = { 284, 284 }, potato[3] = { 131, 128, 156 };
	assert(cook_dish(0, salad, 3) == 181);  /* ??? Salad */
	assert(cook_dish(1, clams, 2) == 200);  /* Seafood Roast */
	assert(cook_dish(0, potato, 3) == 186); /* Potato Salad: recipe 74 */
	assert(cook_can_add(0, 139, salad, 2) && !cook_can_add(0, 284, NULL, 0) && cook_can_add(1, 284, NULL, 0));
}
#endif
