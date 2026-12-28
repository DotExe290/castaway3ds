/* Game clock and survival stats, ported from the Wii status/time managers (main.dol).
 * Clock object = gamedata+0x9c00 (FUN_800c7b20 init, FUN_800c7d98/FUN_800c8e88 tick, FUN_800c8170 sky weights),
 * stats = gamedata+0x9c08 (FUN_800c147c init, FUN_8006ab9c per-second update, FUN_8006ae24 drain). */
#include "common.h"
#include <string.h>

#define DAY_MS          86400000u  /* r2-0x6ae0 */
#define MINUTES_PER_DAY 24         /* clock[2] = 0x18 (FUN_800c7b20): one game day lasts 24 real minutes */
#define LOGIC_FPS       30.0f      /* VI rate (60) x r2-0x6aac (0.5) */
#define DAY_CAP         10000      /* FUN_800c8e88 caps the day counter */
#define STAT_MAX        100.0f     /* r2-0x6b10 / r2-0x74e8 */
#define STAT_MIN        0.0f       /* r2-0x6b08 / r2-0x74f8 */
#define EMPTY_DRAIN     (-6.0f)    /* r2-0x74d0: extra Strength loss per game hour per empty Hydration/Fullness */
#define SECONDS_PER_HOUR 3600.0f   /* r2-0x74cc: rates are per game hour, applied each game second */
/* 3DS tuning (user): the Wii rates above are kept but run at 60%, so the gauges are less of a chore to keep up. */
#define DRAIN_SCALE     0.6f
/* shortcut: the story code that sets the clock when Area00 starts is not traced yet; 07:00 is the first hour of
 * full daytime in FUN_800c8170 (the new-game init leaves 00:00 and a stopped clock). Upgrade when found. */
#ifndef START_HOUR
#define START_HOUR      7
#endif

/* Per-character base rates per game hour, table 0x802c1b60 (Aidan row), order Hydration, Stamina, Fullness,
 * Strength (Strength gains EMPTY_DRAIN when stat 0 or 2 is empty, matching the tutorial text). */
static const float base_rate[4] = { -5.0f, -4.0f, -3.0f, 0.0f };
/* Activity factors 0x802c1c70 (13 motion states at player+0x374), rows 0 and 2 of them.
 * shortcut: the Wii motion ids are not traced; row 0 is used for standing and running, row 2 (the next heavier
 * activity) for the 3DS ZR sprint the user asked for. Upgrade once the player+0x374 states are mapped. */
static const float motion_rows[2][4] = { { 1.0f, 1.0f, 1.0f, 1.0f }, { 1.4f, 1.3f, 1.5f, 1.0f } };
static const float *motion_factor = motion_rows[0];
void survival_sprint(bool on) { motion_factor = motion_rows[on]; }
/* Weather factors 0x802c1e20, row = clock +0x7c >> 28; a new game leaves row 0. */
static const float weather_factor[4] = { 1.2f, 1.0f, 1.0f, 1.0f };

static struct { u32 frames; int day; bool running; } clk;
static float stat[STAT_COUNT];

void survival_start(void)
{
	clk.frames = (u32)(START_HOUR * 3600.0f * LOGIC_FPS * MINUTES_PER_DAY * 60.0f / 86400.0f);
	clk.day = 1;
	clk.running = true;
	for (int i = 0; i < STAT_COUNT; i++) stat[i] = STAT_MAX; /* FUN_800c147c */
}

/* Game milliseconds since 00:00 for a frame count, FUN_800c8e88 */
static u32 frames_to_ms(u32 frames)
{
	return (u32)(1000.0f * (frames / LOGIC_FPS) * ((float)DAY_MS / (60000.0f * MINUTES_PER_DAY)));
}

u32 survival_time_ms(void) { return frames_to_ms(clk.frames); }
int survival_day(void) { return clk.day; }
float survival_stat(int i) { return stat[i]; }

/* FUN_800c18cc: add to one stat, clamped to 0..100 */
void survival_add(int i, float v)
{
	float x = stat[i] + v;
	stat[i] = x > STAT_MAX ? STAT_MAX : x < STAT_MIN ? STAT_MIN : x;
}

/* One drain step = one game second, FUN_8006ae24 */
static void drain_second(void)
{
	for (int i = 0; i < STAT_COUNT; i++) {
		float rate = base_rate[i];
		if (i == STAT_STRENGTH) {
			if (stat[STAT_HYDRATION] == STAT_MIN) rate += EMPTY_DRAIN;
			if (stat[STAT_STAMINA] == STAT_MIN) rate += EMPTY_DRAIN; /* index 2, as in FUN_8006ae24 */
		}
		rate *= motion_factor[i];
		float v = stat[i] + rate * weather_factor[i] * DRAIN_SCALE / SECONDS_PER_HOUR;
		stat[i] = v > STAT_MAX ? STAT_MAX : v < STAT_MIN ? STAT_MIN : v;
	}
}

/* Per logic frame: FUN_800c7d98 advances the frame counter, FUN_8006ab9c runs one drain per elapsed game second
 * (FUN_800c9710 = whole seconds between the previous and current clock). */
void survival_tick(void)
{
	if (!clk.running) return;
	u32 before = survival_time_ms() / 1000;
	clk.frames++;
	u32 ms = survival_time_ms();
	if (ms >= DAY_MS) { /* day rollover */
		clk.frames = 0;
		ms = 0;
		if (clk.day < DAY_CAP) clk.day++;
	}
	u32 now = ms / 1000;
	u32 elapsed = now >= before ? now - before : now + DAY_MS / 1000 - before;
	for (u32 s = 0; s < elapsed; s++) drain_second();
}

/* Sky weights dawn/day/evening/night (sky table entries 0-3), FUN_800c8170 */
void survival_sky_weights(float w[4])
{
	u32 ms = survival_time_ms();
	int h = ms / 3600000, m = ms / 60000 % 60, s = ms / 1000 % 60;
	float hour_f = (s + m * 60) / 3600.0f;                       /* r2-0x6af4 */
	w[0] = w[1] = w[2] = w[3] = 0.0f;
	if (h < 5) w[3] = 1.0f;
	else if (h < 6) {
		float f = m >= 30 ? (s + (m - 30) * 60) / 1800.0f : 0.0f; /* r2-0x6aec */
		w[0] = f; w[3] = 1.0f - f;
	} else if (h < 7) { w[1] = hour_f; w[0] = 1.0f - hour_f; }
	else if (h < 17) w[1] = 1.0f;
	else if (h < 18) { w[2] = hour_f; w[1] = 1.0f - hour_f; }
	else if (h < 19) {
		float f = m < 30 ? (s + m * 60) / 1800.0f : 1.0f;
		w[3] = f; w[2] = 1.0f - f;
	} else w[3] = 1.0f;
}

/* Save data: the clock and the four stats as raw bytes (save.c). */
size_t survival_state(void *out)
{
	if (out) { memcpy(out, &clk, sizeof(clk)); memcpy((u8 *)out + sizeof(clk), stat, sizeof(stat)); }
	return sizeof(clk) + sizeof(stat);
}
void survival_restore(const void *in) { memcpy(&clk, in, sizeof(clk)); memcpy(stat, (const u8 *)in + sizeof(clk), sizeof(stat)); }

/* Sleep (day-end sequence FUN_8002baf0): Aidan sleeps 108000000 - now ms (to 06:00 of the next day), the clock is set
 * to that morning and the night runs through the stats update in sleep state (FUN_8006ab9c -> FUN_8006b098): per game
 * hour Hydration -3, Fullness -3, Stamina +5 (table 0x802c1e80, Aidan row; Strength is left alone by that loop),
 * x the sleep weather factors 0x802c1ea0 (row 0: 1, 1, 1, 1). Returns the game ms slept. */
#define SLEEP_UNTIL_MS 108000000u /* 24 h + 6 h */
static const float sleep_rate[3] = { -3.0f, -3.0f, 5.0f };
/* Time a minigame takes (FUN_8002b2d8, minutes from 0x802c3b3a): the clock goes on and the stats drain as they do awake. */
void survival_pass(u32 minutes)
{
	for (u32 ms = 0; clk.running && ms < minutes * 60000u;) {
		u32 before = survival_time_ms();
		survival_tick();
		u32 now = survival_time_ms();
		ms += now >= before ? now - before : now + DAY_MS - before;
	}
}

u32 survival_sleep(void)
{
	u32 now = survival_time_ms(), slept = SLEEP_UNTIL_MS - now;
	float hours = slept / 3600000.0f;
	for (int i = 0; i < 3; i++) {
		float rate = sleep_rate[i] * (sleep_rate[i] < 0.0f ? DRAIN_SCALE : 1.0f); /* the 3DS drain tuning on the drops */
		survival_add(i, rate * hours);
	}
	clk.frames = (u32)(6.0f * 3600.0f * LOGIC_FPS * MINUTES_PER_DAY * 60.0f / 86400.0f); /* 06:00 */
	if (clk.day < DAY_CAP) clk.day++;
	return slept;
}
