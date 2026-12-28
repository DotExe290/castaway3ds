/* Castaway3DS vertical slice: title screen -> Area00 with the controllable player.
 * Gameplay constants come from main.dol; addresses are cited where used. */
#include "common.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef DEBUG_MEM
#include <malloc.h>
#endif

/* GPU (linear) memory: the default 32 MB ran out once the stage, trees, items, Hobo and a cutscene were all resident
 * (cutscene models and sea textures failed to load: black scenes, white water). The app region has ~96 MB and the
 * regular heap used little of its share, so the linear heap gets 72 MB (libctru reads this at startup; 64 MB ran out
 * again for the pause menu art once the window art, the log and more motions were resident). */
u32 __ctru_linear_heap_size = 80 * 1024 * 1024;

/* CmaChara movement, FUN_8004d3dc / ctor FUN_8004bf40 (60 Hz video mode => 30 fps logic step) */
#define PC_STEP          2.5f        /* r2-0x7ac4: units per logic frame */
#define PC_STEP_SCALE    1.0f        /* +0x1b18 = r2-0x7acc in 60 Hz mode (frame time r2-0x7ad0 = 1/30) */
#define PC_RADIUS        4.0f        /* shortcut: body radius for object hulls, sized to Aidan; Wii value not traced */
#define PC_TURN_BLEND    0.35f       /* Wii r2-0x7aa4 = 0.15; 3DS tuned tighter (user: movement felt loose) */
#define TWO_PI           6.2831855f  /* r2-0x795c */
/* CmaGameCamera init, FUN_8005202c */
#define CAM_FOVY_DEG     30.0f       /* r2-0x78a4 */
#define CAM_NEAR         2.0f        /* r2-0x78a0 */
#define CAM_FAR          11000.0f    /* r2-0x789c */
#define CAM_OFS_Y        25.0f       /* +0x390 = (r2-0x7890, r2-0x788c, r2-0x7888) */
#define CAM_OFS_Z        (-80.0f)
#define CAM_PITCH        (-0.13962634f) /* +0x39c.x = r2-0x7884 */
/* shortcut: 3DS C-stick tilt (user request; the Wii camera has no vertical control): orbit range by eye */
#define CAM_TILT_MIN     (-0.15f)
#define CAM_TILT_MAX     0.6f
#define CAM_RECENTRE_BLEND 0.2f /* shortcut: per-frame ease of the L recentre (~0.4 s), by eye; the Wii camera snaps */
#define CAM_YAW          3.1415927f  /* +0x39c.y = r2-0x7880 */
#define CAM_PROBES       32          /* camera boom collision stand-in (3DS) */
#define CAM_CLEAR        4.0f
#define CAM_PAD          10.0f       /* probe this far past the eye so the near plane stays out of walls */
#define CAM_MIN_BOOM     0.08f       /* keeps the look-at direction defined */
#define CAM_FADE_FROM    0.4f        /* below this boom fraction Aidan fades out so the close camera never sees inside him */
#define CAM_FADE_TO      0.15f       /* fully invisible at this boom fraction */
/* 3DS hardware calibration, not gameplay: circle pad / C-Stick noise floor */
#define PAD_DEADZONE     20
/* C-Stick camera (the Wii has no second stick): full deflection turns cam_sens x 0.6 degrees per frame
 * (3DS design choice; sensitivity 1-10 in Options) */
#define CSTICK_DEG_PER_STEP 0.6f

typedef enum { ST_TITLE, ST_SCENE, ST_GAME } State;

/* Story chapter 0 step 0, mode 0 (FUN_801922b0): 7100-7105 on the ship, then Area00 whose event 0 plays 0000. */
/* Scene 0001 (Aidan is hungry) plays once the start messages are read and Aidan has walked off from the start point,
 * then the tree-shaking tutorial. shortcut: the walk distance stands in for the Wii's area event trigger (event list
 * 0x802d4d18, not traced yet). */
static float spawn_x, spawn_z;
static bool scene1_done, scene2_done, scene4_done;
static bool slept, scene7_done; /* step 6 (has slept, FUN_8018cab4) and step 7 (the suitcase) */
static int raft_stage;          /* stages of the suitcase raft built, 0..2 */
static int item_day;            /* the last day items_new_day ran for */
/* The camp's fire (fire manager gamedata +0x9c0c, fire slot 0 = this area): fuel in game ms at +0x8dc, burnt by the
 * game time elapsed (FUN_800c9ca4), topped up in hours capped at 48 h (FUN_800ca758, 0xa4cb800); the fuel menu adds
 * Firewood 8 h, Twigs 4 h (FUN_8015525c). Hours left show as ms / 3600000, + 1 below 48 (FUN_800ca66c).
 * shortcut: the Kindling menu (choosing what to burn) is not ported: A at the fire burns Firewood, else Twigs. */
#define KIND_FIRE_STARTER      50 /* item rows 50 / 51: the hand drill (MG_Hiokosi) and bow drill (MG_HiokosiTool) */
#define KIND_FIRE_STARTER_PLUS 51
#define KIND_LIGHTER 341 /* item row 341 */
static int cook_k[5], cook_n, cooking_dish; /* the dish being cooked and its ingredients */
static bool camp_lit, cook_taught, campfire_taught; /* the camp tutorials, once each */
static u32 camp_fuel; /* ms */
#define FUEL_MAX       0xa4cb800u
#define KIND_TWIGS_FUEL 63
#define KIND_FIREWOOD   68
/* Kindling menu choices (pause.c SCR_FIRE). */
int camp_hours(void) /* FUN_800ca66c: ms / 3600000, + 1 below 48 */
{
	u32 h = camp_fuel / 3600000u;
	return camp_fuel && h < 48 ? h + 1 : h;
}
static void camp_fuel_add(int hours);
int camp_kindle(int kind)
{
	if (kind == KIND_FIREWOOD || kind == KIND_TWIGS_FUEL) {
		if (camp_fuel >= FUEL_MAX) return KINDLE_FULL;
		inv_take(kind);
		camp_fuel_add(kind == KIND_FIREWOOD ? 8 : 4);
		return KINDLE_FUEL;
	}
	if (camp_lit || !camp_fuel) return KINDLE_NO; /* lighting needs it out and fuelled */
	if (kind == KIND_LIGHTER) { camp_lit = true; return KINDLE_LIT; }
	if (kind == KIND_FIRE_STARTER) return KINDLE_DRILL;
	if (kind == KIND_FIRE_STARTER_PLUS) return KINDLE_BOW;
	return KINDLE_NO;
}
static void camp_fuel_add(int hours)
{
	u32 add = (u32)hours * 3600000u;
	camp_fuel = camp_fuel + add > FUEL_MAX ? FUEL_MAX : camp_fuel + add;
}
/* Story trigger volumes (romfs:/stage/area00_evbox.bin, the layout's EVBOX_<id>): FUN_8018dba4(id) is true while Aidan
 * stands in one (collision hits of attribute 4 copied each frame by FUN_8004a580 / FUN_80042e70). */
typedef struct { u32 id; float lo[3], hi[3]; } EvBox;
static EvBox *evbox;
static u32 n_evbox;
static int area_ix; /* index in 0x802afa50 */
int area_now(void) { return area_ix; }
const char *area_file(const char *suffix)
{
	static char buf[2][64];
	static int k;
	k ^= 1;
	snprintf(buf[k], sizeof(buf[k]), "romfs:/stage/area%02d%s", area_ix, suffix);
	return buf[k];
}
static bool in_evbox(u32 id, float x, float y, float z)
{
	for (u32 i = 0; i < n_evbox; i++) {
		const EvBox *b = &evbox[i];
		if (b->id == id && x >= b->lo[0] && x <= b->hi[0] && y >= b->lo[1] && y <= b->hi[1] && z >= b->lo[2] && z <= b->hi[2]) return true;
	}
	return false;
}
#define FIRE_REACH 8.0f /* PC_RADIUS + an arm's length past the pit's hull */
static bool near_fire_at(float x, float y, float z) { return in_evbox(1, x, y, z) || camp_near_fire(x, z, FIRE_REACH); }
static bool near_kitchen_at(float x, float y, float z) { return in_evbox(2, x, y, z) || camp_near_rock(x, z, FIRE_REACH); }
static void evbox_load(void)
{
	size_t n;
	free(evbox); evbox = NULL; n_evbox = 0;
	u8 *d = read_file(area_file("_evbox.bin"), &n);
	if (!d || n < 8 || memcmp(d, "CEVB", 4)) { free(d); return; }
	memcpy(&n_evbox, d + 4, 4);
	if (8 + (size_t)n_evbox * sizeof(EvBox) > n || !(evbox = malloc(n_evbox * sizeof(EvBox)))) { n_evbox = 0; free(d); return; }
	memcpy(evbox, d + 8, n_evbox * sizeof(EvBox));
	free(d);
}
static int scene_ingame, want_scene; /* in-game scene playing / to play: 1 = 0001, 2 = 0002 */
static const char *const opening[] = { "7100", "7101", "7102", "7103", "7104", "7105", "0000" };
#define OPENING_COUNT (int)(sizeof(opening) / sizeof(opening[0]))

static C3D_RenderTarget *top, *bottom;
static Mesh stage, stage_objs, shadow; /* stage_objs: OBJSET trees, bushes, palms and their ground shadows (convert.py stage_objects) */
static Skel *player;
static Anim *anim_stand, *anim_run, *anim_pick[3], *anim_push[3];
/* Log push (FUN_80043348 sub-states 0x60-0x64): start (motion 0x49), one push per gesture (0x4a), after the 5th
 * (counter +0x3d4 = 5) the final shove (0x4b), Aidan clips 28 / 29 / 30; then scene 0005 shows the log rolling down. 3DS: one A press = one
 * push gesture (user). shortcut: the reach to start a push is a 3DS stand-in (the Wii trigger is not traced). */
#define PUSHES_NEEDED 5
#define PUSH_SPEED        2.5f /* shortcut: user found the full-length push (clip 29, 3.3 s) far too slow; by eye */
#define PUSH_SPEED_IN_OUT 1.5f /* clips 28 / 30 */
#define PUSH_REACH    24.0f
enum { PU_OFF, PU_START, PU_WAIT, PU_PUSH, PU_END, PU_FALL };
#define LOG_PUSHED_FRAME 105.0f /* roll motion (stage entry 68): slides forward until here, then rolls off and falls */
#define LOG_REST_FRAME   198.0f
static struct { int phase, n; float t; bool taught; } pu;
#define SCENE5_AWAY 60.0f /* shortcut: distance from where the log stood, by eye (Wii event trigger not traced) */
static bool scene5_pending;
/* Fade to black into and out of in-game scenes: xf_to > 0 = scene to start once black, -1 = back to play once black.
 * shortcut: the fade length is read off the reference video (the event code's fade is not traced). */
#define XFADE_SECONDS 0.5f
#define XF_SLEEP 100 /* xf_to: fade out, sleep till morning, fade in */
#define XF_LAND  102 /* xf_to / scene_ingame: across the sea, scene 0400 on the Rocky Shoreline (chapter step 200, FUN_80190ca8) */
#define XF_LAND2 103 /* scene_ingame: 0401 */
#define XF_EAT   101 /* xf_to / scene_ingame: the eat scene after cooking (eat_scene) */
static char eat_scene[8];
static float xfade;
static int xf_to;
static bool dig_taught; /* digging tutorial shown */ /* pushed: scene 0005 plays once Aidan is down on the beach */

/* Picking something up: Aidan's crouch set from Character/chr_mot_12.bin, motions 9 / 10 / 11 (down, hold, up),
 * which the movement dispatcher FUN_8004e66c plays for player states 38-40 (calls to FUN_8003df58), played faster.
 * Clip 6 is the ledge drop-down, clip 8 is sitting down. */
#define PICK_SPEED 2.0f /* user: much faster than the motion's own pace */
#define PICK_CUT   0.6f /* end the stand-up this far in, once he is upright (user: snappier) */
static float pick_t = -1.0f; /* time into the pick-up, < 0 when not picking up */
static Sound *snd_walk[11], *amb_beach, *amb_waves, *snd_fp_on, *snd_fp_off;
static Sound *snd_item[5], *snd_item_fall, *snd_txt, *snd_climb[4]; /* by climb_press(): -, PC_ACT_CLIMB01, 02, JUMPDOWN */ /* by ITEM_EV_: -, SYS_ITEMGET, -, PC_ACT_TREE, G_ITEM_HIT_GROUND */
#define CH_ITEM 18
#define CH_ITEM_FALL 17
#define CH_FP 19 /* first-person toggle sounds UI_CAMERA_FPSON / UI_CAMERA_FPSOFF from the sound archive */
/* Area01 (first beach) ambience from the sound archive, looping under gameplay.
 * shortcut: the stage sound manager that picks area/time-of-day ambience is not traced; day clips are used. */
enum { CH_AMB_BEACH = 21, CH_AMB_WAVES = 20 };
#define SHADOW_R    3.5f  /* shortcut: sized to Aidan's stance (feet ~3 units from his centre), by eye */
#define SHADOW_ALPHA 0.55f /* shortcut: lighter than the texture's full black, by eye (user: too dark) */
#define SHADOW_LIFT 0.3f
#define HOBO_SHADOW (0.45f * 1.3f) /* shortcut: monkey shadow relative to Aidan's, by eye; x HOBO_DRAW_SCALE */
#define AMB_GAME_VOL 0.25f /* user request: beach ambience at a quarter of full volume */
#define AMB_SCENE_VOL (AMB_GAME_VOL * 0.6f) /* user request: quieter (60%) ambience under beach cutscenes */


static struct { float x, y, z, yaw, anim_t; bool moving; Expr expr; } pc;
#define STEP_VOLUME 0.25f
#define STEP_UP     5.0f  /* largest ground rise per movement step (higher = a ledge to climb with A) */
/* shortcut: 3DS ZR sprint (user request, no Wii equivalent): step and run cycle sped up by this, by eye */
#define SPRINT_SCALE 1.4f
#define RUN_BLEND_FRAMES 10 /* shortcut: stand/run crossfade length, by eye (3DS polish the user asked for) */
#define CAM_FOLLOW  0.35f /* shortcut: per-frame ease of the camera onto Aidan's body, by eye (smooths the climb clips) */
#define CAM_LOCK_BLEND 0.12f /* shortcut: per-frame swing behind Aidan while climbing, by eye (3DS-only aid) */
#define STEP_DOWN   6.0f  /* largest drop walked off (deeper = climb down with A) */
#define STEP_DELAY  0.15f /* s of running before the first step sound */
#define TYPE_SPEED  1.0f
#define TXT_VOLUME  0.25f
#define TXT_EVERY   3 /* frames between text ticks */
#define CH_TXT      0
static float cam_yaw = CAM_YAW;
/* First-person view on ZL (3DS toggle; the Wii holds a button, tutorial text "Press and hold ... to switch to
 * Aidan's point of view. You can then use ... to look around"): Aidan stands still, the sticks look around, the eye
 * sits at his head bone (Bip01 Head). shortcut: the Wii first-person camera code is not traced; look rate and pitch
 * limit are 3DS choices. */
#define FP_LOOK_DEG   2.0f
#define FP_PITCH_MAX  1.0f   /* radians */
static bool fp, zl_held, zr_held;
static float cam_tilt; /* C-stick vertical orbit over Aidan, radians (0 = the Wii camera) */
static bool cam_recentre; /* L: easing back behind Aidan */
static float recentre_yaw; /* camera yaw the L recentre is heading for */
static float fp_yaw, fp_pitch, fp_blend;
static bool paused; /* pause menu (pause.c) open on the top screen */
/* Tree-shaking minigame (3DS, touch screen; the Wii swings both controllers): each stylus swipe that turns back after
 * SWIPE_PX shakes the tree once; SHAKES_NEEDED shakes drop the item. shortcut: counts by feel, not from the Wii. */
#define SWIPE_PX      40
#define SHAKES_NEEDED 6
static struct { bool on, taught; int shakes, dir, anchor, kind; float sway; } sh;
#define KIND_TWIGS 63 /* item name "Twigs" (TextLink section 5): hung on broadleaf trees, not palms */
static const char *dbg_phase = "start"; /* DEBUG_GUARD: what ran last, shown when the label text gets overwritten */
static int menu_pressed = -1; /* touch shortcut button held: 0 Items, 1 Make, 2 Save, 3 Menu */
static int dbg_hobo_clip __attribute__((unused)); /* DEBUG_HOBO_CLIPS */
static int fp_aim = -1; /* hung coconut the first-person view points at */
#define AIM_COS   0.985f  /* shortcut: ~10 degree pointing cone and 260-unit reach, 3DS stand-ins for the Wii */
#define AIM_RANGE 260.0f  /* pointer hit test (not traced) */
#define AIM_KEEP_COS 0.94f /* shortcut: ~20 degrees, how far the hand follows a tree before letting go (3DS, by eye) */
static bool pc_alpha_dbg_hide;
/* Gameplay start (as in the original after the beach scene): fade in from black over the first tutorials, then
 * "You got a bag!" / "You got Key Item: Lighter!", each closed with A; the island waits until they are read.
 * shortcut: fade length by eye; the Wii fade and message window timing are not traced. */
#define START_FADE_SECONDS 1.0f
static float start_fade;
/* fp_blend 0 = third person, 1 = first person */
#define FP_ZOOM_SECONDS 0.5f /* camera glide into/out of Aidan's head (3DS presentation) */

static bool minigame(void) { return dig_active() || fire_active() || cook00_active() || cook01_active() || carp_active() || cross_active(); }
static float wrap_angle(float a)
{
	while (a > TWO_PI / 2) a -= TWO_PI;
	while (a < -TWO_PI / 2) a += TWO_PI;
	return a;
}

/* Area change (FUN_8003a9a8: the old stage is freed, then the new one loaded). Call on a black screen. */
static bool stage_load(void)
{
	return render_texanim_load(area_file(".tanm")) && mesh_load_static(&stage, area_file(".cmsh"), area_file(""))
	       && mesh_load_static(&stage_objs, area_file("_obj.cmsh"), area_file("_obj"))
	       && ground_load(area_file("_col.cmsh")) && objcol_load(area_file("_objcol.bin")) && sea_load();
}
static void area_load(int n)
{
	if (n == area_ix) return;
	area_ix = n;
	gspWaitForVBlank(); gspWaitForVBlank(); /* the GPU is done with the last frame before its buffers go */
	mesh_free(&stage); mesh_free(&stage_objs);
	if (!stage_load()) dbg_phase = "area load failed";
	climb_boxes_load();
	evbox_load();
	bush_load();
	items_area(n);
	hud_area();
	lucy_area(n);
}

/* Aidan at the area's start marker (layout CHR_00 on his island, CHR_01 on the Rocky Shoreline), the camera behind him */
static void spawn_here(void)
{
	struct { char magic[4]; float x, y, z, yaw; } sp = {{0}};
	size_t n;
	void *d = read_file(area_file("_spawn.bin"), &n);
	if (d && n == sizeof(sp)) memcpy(&sp, d, sizeof(sp));
	free(d);
	pc.x = sp.x; pc.y = sp.y; pc.z = sp.z; pc.yaw = sp.yaw;
	ground_height(pc.x, pc.z, pc.y + 50.0f, &pc.y);
	cam_yaw = pc.yaw + TWO_PI / 2;
}

/* The ways out of an area (STGBOX, evbox ids 1000 + area file): only the story's next one is open (0x802db7f8: Eastern
 * Beach); at the others he says TextLink 1 #300, at most every 0x78 ticks (FUN_80069eb0). */
static void exits_update(void)
{
	static int wait;
	if (wait > 0) { wait--; return; }
	if (!area_ix) return;
	if (in_evbox(1001, pc.x, pc.y, pc.z)) { ui_say_text("Eastern Beach isn't in the port yet."); wait = 150; }
	else if (in_evbox(1012, pc.x, pc.y, pc.z) || in_evbox(1032, pc.x, pc.y, pc.z)) { ui_say(MSG_FOLLOW); wait = 60; }
}

static void game_start(void)
{
	area_load(0);
	rain_set(false);
	/* Start at the stage layout's CHR_00 marker (Stage/Area00.bin entry 2, read by FUN_80066b94).
	 * shortcut: CHR_00 = player is inferred from index/placement; the opening scene will set the exact start. */
	spawn_here();
	spawn_x = pc.x; spawn_z = pc.z; scene1_done = scene2_done = scene4_done = camp_lit = cook_taught = campfire_taught = false; camp_fuel = 0; want_scene = 0;
	slept = scene7_done = false; raft_stage = 0;
	log_set_down(false); pu.phase = PU_OFF; pu.taught = false; dig_reset(); dig_taught = false;
	pc.anim_t = 0.0f;
	expr_reset(&pc.expr);
	fp = false;
	fp_blend = 0.0f;
	paused = false;
	start_fade = 1.0f;
	ui_start_reset(0);
	items_reset();
	hobo_start(pc.x, pc.y, pc.z, pc.yaw);
	survival_start();
	item_day = survival_day();
	sound_play(amb_beach, CH_AMB_BEACH, true, AMB_GAME_VOL);
	sound_play(amb_waves, CH_AMB_WAVES, true, AMB_GAME_VOL);
}

/* Player step: FUN_8004d3dc moves toward a target point at PC_STEP * scale per frame and blends facing.
 * On 3DS the circle pad supplies the direction relative to the camera instead of the Wii pointer target. */
static bool near_log(void)
{
	float c[3];
	log_center(c);
	float dx = c[0] - pc.x, dz = c[2] - pc.z;
	return !area_ix && !log_is_down() && fabsf(pc.y - c[1]) < 10.0f && dx * dx + dz * dz < PUSH_REACH * PUSH_REACH;
}

static void game_update(u32 down, u32 held)
{
#ifdef AUTOSTART_SAVE /* debug: save 2 s in */
	{ static int f; if (++f == 60) ui_say_text(game_save(1) ? "Game saved." : "Couldn't save to the SD card."); }
#endif
#ifdef AUTOSTART_CLIMB_AUTO /* debug: press A every 1.5 s */
	{ static int f; if (++f % 45 == 0) down |= KEY_A; }
#endif
	if (start_fade > 0.0f) start_fade -= 1.0f / (30.0f * START_FADE_SECONDS);
	bool reading = ui_start_reading();
	if (reading) { /* got-item / tutorial lines: A goes to the next one; Aidan stands still meanwhile */
		ui_start_update(down & KEY_A);
		down = held = 0;
	}
	circlePosition cp;
	bool cp_lock = false;
	hidCircleRead(&cp);
	if (reading) cp.dx = cp.dy = 0;
#ifdef AUTOSTART_LOG_AUTO /* debug: push the log (A), then walk to the edge where it stood and press A to drop */
	{
		static int f, walk;
		f++;
		if (reading) { if (f % 20 == 0) down |= KEY_A; }
		else if (!log_is_down()) { if (pu.phase == PU_OFF || pu.phase == PU_WAIT) { if (f % 10 == 0) down |= KEY_A; } }
		else if (walk < 40) { walk++; cp.dx = 0; cp.dy = 150; }
		else if (f % 30 == 0) down |= KEY_A;
	}
#endif
	float dx = 0, dz = 0;
	int cam_lock = climb_cam_lock(); /* climbing a wall / high ledge: camera swings round, no first person */
	if (pu.phase) cam_lock = 1; /* pushing the log: camera behind Aidan (reference video 24:21) */
	if (cam_lock) fp = false;
	bool want_fp = (held & KEY_ZL) && !cam_lock; /* hold ZL for Aidan's view, as the Wii's "press and hold Z" */
	if (want_fp != fp) {
		fp = want_fp;
		if (fp) { fp_yaw = pc.yaw; fp_pitch = 0.0f; }
		sound_play(fp ? snd_fp_on : snd_fp_off, CH_FP, false, 1.0f);
	}
	if (fp) { /* look around: circle pad or C-Stick */
		circlePosition cs;
		hidCstickRead(&cs);
		int lx = abs(cs.dx) > abs(cp.dx) ? cs.dx : cp.dx, ly = abs(cs.dy) > abs(cp.dy) ? cs.dy : cp.dy;
		float step = FP_LOOK_DEG * (TWO_PI / 360.0f) * settings.cam_sens / 5.0f;
		if (abs(lx) > PAD_DEADZONE) fp_yaw -= (settings.invert_x ? -lx : lx) / 146.0f * step;
		if (abs(ly) > PAD_DEADZONE) fp_pitch += ly / 146.0f * step;
		fp_pitch = fp_pitch > FP_PITCH_MAX ? FP_PITCH_MAX : fp_pitch < -FP_PITCH_MAX ? -FP_PITCH_MAX : fp_pitch;
		cp.dx = cp.dy = 0; /* no walking while looking */
	}
	zl_held = held & KEY_ZL;
	zr_held = held & KEY_ZR;
	int ev;
	/* A: climbing first (on the wall, or at a scalable wall / ledge with nothing to pick up), else items */
	if (cross_active()) { /* touch-screen paddling: the island waits */
		if (cross_update(held) == CROSS_EV_DONE) xf_to = XF_LAND; /* failed: he is still at the raft (FUN_80190ca8 waits) */
		return;
	}
	if (carp_active()) { /* touch-screen building: the island waits */
		int ev = carp_update(held);
		if (ev != CARP_EV_NONE) { /* FUN_8002b2d8 */
			raft_use_materials(raft_stage);
			survival_pass(40);
			if (ev == CARP_EV_DONE) raft_stage++; /* FUN_80035634 */
			ui_say(ev == CARP_EV_FAIL ? MSG_NO_GOOD : raft_stage == 2 ? MSG_RAFT_DONE : MSG_ALMOST);
		}
		return;
	}
	if (cook01_active()) { cook01_update(down, held); return; } /* touch-screen Grilling: ends in cook00's result plate */
	if (cook00_active()) { /* touch-screen Cutting Board / the result plate: the island waits */
		if (cook00_update(down, held) == COOK_EV_DONE) {
			/* the ingredients are used (FUN_800a8650: a Water Bottle leaves its Glass Bottle) and the dish is eaten
			 * (FUN_8018e4dc): values by stars and recipe, then the area's eat scene "<area><n>C", n = 5 .. 1 for
			 * 1 .. 5 stars (r2-0x4bbc; +10 with Lucy, not here yet). Area 0: 0005c .. 0001c.
			 * shortcut: the Wii can also keep the dish (FUN_800cab48, piVar5[0x36]); what picks that is not traced */
			int st = cook00_stars(), drink, full;
			if (st < 1) st = 1; else if (st > 5) st = 5;
			cook_dish_values(cooking_dish, cook_k, cook_n, st, &full, &drink);
			for (int i = 0; i < cook_n; i++) { inv_take(cook_k[i]); if (cook_k[i] == 0x144) inv_add(0x143); }
			survival_add(STAT_HYDRATION, drink);
			survival_add(STAT_FULLNESS, full);
			static const u8 eat_n[5] = { 5, 4, 3, 2, 1 };
			snprintf(eat_scene, sizeof(eat_scene), "00%02dc", eat_n[st - 1]);
			xf_to = XF_EAT;
			dbg_phase = eat_scene;
		}
		return;
	}
	if (fire_active()) { /* touch-screen fire starting: the island waits, Aidan kneels at the fire */
		skel_pose(player, anim_pick[1], 0.0f, true);
		if (fire_update(down, held) == FIRE_EV_LIT) camp_lit = true;
		if (!fire_active()) pick_t = anim_length(anim_pick[1]);
		return;
	}
	if (dig_active()) { /* touch-screen dig: the island waits, Aidan kneels (crouch clips 9 / 10: down, then hold) */
		static float kneel;
		kneel += 1.0f / 30.0f;
		float dlen = anim_length(anim_pick[0]);
		if (kneel < dlen) skel_pose(player, anim_pick[0], kneel, false);
		else skel_pose(player, anim_pick[1], kneel - dlen, true);
		int ev = dig_update(down, held);
		if (!dig_active()) { survival_pass(20); kneel = 0.0f; /* 20 minutes, 0x802c3b3a */ pick_t = dlen + anim_length(anim_pick[1]); } /* done: stand up (clip 11) */
		if (ev == DIG_EV_TAKEN || ev == DIG_EV_DONE_TAKEN) sound_play(snd_item[ITEM_EV_PICK], CH_ITEM, false, 1.0f);
		if (ev == DIG_EV_FULL) ui_say(MSG_BAG_FULL);
		return;
	}
	bool a_press = (down & KEY_A) && !fp;
#ifdef AUTOSTART_CAMP /* debug: A every 1.5 s (Kindling, then light); once lit, to the bed and sleep */
	{ static int k; static bool at_bed;
	  if (++k % 45 == 0) a_press = true;
	  if (camp_lit && !at_bed) { at_bed = true; pc.x = 1384.5f; pc.z = -226.6f; ground_height(pc.x, pc.z, 40.0f, &pc.y); k = 0; } }
#endif
#ifdef AUTOSTART_DIG_AUTO
	{ static int f; if (++f == 30 || (f > 30 && f % 30 == 0 && !dig_active())) a_press = true; } /* A at the spot / through the tutorial */
#endif
	if (pu.phase == PU_OFF && a_press && log_is_down() && in_evbox(0, pc.x, pc.y, pc.z)) { /* the bed */
		if (camp_lit) xf_to = XF_SLEEP; /* "The campfire must be lit to sleep." (TextLink 0 #15) */
		else ui_say(MSG_TOO_COLD);
		return;
	}
	if (pu.phase == PU_OFF && a_press && log_is_down() && near_fire_at(pc.x, pc.y, pc.z)) {
		/* "If you press A at a campfire that has gone out, and if you have a fire starter, you can light the fire."
		 * (TextLink 0 #53): the Lighter is a Key Item, always carried after the start ("You got Key Item: Lighter!").
		 * Otherwise the campfire menu (fuel, or another fire starter). */
		if (!camp_lit && camp_fuel) { camp_lit = true; sound_play(snd_item[ITEM_EV_PICK], CH_ITEM, false, 1.0f); }
		else { paused = pause_open_fire(); dbg_phase = "kindling menu"; }
		return;
	}
	if (pu.phase == PU_OFF && a_press && scene7_done && raft_stage < 2 && camp_near_raft(pc.x, pc.z, FIRE_REACH)) { /* the suitcase: what the raft needs */
		paused = pause_open_raft(raft_stage); dbg_phase = "raft materials";
		return;
	}
	if (pu.phase == PU_OFF && a_press && raft_stage == 2 && camp_near_raft(pc.x, pc.z, FIRE_REACH)) {
		u32 h = survival_time_ms() / 3600000u % 24; /* FUN_8018cab4: by night 0008 "too dangerous", by day 0009 "We're off!" */
		want_scene = h < 6 || h > 17 ? 8 : 9;
		return;
	}
	if (pu.phase == PU_OFF && a_press && log_is_down() && near_kitchen_at(pc.x, pc.y, pc.z)) { /* the kitchen rock (EVBOX_002) */
		paused = pause_open_cook(); dbg_phase = "cooking menu";
		return;
	}
	if (pu.phase == PU_OFF && a_press && dig_near(pc.x, pc.z) >= 0 && dig_start(dig_near(pc.x, pc.z))) { /* dig spot */
		dbg_phase = "dig";
		if (!dig_taught) { dig_taught = true; ui_start_dig(); }
		ui_sound(0);
		a_press = false;
	}
	if (pu.phase == PU_OFF && a_press && near_log()) { /* start pushing: face the log */
		float c[3];
		log_center(c);
		pc.yaw = atan2f(c[0] - pc.x, c[2] - pc.z);
		pu.phase = PU_START; pu.t = 0.0f; pu.n = 0;
		if (!pu.taught) { pu.taught = true; ui_start_push(); }
		a_press = false;
	} else if (pu.phase == PU_WAIT && (down & KEY_A)) { pu.phase = PU_PUSH; pu.t = 0.0f; a_press = false; }
	else if (pu.phase) a_press = false;
	/* first person: the view centre points like the Wii pointer; A on a coconut palm sends Hobo up it */
	int was_aim = fp_aim;
	fp_aim = -1;
	if (fp) {
		float cp_ = cosf(fp_pitch), ex = pc.x, ey = pc.y + CAM_OFS_Y, ez = pc.z;
		float dx = sinf(fp_yaw) * cp_, dy = sinf(fp_pitch), dz = cosf(fp_yaw) * cp_;
		fp_aim = items_aim(ex, ey, ez, dx, dy, dz, AIM_COS, AIM_RANGE);
		if (fp_aim < 0 && items_still_hung(was_aim)) { /* the hand stays on the tree a little past the cone (user) */
			float p[3];
			items_hung_pos(was_aim, p);
			float vx = p[0] - ex, vy = p[1] - ey, vz = p[2] - ez, l = sqrtf(vx * vx + vy * vy + vz * vz);
			if (l <= AIM_RANGE && (vx * dx + vy * dy + vz * dz) > AIM_KEEP_COS * l) fp_aim = was_aim;
		}
		if ((down & KEY_A) && fp_aim >= 0 && !hobo_busy() && hobo_fetch(fp_aim)) { ui_sound(0); dbg_phase = "hobo fetch"; }
	}
	if (sh.on) { /* minigame running: the stylus does the work, Aidan stands still */
		if (down & KEY_B) sh.on = false;
		if (held & KEY_TOUCH) {
			touchPosition tp;
			hidTouchRead(&tp);
			if (down & KEY_TOUCH) sh.anchor = tp.px;
			int d = tp.px - sh.anchor;
			sh.sway = d / 60.0f < -1 ? -1 : d / 60.0f > 1 ? 1 : d / 60.0f;
			if ((d > SWIPE_PX && sh.dir <= 0) || (d < -SWIPE_PX && sh.dir >= 0)) { /* turned back after a full swipe */
				sh.dir = d > 0 ? 1 : -1;
				sh.anchor = tp.px;
				sh.shakes++;
				sound_play(snd_item[ITEM_EV_SHAKE], CH_ITEM, false, 1.0f);
			}
		} else sh.sway *= 0.8f;
		a_press = false;
		down &= ~(KEY_A | KEY_B);
		cp_lock = true;
		if (sh.shakes >= SHAKES_NEEDED) { sh.on = false; sh.taught = true; a_press = true; } /* drop it (items.c) */
	} else if (a_press && items_action(pc.x, pc.y, pc.z) == ITEM_ACT_SHAKE && !climb_active()) {
		dbg_phase = "tree shake"; sh.on = true; sh.shakes = 0; sh.dir = 0; sh.sway = 0; sh.kind = items_shake_kind(pc.x, pc.y, pc.z);
		a_press = false;
	}
	if (a_press && (climb_active() || (climb_action(pc.x, pc.y, pc.z, pc.yaw) != CLIMB_NONE && items_action(pc.x, pc.y, pc.z) == ITEM_ACT_NONE))) {
		int cs = climb_press(pc.x, pc.y, pc.z, pc.yaw);
		if (cs) sound_play(snd_climb[cs], CH_ITEM, false, STEP_VOLUME * 2);
		a_press = false;
	}
	items_update(pc.x, pc.y, pc.z, a_press, &ev);
	if (ev == ITEM_EV_FULL) ui_say(MSG_BAG_FULL);
	if (ev == ITEM_EV_SHAKE) sound_play(snd_item_fall, CH_ITEM_FALL, false, 1.0f); /* G_ITEM_FALL_GROUND as it drops */
	if (snd_item[ev]) sound_play(snd_item[ev], CH_ITEM, false, 1.0f);
	if (ev == ITEM_EV_PICK) pick_t = 0.0f;
	if (ev == ITEM_EV_PICK && scene1_done && !scene2_done) { scene2_done = true; want_scene = 2; } /* first coconut: scene 0002 */
#ifdef DEBUG_HOBO_CLIPS
	ui_start_reset(ui_start_count()); /* no tutorials over the view */
	scene1_done = scene2_done = true; want_scene = 0; /* no scenes, no input: a still close-up viewer */
	down = held = 0;
	{ extern int hobo_debug_clips(float, float, float, float); dbg_hobo_clip = hobo_debug_clips(pc.x, pc.y, pc.z, cam_yaw); }
#else
	if (hobo_update(pc.x, pc.z)) sound_play(snd_item_fall, CH_ITEM_FALL, false, 1.0f); /* coconut knocked loose */
#endif
	fp_blend += (fp ? 1.0f : -1.0f) / (30.0f * FP_ZOOM_SECONDS);
	fp_blend = fp_blend < 0.0f ? 0.0f : fp_blend > 1.0f ? 1.0f : fp_blend;
#ifdef AUTOSTART_PICK /* debug: repeat the pick-up motion */
	if (pick_t < 0.0f) pick_t = 0.0f;
#endif
	if (pick_t >= 0.0f || cp_lock || pu.phase) cp.dx = cp.dy = 0; /* stays put while crouching / shaking a tree / pushing */
	pc.moving = (cp.dx * cp.dx + cp.dy * cp.dy) > PAD_DEADZONE * PAD_DEADZONE;
	if (pc.moving) {
		float len = sqrtf((float)(cp.dx * cp.dx + cp.dy * cp.dy));
		float sx = cp.dx / len, sy = cp.dy / len;
		/* camera forward (from eye to player, horizontal) and right */
		float fx = -sinf(cam_yaw), fz = -cosf(cam_yaw);
		float rx = -fz, rz = fx;
		dx = fx * sy + rx * sx;
		dz = fz * sy + rz * sx;
		float step = PC_STEP * PC_STEP_SCALE * (zr_held ? SPRINT_SCALE : 1.0f);
		float nx = pc.x + dx * step, nz = pc.z + dz * step, ny;
		objcol_push(&nx, &nz, pc.y, PC_RADIUS);
		/* no walking up or off cliffs: those are climbed (climb.c). shortcut: step limit by eye, Wii value not traced */
		/* the ground a body-width ahead must be walkable too, so Aidan stops before his body enters a wall */
		float wy, wx = nx + dx * PC_RADIUS * 1.5f, wz = nz + dz * PC_RADIUS * 1.5f;
		bool front_ok = !ground_height(wx, wz, pc.y + 50.0f, &wy) || wy <= pc.y + STEP_UP; /* walls only: drops are fine */
		if (front_ok && ground_height(nx, nz, pc.y + 50.0f, &ny) && ny <= pc.y + STEP_UP && ny >= pc.y - STEP_DOWN) { pc.x = nx; pc.z = nz; pc.y = ny; }
		float target = atan2f(dx, dz);
		pc.yaw += wrap_angle(target - pc.yaw) * PC_TURN_BLEND;
	}
	if (cam_lock) cam_yaw += wrap_angle(pc.yaw + (cam_lock > 0 ? TWO_PI / 2 : 0.0f) - cam_yaw) * CAM_LOCK_BLEND; /* smooth swing */
	/* L: swing round behind where Aidan faces at the press, over a few frames (user). The target is fixed at the press:
	 * movement is camera-relative, so chasing his live facing turned him in circles while running (user). */
	else if (down & KEY_L) { cam_recentre = true; recentre_yaw = pc.yaw + TWO_PI / 2; }
	if (cam_recentre && !cam_lock) {
		float d = wrap_angle(recentre_yaw - cam_yaw);
		cam_yaw += d * CAM_RECENTRE_BLEND;
		cam_tilt -= cam_tilt * CAM_RECENTRE_BLEND; /* and back to the Wii camera's height */
		if (fabsf(d) < 0.01f && fabsf(cam_tilt) < 0.01f) cam_recentre = false;
	}
	if (fp) cam_yaw = fp_yaw + TWO_PI / 2; /* third person resumes behind the view direction */
	circlePosition cs;
	hidCstickRead(&cs);
	if ((abs(cs.dx) > PAD_DEADZONE || abs(cs.dy) > PAD_DEADZONE) && !cam_lock) cam_recentre = false; /* the C-stick takes over */
	if (abs(cs.dx) > PAD_DEADZONE && !cam_lock) {
		float turn = (cs.dx / 146.0f) * settings.cam_sens * CSTICK_DEG_PER_STEP * (TWO_PI / 360.0f);
		cam_yaw -= settings.invert_x ? -turn : turn;
	}
	if (abs(cs.dy) > PAD_DEADZONE && !cam_lock) { /* up looks down from higher, down from lower (user: up/down did nothing) */
		cam_tilt += (cs.dy / 146.0f) * settings.cam_sens * CSTICK_DEG_PER_STEP * (TWO_PI / 360.0f);
		cam_tilt = cam_tilt < CAM_TILT_MIN ? CAM_TILT_MIN : cam_tilt > CAM_TILT_MAX ? CAM_TILT_MAX : cam_tilt;
	}

	if (!reading) survival_tick(); /* the clock and stats wait while the start messages are read */
	survival_sprint(pc.moving && zr_held);
	pc.anim_t += (pc.moving && zr_held ? SPRINT_SCALE : 1.0f) / 30.0f;
	const Anim *a = pc.moving ? anim_run : anim_stand;
	float at = pc.anim_t;
	bool loop = true;
	const Anim *ca;
	float ct;
	if (climb_update(&pc.x, &pc.y, &pc.z, &pc.yaw, &ca, &ct)) { a = ca; at = ct; loop = false; }
	if (pick_t >= 0.0f) { /* bend, grab, stand, then back to the stand / run cycle */
		pick_t += PICK_SPEED / 30.0f;
		float t = pick_t;
		int k = 0;
		while (k < 3 && t >= anim_length(anim_pick[k]) * (k == 2 ? PICK_CUT : 1.0f)) t -= anim_length(anim_pick[k++]);
		if (k < 3) { a = anim_pick[k]; at = t; loop = false; }
		else pick_t = -1.0f;
	}
	static const Anim *last_a;
	if (a != last_a && (a == anim_run || a == anim_stand) && (last_a == anim_run || last_a == anim_stand))
		skel_crossfade(player, RUN_BLEND_FRAMES); /* stand <-> run without the one-frame snap (user) */
	last_a = a;
	if (pu.phase) { /* log push motions */
		pu.t += (pu.phase == PU_PUSH ? PUSH_SPEED : PUSH_SPEED_IN_OUT) / 30.0f;
		const Anim *pa = pu.phase == PU_PUSH ? anim_push[1] : pu.phase == PU_END ? anim_push[2] : anim_push[0];
		float len = anim_length(pa);
		a = pa; at = pu.phase == PU_WAIT ? len * 0.999f : (pu.t < len ? pu.t : len * 0.999f); loop = false;
		if (pu.phase == PU_PUSH) { /* this push carries the log its share of the slide; Aidan steps along behind it */
			float o0[3], o1[3], k = pu.t / len;
			log_offset(o0);
			log_set_frame(LOG_PUSHED_FRAME * (pu.n + (k < 1.0f ? k : 1.0f)) / PUSHES_NEEDED);
			log_offset(o1);
			pc.x += o1[0] - o0[0]; pc.z += o1[2] - o0[2];
		}
		if (pu.phase == PU_FALL) { /* off the edge and down to the beach, watched from behind Aidan */
			a = anim_stand; at = pc.anim_t; loop = true;
			log_set_frame(log_frame() + 2.0f); /* 60 Hz motion frames at 30 fps */
			if (log_frame() >= LOG_REST_FRAME) { pu.phase = PU_OFF; log_set_down(true); scene5_pending = true; } /* scene 0005 once on the beach */
		} else if (pu.phase != PU_WAIT && pu.t >= len) {
			if (pu.phase == PU_START) pu.phase = PU_WAIT;
			else if (pu.phase == PU_PUSH) { pu.phase = ++pu.n >= PUSHES_NEEDED ? PU_END : PU_WAIT; pu.t = 0.0f; }
			else { pu.phase = PU_OFF; log_set_frame(LOG_PUSHED_FRAME); want_scene = 10; } /* log state 2: scenes 0010, 0005, 0006 (FUN_8018cab4 step 5) */
		}
	}
#ifdef DEBUG_PC_CLIPS /* debug: Aidan plays each of his 90 clips (chr_mot_12 set 0) for 2.5 s, number on screen */
	{
		static Anim *clip[90];
		static float ct;
		static int ck = -1;
		if (ck < 0) { ck = 0; }
		if (!clip[ck]) { char pth[40]; snprintf(pth, sizeof(pth), "romfs:/anim/pc_%02d.canm", ck); clip[ck] = anim_load(pth); } /* loaded as reached */
		ct += 1.0f / 30.0f; /* D-pad right / left steps through the clips (each loops until then) */
		u32 kd = hidKeysDown();
		if (kd & (KEY_DRIGHT | KEY_X | KEY_R)) { ck = (ck + 1) % 90; ct = 0.0f; }
		if (kd & (KEY_DLEFT | KEY_Y | KEY_L)) { ck = (ck + 89) % 90; ct = 0.0f; }
		if (clip[ck]) { a = clip[ck]; at = ct; loop = true; }
		dbg_hobo_clip = ck;
	}
#endif
	skel_pose(player, a, at, loop);
	/* Footsteps: PC_ACT_WALK09 each time a foot bone reaches the bottom of its stride in the run motion.
	 * shortcut: contact read from the posed feet and the volume set by ear; the Wii's own PC_ACT_WALK* trigger
	 * code is not traced yet. */
	static const char *foot[2] = { "Bip01 L Foot", "Bip01 R Foot" };
	static float prev_y[2], since_step, moving_t;
	static bool down_[2];
	since_step += 1.0f / 30.0f;
	moving_t = pc.moving ? moving_t + 1.0f / 30.0f : 0.0f;
	/* at most one step per half run cycle (both feet / small dips used to double up), none in the first frames of a
	 * press (tapping the pad used to fire a step each tap) */
	float gap = anim_length(anim_run) * 0.4f;
	for (int f = 0; f < 2; f++) {
		float p[3];
		if (!skel_bone_pos(player, foot[f], p)) continue;
		if (pc.moving && moving_t > STEP_DELAY && since_step > gap && down_[f] && p[1] > prev_y[f]) { /* lowest point */
			/* PC_ACT_WALK01..10 by the surface under him: the COL_base code's last two digits (beach sand 9 = WALK09,
			 * as the beach cutscene plays; grass 4). shortcut: code -> clip read off the data, the Wii lookup is not traced */
			u32 n = ground_attr(pc.x, pc.z, pc.y + 5.0f) % 100;
			sound_play(snd_walk[n >= 1 && n <= 10 ? n : 9], 0, false, STEP_VOLUME);
			since_step = 0.0f;
		}
		down_[f] = p[1] < prev_y[f];
		prev_y[f] = p[1];
	}
	expr_update(&pc.expr, NULL, 0, pc.anim_t, 1.0f / 30.0f); /* default blink only during play */
	skel_set_expression(player, pc.expr.frame[0], pc.expr.frame[1]);
}

static void game_draw(void)
{
	C3D_Mtx proj, view, model, mv;
	Mtx_PerspTilt(&proj, C3D_AngleFromDegrees(CAM_FOVY_DEG), C3D_AspectRatioTop, CAM_NEAR, CAM_FAR, false);
	/* shortcut: the Wii camera collision is not traced; the boom shortens to the last point where the ground under
	 * the boom (at the eye's height above Aidan) stays below it (cliffs) and exists (map edge). */
	/* the camera follows Aidan's body, eased: during a climb clip the pose carries him away from his position */
	static float fx_, fy_, fz_;
	static bool f_init;
	float off[3];
	climb_cam_offset(off);
	float tx = pc.x + off[0], ty = pc.y + off[1], tz = pc.z + off[2];
	if (!f_init || fp_blend > 0.0f || (fabsf(tx - fx_) + fabsf(tz - fz_)) > 30.0f) { fx_ = tx; fy_ = ty; fz_ = tz; f_init = true; } /* teleports snap */
	fx_ += (tx - fx_) * CAM_FOLLOW; fy_ += (ty - fy_) * CAM_FOLLOW; fz_ += (tz - fz_) * CAM_FOLLOW;
	const struct { float x, y, z; } fc = { fx_, fy_, fz_ };
	float boom = 0.0f, rise = 0.0f;
	bool dropping = climb_dropping();
	for (int i = 1; i <= CAM_PROBES; i++) {
		float f = (float)i / CAM_PROBES, d = -CAM_OFS_Z * f + CAM_PAD, gy;
		float gx = fc.x + sinf(cam_yaw) * d, gz = fc.z + cosf(cam_yaw) * d;
		if (!ground_height(gx, gz, fc.y + 1000.0f, &gy)) break;
		float over = gy - (fc.y + CAM_OFS_Y - CAM_CLEAR);
		if (over > 0.0f && !dropping) break;
		if (over > rise) rise = over; /* dropping: keep the boom, lift the eye over the cliff top instead (user) */
		boom = f;
	}
	if (boom < CAM_MIN_BOOM) boom = CAM_MIN_BOOM;
	static float cam_rise; /* eased, so the camera settles back down after the drop */
	cam_rise += (rise - cam_rise) * CAM_FOLLOW;
#ifdef DEBUG_HOBO_CLIPS
	pc_alpha_dbg_hide = true; /* Aidan hidden: Hobo stands in his place */
#endif
	float pc_alpha = (boom - CAM_FADE_TO) / (CAM_FADE_FROM - CAM_FADE_TO);
	pc_alpha = pc_alpha < 0.0f ? 0.0f : pc_alpha > 1.0f ? 1.0f : pc_alpha;
	/* the C-stick tilt swings the boom up / down round Aidan's head height and pitches by as much */
	float arm = -CAM_OFS_Z * boom, ct = cosf(cam_tilt), stl = sinf(cam_tilt);
	C3D_FVec eye = FVec3_New(fc.x + sinf(cam_yaw) * arm * ct, fc.y + CAM_OFS_Y + cam_rise + fabsf(arm) * stl, fc.z + cosf(cam_yaw) * arm * ct);
	float hx = fc.x - eye.x, hz = fc.z - eye.z, hl = sqrtf(hx * hx + hz * hz);
	if (hl < 1e-3f) hl = 1e-3f;
	float pitch = CAM_PITCH - cam_tilt - atan2f(cam_rise, hl); /* lifted: tilt down by as much, so Aidan stays in view */
	C3D_FVec at = FVec3_New(eye.x + hx / hl * cosf(pitch), eye.y + sinf(pitch), eye.z + hz / hl * cosf(pitch));

	if (fp_blend > 0.0f) { /* eye at the head bone, posed with Aidan's position and facing; eased glide */
		float hb[3] = { 0.0f, CAM_OFS_Y, 0.0f };
		skel_bone_pos(player, "Bip01 Head", hb);
		float c = cosf(pc.yaw), sn = sinf(pc.yaw);
		C3D_FVec eye3 = eye, at3 = at;
		C3D_FVec feye = FVec3_New(pc.x + c * hb[0] + sn * hb[2], pc.y + hb[1], pc.z - sn * hb[0] + c * hb[2]);
		C3D_FVec fat = FVec3_New(feye.x + sinf(fp_yaw) * cosf(fp_pitch), feye.y + sinf(fp_pitch), feye.z + cosf(fp_yaw) * cosf(fp_pitch));
		float k = fp_blend * fp_blend * (3.0f - 2.0f * fp_blend); /* smoothstep */
		eye = FVec3_New(eye3.x + (feye.x - eye3.x) * k, eye3.y + (feye.y - eye3.y) * k, eye3.z + (feye.z - eye3.z) * k);
		at = FVec3_New(at3.x + (fat.x - at3.x) * k, at3.y + (fat.y - at3.y) * k, at3.z + (fat.z - at3.z) * k);
		float hide = 1.0f - 4.0f * k; /* gone in the first quarter of the glide, so his face never fills the view */
		pc_alpha *= hide > 0.0f ? hide : 0.0f;
	}
#ifdef DEBUG_HOBO_CLIPS
	{ /* viewer: camera 28 units from Hobo at his height, looking straight at him */
		float hp[3]; hobo_pos(hp);
		eye = FVec3_New(hp[0] + sinf(cam_yaw) * 28.0f, hp[1] + 9.0f, hp[2] + cosf(cam_yaw) * 28.0f);
		at = FVec3_New(hp[0], hp[1] + 5.0f, hp[2]);
	}
#endif
	Mtx_LookAt(&view, eye, at, FVec3_New(0, 1, 0), false);

	C2D_TargetClear(top, C2D_Color32(0, 0, 0, 255));
	if (paused) goto overlay; /* the pause menu covers the whole top screen: no island under it (frame rate) */
	C3D_FrameDrawOn(top);
	render_begin3d(&proj);
	float sky_w[4];
	survival_sky_weights(sky_w);
	sky_draw(&view, eye.x, eye.y, eye.z, sky_w);
	float lit[3];
	light_mix(0, sky_w, lit); /* time-of-day light on the island (dark blue at night) */
	render_set_light(lit);
	{ /* only the touch screen's sand darkens with the island light, towards night blue; the HUD stays bright (user).
	   * shortcut: strength (x1.2 of the light drop, cap 0.75) by eye, a 3DS presentation */
		float a = (1.0f - (lit[0] + lit[1] + lit[2]) / 3.0f) * 1.2f;
		a = a < 0.0f ? 0.0f : a > 0.75f ? 0.75f : a;
		ui_sand_tint(C2D_Color32f(1.0f - a * 0.98f, 1.0f - a * 0.96f, 1.0f - a * 0.88f, 1.0f));
	}
	render_texanim(osGetTime(), true); /* beach whitewash flipbook */
	render_mesh(&stage, &view);
	render_texanim(0, false);
	render_mesh(&stage_objs, &view);
	log_draw(&view);
	camp_draw(&view);
	bush_draw(&view);
	dig_draw_world(&view);
	sunshadow_draw(&view, sky_w);
	items_draw(&view);
	sea_draw(&view);
	/* Blob shadow (Character/shadow.tpl) flat on the ground under Aidan's feet.
	 * shortcut: radius and lift chosen to fit Aidan (~28 units tall, CAM_OFS_Y 25); the Wii character shadow draw is
	 * not traced (makeShadow at 0x800d438c is a projected minigame shadow). Upgrade once its caller is found. */
	Mtx_Identity(&model);
	float shadow_y = pc.y; /* on the ground under him, not up the wall with him while climbing */
	ground_height(pc.x, pc.z, pc.y + 1.0f, &shadow_y);
	Mtx_Translate(&model, pc.x, shadow_y + SHADOW_LIFT, pc.z, true);
	Mtx_Scale(&model, SHADOW_R, 1.0f, SHADOW_R);
	Mtx_Multiply(&mv, &view, &model);
	render_set_alpha(SHADOW_ALPHA);
	render_mesh(&shadow, &mv);
	float lp[3];
	if (lucy_pos(lp)) {
		Mtx_Identity(&model);
		Mtx_Translate(&model, lp[0], lp[1] + SHADOW_LIFT, lp[2], true);
		Mtx_Scale(&model, SHADOW_R, 1.0f, SHADOW_R);
		Mtx_Multiply(&mv, &view, &model);
		render_mesh(&shadow, &mv);
	}
	if (!hobo_riding()) { /* on Aidan's back, Aidan's shadow is his */
		float hp[3];
		hobo_pos(hp);
		Mtx_Identity(&model);
		Mtx_Translate(&model, hp[0], hp[1] + SHADOW_LIFT, hp[2], true);
		Mtx_Scale(&model, SHADOW_R * HOBO_SHADOW, 1.0f, SHADOW_R * HOBO_SHADOW);
		Mtx_Multiply(&mv, &view, &model);
		render_mesh(&shadow, &mv);
	}
	render_set_alpha(1.0f);
	light_mix(1, sky_w, lit); /* characters */
	render_set_light(lit);
	lucy_draw(&view);
	if (!(hobo_riding() && fp_blend > 0.0f)) hobo_draw(&view, player, pc.x, pc.y, pc.z, pc.yaw); /* on his back he'd show when the view turns round (user) */
	Mtx_Identity(&model);
	Mtx_Translate(&model, pc.x, pc.y, pc.z, true);
	Mtx_RotateY(&model, pc.yaw, true);
	Mtx_Multiply(&mv, &view, &model);
	if (pc_alpha_dbg_hide) pc_alpha = 0.0f;
	if (pc_alpha > 0.0f) {
		render_set_alpha(pc_alpha);
		render_mesh(skel_mesh(player), &mv);
		render_set_alpha(1.0f);
	}
	render_set_light((const float[3]){ 1.0f, 1.0f, 1.0f });

overlay:
	C2D_Prepare();
	C2D_SceneBegin(top);
	if (paused) pause_draw();
	else {
		rain_draw();
		hud_badge_draw(fp, zl_held);
		hud_sprint_draw(zr_held);
#ifdef DEBUG_GUARD /* the frame the aim label got overwritten, and what ran just before */
		{ static char hit[80]; static u32 frames;
		  frames++;
		  if (!hit[0] && !hud_guard_ok()) snprintf(hit, sizeof(hit), "LABEL OVERWRITTEN @%lu after: %s", (unsigned long)frames, dbg_phase);
		  font_draw(hit[0] ? hit : dbg_phase, 4, 200, 0.95f, 0.45f, hit[0] ? C2D_Color32(255, 60, 60, 255) : C2D_Color32(120, 255, 120, 255)); }
#else
		(void)dbg_phase;
#endif
#ifdef DEBUG_PERF /* last frame's CPU / GPU time in ms (30 fps = 33.3 ms budget) */
		{ char m[64]; snprintf(m, sizeof(m), "cpu %.1f ms  gpu %.1f ms", C3D_GetProcessingTime(), C3D_GetDrawingTime());
		  font_draw(m, 4, 212, 0.95f, 0.5f, C2D_Color32(255, 255, 0, 255)); }
#endif
#ifdef DEBUG_MEM /* free memory during play (menu error after idling: watch which pool runs down) */
		{ extern u32 __ctru_heap_size; struct mallinfo mi = mallinfo(); char m[96];
		  snprintf(m, sizeof(m), "linear free %lu KB   heap used %lu / %lu KB", (unsigned long)(linearSpaceFree() / 1024),
		           (unsigned long)(mi.uordblks / 1024), (unsigned long)(__ctru_heap_size / 1024));
		  font_draw(m, 4, 224, 0.95f, 0.5f, C2D_Color32(0, 255, 0, 255)); }
#endif
#ifdef AUTOSTART_LOG
		{ extern void log_debug(char *, int); char m[96], m2[160]; log_debug(m, sizeof(m)); snprintf(m2, sizeof(m2), "%s pc %.0f %.1f %.0f ca %d", m, pc.x, pc.y, pc.z, climb_action(pc.x, pc.y, pc.z, pc.yaw)); font_draw(m2, 4, 224, 0.95f, 0.45f, C2D_Color32(255, 255, 0, 255)); }
#endif
		if (fp && fp_blend >= 1.0f && fp_aim >= 0) { /* "Coconut Tree", the hand on the tree's crown on screen */
			float p[3];
			items_hung_pos(fp_aim, p);
			C3D_FVec v = Mtx_MultiplyFVec4(&view, FVec4_New(p[0], p[1], p[2], 1.0f));
			float f = 120.0f / tanf(C3D_AngleFromDegrees(CAM_FOVY_DEG) / 2); /* px per unit at depth 1 */
			if (v.z < -1.0f) hud_aim_draw(NULL, 200.0f + f * v.x / -v.z, 120.0f - f * v.y / -v.z);
		}
#if defined(DEBUG_HOBO_CLIPS) || defined(DEBUG_PC_CLIPS)
		{ char m[32]; snprintf(m, sizeof(m), "clip %02d  (X/R next, Y/L back)", dbg_hobo_clip); font_draw(m, 150, 30, 0.95f, 1.0f, C2D_Color32(255, 255, 0, 255)); }
#endif
		if (sh.on && !sh.taught && ui_tree_tutorial()[0]) ui_tutorial(ui_tree_tutorial()); /* first time: how to shake */
		if (!fp && !sh.on && !ui_start_reading()) {
			int ia = items_action(pc.x, pc.y, pc.z), ca = climb_action(pc.x, pc.y, pc.z, pc.yaw);
			bool on_wall = climb_active() && ca == CLIMB_UP;
			if (dig_near(pc.x, pc.z) >= 0) hud_context_draw(CTX_HAND, false); /* a dig spot */
			else if (pu.phase || near_log()) hud_context_draw(CTX_HAND, pu.phase == PU_WAIT || pu.phase == PU_PUSH); /* push the log: keep pressing A */
			else if (log_is_down() && in_evbox(0, pc.x, pc.y, pc.z)) hud_context_draw(CTX_SLEEP, false); /* the bed: the Wii's Zz action icon */
			else if (log_is_down() && near_fire_at(pc.x, pc.y, pc.z)) hud_context_draw(CTX_FIRE, false); /* the campfire icon */
			else if (scene7_done && raft_stage < 2 && camp_near_raft(pc.x, pc.z, FIRE_REACH)) hud_context_draw(CTX_BUILD, false); /* the suitcase: the mallet */
			else if (raft_stage == 2 && camp_near_raft(pc.x, pc.z, FIRE_REACH)) hud_context_draw(CTX_RAFT, false);
			else if (log_is_down() && near_kitchen_at(pc.x, pc.y, pc.z)) hud_context_draw(CTX_COOK, false); /* the kitchen rock: cooking pot */
			else hud_context_draw(on_wall ? CTX_CLIMB : ia == ITEM_ACT_PICK ? CTX_HAND : ia == ITEM_ACT_SHAKE ? CTX_PALM : ca != CLIMB_NONE ? CTX_CLIMB : CTX_NONE, on_wall);
		}
#ifdef DEBUG_CLIMB
		{ extern void climb_debug(char *, int); char m[160], m2[200]; climb_debug(m, sizeof(m));
		  snprintf(m2, sizeof(m2), "%s pc=%.0f,%.1f,%.0f", m, pc.x, pc.y, pc.z); font_draw(m2, 2, 222, 0.95f, 0.4f, C2D_Color32(0, 255, 0, 255)); }
#endif
#ifdef DEBUG_ITEMS
		{ extern void items_debug(float, float, char *, int); char m[96]; items_debug(pc.x, pc.z, m, sizeof(m));
		  char m2[160]; snprintf(m2, sizeof(m2), "%s pc=%.0f,%.1f,%.0f", m, pc.x, pc.y, pc.z); font_draw(m2, 4, 220, 0.95f, 0.5f, C2D_Color32(0, 255, 0, 255)); }
#endif
	}
	if (!paused) ui_start_draw(); /* tutorial window / got-item banner, top screen */
	ui_say_draw();
	if (start_fade > 0.0f) C2D_DrawRectSolid(0, 0, 0.99f, 400, 240, C2D_Color32(0, 0, 0, (u8)(255 * start_fade)));
	C2D_TargetClear(bottom, C2D_Color32(0, 0, 0, 255));
	if (fire_active()) { fire_draw3d(bottom); C2D_Prepare(); }
	if (carp_active()) { carp_draw3d(bottom); C2D_Prepare(); }
	if (cross_active()) { cross_draw3d(bottom); C2D_Prepare(); }
	if (cook01_active()) { cook01_draw3d(bottom); C2D_Prepare(); }
	if (cook00_active()) { cook00_draw3d(bottom); C2D_Prepare(); }
	C2D_SceneBegin(bottom);
	if (fire_active()) fire_draw();
	else if (carp_active()) carp_draw();
	else if (cross_active()) cross_draw();
	else if (cook01_active()) cook01_draw();
	else if (cook00_active()) cook00_draw();
	else if (dig_active()) dig_draw();
	else if (sh.on) hud_shake_draw(sh.sway, (float)sh.shakes / SHAKES_NEEDED, sh.kind == KIND_TWIGS);
	else hud_draw(pc.x, pc.z, fp ? fp_yaw : pc.yaw, NULL); /* NULL: Lucy has not joined (later story) */
	if (!sh.on && !minigame()) {
		hud_buttons(menu_pressed);
	}
}

/* 3DS-only: skip the remaining opening scenes straight to gameplay (SELECT, or tap the bottom strip). */
#define SKIP_Y 214.0f
static bool skip_pressed(u32 down)
{
	if (down & (KEY_SELECT | KEY_START)) return true; /* user: START skips the intro */
	if (!(down & KEY_TOUCH)) return false;
	touchPosition tp;
	hidTouchRead(&tp);
	return tp.py >= SKIP_Y;
}

/* Cutscene frame: 3D on top, subtitle on the touch screen. The beach scene 0000 plays over the Area00 stage. */
static float intro_fade; /* 1 -> 0 over INTRO_FADE_SECONDS when the opening starts (fade in from black) */
#define INTRO_FADE_SECONDS 1.5f /* shortcut: by eye, the Wii opening fade is not traced */
/* Boot splash as on the Wii: the KONAMI logo (logo/logo_ENG.tpl image 4, romfs:/ui/konami.t3x) on white, fading in,
 * holding and fading out; A skips it. shortcut: timings by eye, the Wii boot sequence timing is not traced. */
#define SPLASH_FADE 0.5f
#define SPLASH_HOLD 1.5f
static void konami_splash(void)
{
	C2D_SpriteSheet s = C2D_SpriteSheetLoad("romfs:/ui/konami.t3x");
	if (!s) return;
	C2D_Image logo = C2D_SpriteSheetGetImage(s, 0);
	const float total = SPLASH_FADE * 2 + SPLASH_HOLD, sc = 0.7f;
	for (float t = 0; t < total && aptMainLoop(); t += 1.0f / 60.0f) {
		hidScanInput();
		if (hidKeysDown() & (KEY_A | KEY_START)) break;
		float a = t < SPLASH_FADE ? t / SPLASH_FADE : t > total - SPLASH_FADE ? (total - t) / SPLASH_FADE : 1.0f;
		C2D_ImageTint tint;
		C2D_AlphaImageTint(&tint, a);
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		C2D_Prepare();
		C2D_TargetClear(top, C2D_Color32(255, 255, 255, 255));
		C2D_SceneBegin(top);
		C2D_DrawImageAt(logo, 200 - logo.subtex->width * sc / 2, 120 - logo.subtex->height * sc / 2, 0.5f, &tint, sc, sc);
		C2D_TargetClear(bottom, C2D_Color32(255, 255, 255, 255));
		C3D_FrameEnd(0);
	}
	C2D_SpriteSheetFree(s);
}

/* Save files (3DS: ten slots on the SD card, as the Wii's Save / Survival list; the Wii save layout is not ported):
 * 'CSAV', u32 version, then Aidan's position / facing, the clock and stats (survival.c) and the items and bag
 * (items.c) as raw bytes. Slot 1 keeps the old single-slot name save.bin. */
#define SAVE_DIR  "sdmc:/3ds/castaway3ds"
#define SAVE_VER  1
static int save_last = 1; /* slot last saved / loaded: Continue on the title screen loads the newest slot */
static void slot_path(char *out, size_t n, int slot)
{
	if (slot == 1) snprintf(out, n, SAVE_DIR "/save.bin");
	else snprintf(out, n, SAVE_DIR "/save%02d.bin", slot);
}
/* 3DS: delete a slot's save file (user request; the Wii list has no delete) */
bool game_delete(int slot)
{
	char path[64];
	slot_path(path, sizeof(path), slot);
	return remove(path) == 0;
}

bool game_save(int slot)
{
	char path[64];
	slot_path(path, sizeof(path), slot);
	mkdir("sdmc:/3ds", 0777);
	mkdir(SAVE_DIR, 0777);
	FILE *f = fopen(path, "wb");
	if (!f) return false;
	u32 hdr[2] = { 0x56415343u, SAVE_VER }; /* "CSAV" little-endian */
	float pos[4] = { pc.x, pc.y, pc.z, pc.yaw };
	size_t ns = survival_state(NULL), ni = items_state(NULL);
	u8 *buf = malloc(ns + ni);
	bool ok = buf != NULL;
	if (ok) {
		survival_state(buf);
		items_state(buf + ns);
		u32 flags = log_is_down() | (scene4_done << 1) | (rain_on() << 2) | (camp_lit << 3) | (cook_taught << 4) | (campfire_taught << 5) | (slept << 6) | (scene7_done << 7) | (raft_stage << 8) | ((u32)area_ix << 10); /* appended after the v1 data: older saves just lack it */
		u8 dg[16] = {0};
		dig_state(dg);
		ok = fwrite(hdr, sizeof(hdr), 1, f) == 1 && fwrite(pos, sizeof(pos), 1, f) == 1 && fwrite(buf, ns + ni, 1, f) == 1
		     && fwrite(&flags, sizeof(flags), 1, f) == 1 && fwrite(dg, dig_state(NULL), 1, f) == 1
		     && fwrite(&camp_fuel, sizeof(camp_fuel), 1, f) == 1;
		size_t nf = items_state_far(NULL);
		u8 *far = malloc(nf);
		if (far) items_state_far(far);
		ok = ok && far && fwrite(far, nf, 1, f) == 1;
		free(far);
	}
	free(buf);
	fclose(f);
	if (ok) save_last = slot;
	return ok;
}

/* Newest slot on the card (0 = none) */
static int newest_slot(void)
{
	int best = 0;
	time_t bt = 0;
	for (int i = 1; i <= SAVE_SLOTS; i++) {
		char path[64];
		struct stat st;
		slot_path(path, sizeof(path), i);
		if (stat(path, &st) == 0 && (!best || st.st_mtime > bt)) { best = i; bt = st.st_mtime; }
	}
	return best;
}
bool game_save_exists(void) { return newest_slot() != 0; }
int game_save_slot(void) { return save_last; }

/* What a slot holds, for the save list: game clock (ms of the day), day and the four stats. False = No Data. */
bool game_slot_info(int slot, u32 *ms, int *day, float st[STAT_COUNT])
{
	char path[64];
	slot_path(path, sizeof(path), slot);
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	u32 hdr[2];
	float pos[4];
	size_t ns = survival_state(NULL);
	u8 *buf = malloc(ns), *cur = malloc(ns);
	bool ok = buf && cur && fread(hdr, sizeof(hdr), 1, f) == 1 && hdr[0] == 0x56415343u && hdr[1] == SAVE_VER
	          && fread(pos, sizeof(pos), 1, f) == 1 && fread(buf, ns, 1, f) == 1;
	fclose(f);
	if (ok) { /* read it through survival.c: swap the saved state in, read it, swap the running one back */
		survival_state(cur);
		survival_restore(buf);
		*ms = survival_time_ms(); *day = survival_day();
		for (int i = 0; i < STAT_COUNT; i++) st[i] = survival_stat(i);
		survival_restore(cur);
	}
	free(buf); free(cur);
	return ok;
}

/* New game state, then the saved one on top. False (and a fresh game) if the file is missing or doesn't match. */
static bool game_load(int want) /* want: slot 1..SAVE_SLOTS, 0 = the newest */
{
	game_start();
	ui_start_reset(ui_start_count()); /* no start tutorials when continuing */
	scene1_done = scene2_done = true; /* shortcut: not in the save yet; a loaded game is past scenes 0001 / 0002 */
	int slot = want ? want : newest_slot();
	char path[64];
	if (!slot) return false;
	save_last = slot;
	slot_path(path, sizeof(path), slot);
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	u32 hdr[2];
	float pos[4];
	size_t ns = survival_state(NULL), ni = items_state(NULL);
	u8 *buf = malloc(ns + ni);
	bool ok = buf && fread(hdr, sizeof(hdr), 1, f) == 1 && hdr[0] == 0x56415343u && hdr[1] == SAVE_VER
	          && fread(pos, sizeof(pos), 1, f) == 1 && fread(buf, ns + ni, 1, f) == 1;
	u32 flags = 0;
	if (ok && fread(&flags, sizeof(flags), 1, f) == 1) { log_set_down(flags & 1); scene4_done = (flags >> 1 & 1) || (flags & 1); rain_set(flags >> 2 & 1); camp_lit = flags >> 3 & 1; cook_taught = flags >> 4 & 1; campfire_taught = flags >> 5 & 1; }
	u8 dg[16];
	if (ok && fread(dg, dig_state(NULL), 1, f) == 1) dig_restore(dg);
	if (ok && fread(&camp_fuel, sizeof(camp_fuel), 1, f) != 1) camp_fuel = camp_lit ? 4u * 3600000u : 0; /* older saves */
	size_t nf = items_state_far(NULL);
	u8 *far = malloc(nf);
	bool has_far = ok && far && fread(far, nf, 1, f) == 1;
	fclose(f);
	if (ok) {
		pc.x = pos[0]; pc.y = pos[1]; pc.z = pos[2]; pc.yaw = pos[3];
		cam_yaw = pc.yaw + TWO_PI / 2;
		survival_restore(buf);
		items_restore(buf + ns);
		if (has_far) items_restore_far(far);
		if ((flags >> 10 & 15) == 4) area_load(4);
		item_day = survival_day();
		slept = (flags >> 6 & 1) || item_day > 1; /* older saves lack the bit: past day 1 he has slept */
		scene7_done = flags >> 7 & 1; raft_stage = flags >> 8 & 3;
		hobo_start(pc.x, pc.y, pc.z, pc.yaw);
	}
	free(buf); free(far);
	return ok;
}

/* After an in-game scene (screen black): back to play and that scene's tutorial; 0005 (the log falls) goes straight
 * on to 0006 (night, the camp under the rock), which leaves Aidan where it ends, by the fire, then the sleep tutorial
 * (TextLink section 0 #15) as in the reference video. */
/* Beach ambience on at volume v (starts it if a scene or the title stopped it) */
static void amb_keep(float v)
{
	if (!sound_active(CH_AMB_WAVES)) { sound_play(amb_beach, CH_AMB_BEACH, true, v); sound_play(amb_waves, CH_AMB_WAVES, true, v); }
	else { sound_volume(CH_AMB_BEACH, v); sound_volume(CH_AMB_WAVES, v); }
}

static bool scene_finish(void) /* true = back to play */
{
	int was = scene_ingame;
	if (was == 10) { log_set_down(true); if (scene_load("0005")) { scene_ingame = 5; return false; } }
	if (was == 5) rain_set(true); /* after "This is the same beach we washed up on!" it rains (reference video 25:00) */
	if (was == 5 && scene_load("0006")) { scene_ingame = 6; return false; }
	if (was == XF_LAND && scene_load("0401")) { scene_ingame = XF_LAND2; return false; }
	/* play resumes where the scene leaves Aidan (kind 0) and Hobo (kind 2), on the ground under them */
	float p[3], yaw;
	if (was != 9 && scene_actor_pos(0, p, &yaw)) { /* 0009 ends out at sea: he stays by the raft */
		float gy;
		pc.x = p[0]; pc.z = p[2]; pc.yaw = yaw;
		pc.y = ground_height(p[0], p[2], p[1] + 20.0f, &gy) ? gy : p[1];
		cam_yaw = pc.yaw + TWO_PI / 2;
		float hp[3], hy;
		if (scene_actor_pos(2, hp, &hy)) {
			float hg;
			hobo_place(hp[0], ground_height(hp[0], hp[2], hp[1] + 20.0f, &hg) ? hg : hp[1], hp[2], hy);
		} else hobo_start(pc.x, pc.y, pc.z, pc.yaw);
	}
	scene_unload();
	amb_keep(AMB_GAME_VOL);
	rain_sound();
	if (was == 1) { ui_start_tree(); sh.taught = true; }
	else if (was == 2) ui_start_zl();
	else if (was == 7) { scene7_done = true; ui_start_raft(); ui_say(MSG_GATHER); } /* project 10 opens (FUN_801041a4) */
	else if (was == 9) { if (cross_start()) ui_start_cross(); } /* minigame 0x10 MG_IkadaTrunk */
	else if (was == XF_LAND || was == XF_LAND2) { spawn_here(); hobo_start(pc.x, pc.y, pc.z, pc.yaw); }
	else if (was == 6) { camp_lit = true; ui_start_sleep(); } /* Aidan lit it with the lighter in 0006 */
	scene_ingame = 0;
	return true;
}

/* In-game scenes draw the stage's log and camp with the stage; 0010 brings its own falling log (slot 1 prop), so the
 * stage log is left out there and set down on the beach when 0010 ends (scene_finish). */
static void world_extras(const C3D_Mtx *view) { if (scene_ingame != 10) log_draw(view); camp_draw(view); bush_draw(view); }

static void scene_frame(bool on_stage)
{
	float w[4] = { 0.0f, 1.0f, 0.0f, 0.0f }; /* the opening's beach: clear day */
	if (scene_ingame) survival_sky_weights(w); /* in-game scenes: the island's time of day */
	scene_set_sky(w);
	scene_set_extra(scene_ingame ? world_extras : NULL); /* the stage's log (0010 watches it fall) and the camp */
	scene_draw(top, on_stage ? &stage : NULL, &stage_objs);
	if (scene_ingame && rain_on()) { C2D_Prepare(); C2D_SceneBegin(top); rain_draw(); }
	if (intro_fade > 0.0f) {
		C2D_Prepare();
		C2D_SceneBegin(top);
		C2D_DrawRectSolid(0, 0, 0.99f, 400, 240, C2D_Color32(0, 0, 0, (u8)(255 * intro_fade)));
		intro_fade -= 1.0f / (30.0f * INTRO_FADE_SECONDS);
	}
	C2D_TargetClear(bottom, C2D_Color32(0, 0, 0, 255));
	C2D_SceneBegin(bottom);
	const char *line = scene_subtitle();
	if (line && settings.subtitles) {
		/* Typewriter, CysFont FUN_80071218: progress += speed * (frame step + 1) * 0.5 (r2-0x7444) per frame, one
		 * character costs 1.0 (r2-0x7448); UI_TXTONE (sound 7) plays on frames that reveal a visible character.
		 * shortcut: the per-message speed (+0x64) is not traced, 1.0 is used; tick volume set by ear so voices stay on top. */
		static const char *typed_line;
		static float typed;
		if (line != typed_line) { typed_line = line; typed = 0.0f; }
		int before = (int)typed, len = strlen(line);
		typed += TYPE_SPEED * 2.0f * 0.5f;
		int now = (int)typed < len ? (int)typed : len;
		bool visible = false;
		for (int i = before; i < now; i++) if ((u8)line[i] > ' ') visible = true; /* not space / line break */
		static int tick;
		if (visible && (++tick % TXT_EVERY == 0 || !sound_active(CH_TXT))) sound_play(snd_txt, CH_TXT, false, TXT_VOLUME); /* every 3rd frame: quicker than letting each tick finish, smoother than every frame */
		char shown[256];
		snprintf(shown, sizeof(shown), "%.*s", now, line);
		ui_dialog_fit(line);
		ui_dialog(shown, 0, 68, scene_subtitle_speaker());
	}
	static const char *hint = "START: skip intro";
#ifdef DEBUG_MEM
	{ extern u32 __ctru_heap_size, __ctru_linear_heap_size; char m[96];
	  snprintf(m, sizeof(m), "linear free %lu KB of %lu\nheap %lu KB app %lu KB", (unsigned long)(linearSpaceFree() / 1024),
	           (unsigned long)(__ctru_linear_heap_size / 1024), (unsigned long)(__ctru_heap_size / 1024),
	           (unsigned long)(osGetMemRegionSize(MEMREGION_APPLICATION) / 1024));
	  font_draw(m, 4, 4, 0.9f, 0.6f, C2D_Color32(0, 255, 0, 255)); }
#endif
	if (!scene_ingame) { /* in-game scenes (0001) can't be skipped */
		C2D_DrawRectSolid(0, SKIP_Y, 0.4f, 320, 240 - SKIP_Y, C2D_Color32(255, 255, 255, 40));
		font_draw(hint, 160 - font_width(hint, 0.75f) / 2, SKIP_Y + 4, 0.5f, 0.75f, C2D_Color32(255, 255, 255, 230));
	}
}

int main(void)
{
	osSetSpeedupEnable(true);
	gfxInitDefault();
	romfsInit();
	C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 4); /* 1 MB: chunked stage (~700 batches) + HUD likely overflowed the 256 KB default: the aim label showed other text drawn later in the frame ("K S W o", user) */
	C2D_Init(C2D_DEFAULT_MAX_OBJECTS * 2); /* 8192 quads: room for the touch-screen grid, sand tiles and text */
	C2D_Prepare();
	C3D_FrameRate(30.0f); /* Wii logic step is 1/30 s in 60 Hz mode (r2-0x7ad0) */

	top = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
	C3D_RenderTargetSetOutput(top, GFX_TOP, GFX_LEFT,
		GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO));
	bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);

	render_init();
	audio_init();
	settings_load();
	settings_apply();
	bool ok = font_load() && menu_load() && ui_load() && ui_win_load() && hud_load() && items_load() && cook_load() && hobo_load() && pause_load() && sunshadow_load() && stage_load()
	       && mesh_load_static(&shadow, "romfs:/chr/shadow.cmsh", "romfs:/chr/shadow")
	       && (player = skel_load("romfs:/chr/chr01.cskn", "romfs:/chr/chr01"))
	       && climb_load(player)
	       && (anim_stand = anim_load("romfs:/anim/e01_stand.canm"))
	       && (anim_pick[0] = anim_load("romfs:/anim/pick_down.canm"))
	       && (anim_pick[1] = anim_load("romfs:/anim/pick_hold.canm"))
	       && (anim_pick[2] = anim_load("romfs:/anim/pick_up.canm"))
	       && (anim_run = anim_load("romfs:/anim/01_run.canm"))
	       && (anim_push[0] = anim_load("romfs:/anim/push_start.canm"))
	       && (anim_push[1] = anim_load("romfs:/anim/push.canm"))
	       && (anim_push[2] = anim_load("romfs:/anim/push_end.canm"))
	       && log_load()
	       && dig_load()
	       && sky_load();
	for (int i = 1; i <= 10; i++) { char p[40]; snprintf(p, sizeof(p), "romfs:/snd/walk%02d.cdsp", i); snd_walk[i] = sound_load(p); }
	amb_beach = sound_load("romfs:/snd/amb_beach.cdsp");
	amb_waves = sound_load("romfs:/snd/amb_waves.cdsp");
	snd_fp_on = sound_load("romfs:/snd/fp_on.cdsp");
	snd_fp_off = sound_load("romfs:/snd/fp_off.cdsp");
	snd_item[ITEM_EV_PICK] = sound_load("romfs:/snd/item_get.cdsp");
	snd_item[ITEM_EV_SHAKE] = sound_load("romfs:/snd/tree_shake.cdsp");
	snd_item[ITEM_EV_LAND] = sound_load("romfs:/snd/item_land.cdsp");
	snd_item_fall = sound_load("romfs:/snd/item_fall.cdsp");
	snd_txt = sound_load("romfs:/snd/txt_one.cdsp");
	snd_climb[1] = sound_load("romfs:/snd/climb01.cdsp");
	snd_climb[2] = sound_load("romfs:/snd/climb02.cdsp");
	snd_climb[3] = sound_load("romfs:/snd/jumpdown.cdsp");
	climb_boxes_load();
	evbox_load();
	camp_load();
	bush_load();
	if (!ok) {
		consoleInit(GFX_BOTTOM, NULL);
		printf("Missing romfs assets.\nRun: python tools/convert.py\nthen make.\n\nSTART to exit.\n");
		while (aptMainLoop()) { hidScanInput(); if (hidKeysDown() & KEY_START) break; gspWaitForVBlank(); }
		gfxExit();
		return 0;
	}

	State st = ST_TITLE;
	bool loading = false; /* the Load list is up over the title */
	int scene_idx = 0;
#if !defined(AUTOSTART_GAME) && !defined(AUTOSTART_SCENE) && !defined(AUTOSTART_OPTIONS)
	konami_splash();
#endif
	menu_start();
#ifdef AUTOSTART_GAME /* debug only: start on the beach in gameplay */
	sound_stop(23);
	game_start();
	st = ST_GAME;
#ifdef AUTOSTART_FP /* debug: start in first person */
	fp = true; fp_yaw = pc.yaw; fp_blend = 1.0f;
#endif
#ifdef AUTOSTART_PAUSE /* debug: open the pause menu on screen N (0 menu, 1 item, 2 make categories, 3 make list) with a
                       * few beach items in the bag */
	{ static const int give[] = { 69, 73, 73, 63, 63, 140, 140, 66, 322 };
	  for (unsigned i = 0; i < sizeof(give) / sizeof(give[0]); i++) inv_add(give[i]); }
	paused = pause_open();
	pause_debug_screen(AUTOSTART_PAUSE);
#ifdef AUTOSTART_EAT /* debug: all stats -50, then eat the first coconut (slot 5) and drink the bottle (last slot) */
	for (int i = 0; i < STAT_COUNT; i++) survival_add(i, -50.0f);
	item_use(5);
	item_use(inv_count() - 1);
#endif
#endif
#ifdef AUTOSTART_CLIMB /* debug: skip the start messages and stand at the foot of the UPDNBOX_00 cliff */
	ui_start_reset(ui_start_count());
	pc.x = 1032.0f; pc.z = 34.0f; pc.yaw = (float)M_PI;
	ground_height(pc.x, pc.z, pc.y + 80.0f, &pc.y);
	cam_yaw = pc.yaw + TWO_PI / 2;
#endif
#ifdef AUTOSTART_FIRE /* debug: skip the start, kneel straight into fire starting (AUTOSTART_FIRE = 0 hand / 1 bow drill) */
	ui_start_reset(ui_start_count());
	scene1_done = scene2_done = true;
	fire_start(AUTOSTART_FIRE);
#endif
#ifdef AUTOSTART_RAIN /* debug: raining from the start */
	rain_set(true);
#endif
#ifdef MAKE_CAMP_SAVE /* one-off: rebuild a save in slot 1 at the camp after the first night (story so far), then play on */
	ui_start_reset(ui_start_count());
	scene1_done = scene2_done = scene4_done = cook_taught = campfire_taught = true;
	log_set_down(true);
	camp_lit = false; camp_fuel = 0;
	survival_sleep(); /* Day 2, 06:00, after one night */
	pc.x = 1416.0f; pc.z = -236.0f; pc.yaw = atan2f(1406.4f - pc.x, -226.9f - pc.z);
	ground_height(pc.x, pc.z, 40.0f, &pc.y);
	cam_yaw = pc.yaw + TWO_PI / 2;
	hobo_start(pc.x, pc.y, pc.z, pc.yaw);
	game_save(1);
#endif
#ifdef AUTOSTART_CAMP /* debug: at the camp fire (EVBOX 001), out and empty, with one Twigs and a Fire Starter */
	ui_start_reset(ui_start_count());
	scene1_done = scene2_done = scene4_done = true;
	log_set_down(true); /* past step 5: the pit and bed are out */
	pc.x = 1416.0f; pc.z = -236.0f; pc.yaw = atan2f(1406.4f - pc.x, -226.9f - pc.z); /* beside the pit, facing it */
	ground_height(pc.x, pc.z, 40.0f, &pc.y);
	hobo_start(pc.x, pc.y, pc.z, pc.yaw);
	while (inv_total(KIND_LIGHTER)) inv_take(KIND_LIGHTER);
	inv_add(KIND_TWIGS_FUEL); inv_add(KIND_FIRE_STARTER);
	camp_lit = false; camp_fuel = 0;
	cook_taught = campfire_taught = true;
#endif
#ifdef AUTOSTART_COOK /* debug: at the kitchen rock, fire lit with 24 h of fuel, food and seasoning in the bag */
	ui_start_reset(ui_start_count());
	scene1_done = scene2_done = scene4_done = cook_taught = campfire_taught = true;
	log_set_down(true);
	camp_lit = true; camp_fuel = 24 * 3600000u;
	pc.x = 1432.0f; pc.z = -235.0f; pc.yaw = atan2f(1431.1f - pc.x, -218.6f - pc.z); /* the rock's side away from the fire */
	ground_height(pc.x, pc.z, 40.0f, &pc.y);
	cam_yaw = pc.yaw + TWO_PI / 2;
	hobo_start(pc.x, pc.y, pc.z, pc.yaw);
	{ static const int give[] = { 284, 284, 284, 284, 285, 285, 300, 139, 139, 155, 150, 131, 128, 156 }; /* clams, salmon, seaweed, salt, fruit, vegetables, seeds */
	  for (unsigned i = 0; i < sizeof(give) / sizeof(give[0]); i++) inv_add(give[i]); }
	for (int i = 0; i < STAT_COUNT; i++) survival_add(i, -50.0f); /* room to see the dish fill them */
#endif
#ifdef AUTOSTART_SUITCASE /* debug: day 2 on the beach just outside EVBOX_106 (scene 0007), the raft's materials in the bag */
	ui_start_reset(ui_start_count());
	scene1_done = scene2_done = scene4_done = cook_taught = campfire_taught = true;
	log_set_down(true);
	camp_lit = true; camp_fuel = 24 * 3600000u;
	survival_sleep(); slept = true;
	pc.x = 1555.0f; pc.z = -395.0f; pc.yaw = atan2f(1593.7f - pc.x, -395.8f - pc.z);
	ground_height(pc.x, pc.z, 80.0f, &pc.y);
	cam_yaw = pc.yaw + TWO_PI / 2;
	hobo_start(pc.x, pc.y, pc.z, pc.yaw);
	{ static const int give[] = { 66, 66, 69, 73, 73, 73, 73 }; /* both raft stages' materials */
	  for (unsigned i = 0; i < sizeof(give) / sizeof(give[0]); i++) inv_add(give[i]); }
#endif
#if defined(AUTOSTART_CROSS) || defined(AUTOSTART_LAND) /* debug: straight into the sea crossing / the landing after it */
	ui_start_reset(ui_start_count());
	scene1_done = scene2_done = scene4_done = scene7_done = cook_taught = campfire_taught = true;
	log_set_down(true);
	survival_sleep(); slept = true; raft_stage = 2;
	pc.x = 1555.0f; pc.z = -395.0f; pc.yaw = atan2f(1593.7f - pc.x, -395.8f - pc.z);
	ground_height(pc.x, pc.z, 80.0f, &pc.y);
	cam_yaw = pc.yaw + TWO_PI / 2;
	hobo_start(pc.x, pc.y, pc.z, pc.yaw);
#ifdef AUTOSTART_CROSS
	if (cross_start()) ui_start_cross();
#else
	xf_to = XF_LAND;
#endif
#endif
#ifdef AUTOSTART_EV4 /* debug: skip the start, stand in story box EVBOX_103 (scene 0004 fires) */
	ui_start_reset(ui_start_count());
	scene1_done = scene2_done = true;
	pc.x = 1104.0f; pc.z = -353.5f;
	ground_height(pc.x, pc.z, 200.0f, &pc.y);
	hobo_start(pc.x, pc.y, pc.z, pc.yaw);
#endif
#ifdef AUTOSTART_LOG /* debug: skip the start and scenes, stand on the cliff top just behind the pushable log */
	ui_start_reset(ui_start_count());
	scene1_done = scene2_done = true;
	{
		float c[3], best = 1e9f;
		log_center(c);
		for (int k = 2; k < 4; k++) { /* the long side whose ground is level with the log (the other drops off the cliff) */
			float ox = k == 0 ? 14.0f : k == 1 ? -14.0f : 0.0f, oz = k == 2 ? 16.0f : k == 3 ? -16.0f : 0.0f, y;
			if (!ground_height(c[0] + ox, c[2] + oz, c[1] + 30.0f, &y) || fabsf(y - c[1]) > best) continue;
			best = fabsf(y - c[1]); pc.x = c[0] + ox; pc.z = c[2] + oz; pc.y = y;
		}
		pc.yaw = atan2f(c[0] - pc.x, c[2] - pc.z);
		cam_yaw = pc.yaw + TWO_PI / 2;
		hobo_start(pc.x, pc.y, pc.z, pc.yaw);
	}
#endif
#ifdef AUTOSTART_SHORE /* debug: at the spawn facing the shore, no tutorials or scenes (wave checks) */
	ui_start_reset(ui_start_count());
	scene1_done = scene2_done = true;
#endif
#ifdef AUTOSTART_DIG /* debug: no tutorials or scenes, standing at the first dig spot */
	ui_start_reset(ui_start_count());
	scene1_done = scene2_done = true;
	{ extern void dig_debug_pos(float *x, float *z); dig_debug_pos(&pc.x, &pc.z); ground_height(pc.x, pc.z, pc.y + 200.0f, &pc.y); }
#endif
#ifdef AUTOSTART_LOADGAME /* debug: start by loading the save */
	game_load(0);
#endif
#ifdef AUTOSTART_NEAR_ITEM /* debug: skip the start messages and stand next to the beach water bottle (26, -2) */
	ui_start_reset(ui_start_count());
	pc.x = 32.0f; pc.z = -2.0f;
	ground_height(pc.x, pc.z, pc.y + 50.0f, &pc.y);
#endif
#ifdef AUTOSTART_TURN /* debug: turn Aidan and the camera by this many degrees */
	pc.yaw += AUTOSTART_TURN * (TWO_PI / 360.0f);
	cam_yaw = pc.yaw + TWO_PI / 2;
#endif
#endif
#ifdef AUTOSTART_SCENE /* debug only: make EXTRA_CFLAGS='-DAUTOSTART_SCENE=2 -DAUTOSTART_T=4.3f' jumps to opening[2] at 4.3 s */
	scene_idx = AUTOSTART_SCENE;
	settings.subtitles = 1; /* debug view only; not saved */
	sound_stop(23);
	if (scene_load(opening[scene_idx])) {
		st = ST_SCENE;
		for (int i = 0; i < (int)(AUTOSTART_T * 30.0f); i++) scene_update(1.0f / 30.0f);
	}
#endif
	u64 last_ms = osGetTime();
	while (aptMainLoop()) {
		hidScanInput();
		/* Cutscenes run on the wall clock: their voice clips play on the DSP in real time, so a slow frame must not
		 * slow the timeline (the Wii holds a fixed 1/30 s step because it never drops frames). Clamped for loads. */
		u64 now_ms = osGetTime();
		float real_dt = (now_ms - last_ms) / 1000.0f;
		last_ms = now_ms;
		if (real_dt > 0.1f) real_dt = 1.0f / 30.0f; /* a load or pause just happened: don't jump the timeline */
		u32 down = hidKeysDown(), held = hidKeysHeld();

		if (st == ST_TITLE) {
			int m = -1;
			if (loading) { /* the Load list owns the input; the title scene and music carry on under it */
				int r = pause_update(down);
				if (r) { loading = false; menu_list(false); } /* backed out: the menu fades back in */
				if (r == PAUSE_LOAD) { menu_quiet(); menu_list(false); game_load(pause_load_slot()); st = ST_GAME; xfade = 1.0f; } /* fade in to play */
				menu_update(0, 1.0f / 30.0f);
				down = 0;
			} else m = menu_update(down, 1.0f / 30.0f);
			if (m == MENU_LOAD) loading = pause_open_load(); /* the slot list (Load / Survival) */
			if (m == 0) { scene_idx = 0; intro_fade = 1.0f; st = scene_load(opening[0]) ? ST_SCENE : ST_GAME; if (st == ST_GAME) game_start(); }
			if (down & KEY_START) break;
		} else if (st == ST_SCENE) {
			if (scene_ingame || !strcmp(opening[scene_idx], "0000")) amb_keep(AMB_SCENE_VOL); /* the beach scenes */
			/* START skips the current scene (3DS convenience; the Wii skip input is not ported yet) */
			if (!scene_ingame && skip_pressed(down)) { scene_unload(); game_start(); st = ST_GAME; } /* 3DS: skip the whole opening */
			else if (scene_ingame && (down & KEY_SELECT) && !xf_to) { scene_skip_to_end(); xf_to = -1; } /* debug for now: SELECT skips an in-game scene */
#ifdef AUTOSTART_FREEZE
			else if (!scene_update(0.0f)) {
#else
			else if (xf_to < 0) { /* in-game scene over: fade to black on its last frame */
				xfade += 1.0f / (30.0f * XFADE_SECONDS);
				if (xfade >= 1.0f) { xfade = 1.0f; xf_to = 0; if (scene_finish()) st = ST_GAME; }
			}
			else if (!scene_update(real_dt)) {
#endif
				if (scene_ingame) xf_to = -1;
				else if (++scene_idx < OPENING_COUNT && scene_load(opening[scene_idx])) {}
				else { scene_unload(); game_start(); st = ST_GAME; }
			}
		} else if (xf_to > 0) { /* fading out of play into an in-game scene */
			xfade += 1.0f / (30.0f * XFADE_SECONDS);
			if (xfade >= 1.0f) {
				static const char *const id[] = { "", "0001", "0002", "", "0004", "0005", "0006", "0007", "0008", "0009", "0010" };
				xfade = 1.0f;
				if (xf_to == XF_SLEEP) { /* FUN_8002baf0: the night passes, the fire burns its fuel, a new day (weather roll) */
					u32 ms = survival_sleep(); dbg_phase = "sleep";
					camp_fuel = camp_fuel > ms ? camp_fuel - ms : 0;
					if (!camp_fuel) camp_lit = false;
					slept = true;
					rain_tick();
				}
				else if (xf_to == XF_LAND) {
					area_load(4);
					spawn_here(); hobo_start(pc.x, pc.y, pc.z, pc.yaw);
					if (scene_load("0400")) { scene_ingame = XF_LAND; st = ST_SCENE; }
				}
				else if (xf_to == XF_EAT && scene_load(eat_scene)) { scene_ingame = XF_EAT; st = ST_SCENE; }
				else if (xf_to < 11 && *id[xf_to] && scene_load(id[xf_to])) { scene_ingame = xf_to; st = ST_SCENE; dbg_phase = id[xf_to]; }
				xf_to = 0;
			}
		} else {
			if (paused) { /* the world is frozen while the pause menu is up */
#ifdef AUTOSTART_CAMP
				{ static int k; if (++k % 45 == 0) down |= KEY_A; }
#endif
				int r = pause_update(down);
				if (r) paused = false;
				if (r) { int t = pause_fire_request(); if (t >= 0) { fire_start(t); dbg_phase = "fire minigame"; } dbg_phase = t >= 0 ? dbg_phase : "menu closed"; } /* Kindling chose a Fire Starter */
				if (r && pause_raft_request() && carp_start(raft_stage)) { ui_start_carp(); dbg_phase = "carpentry"; }
				if (r) { /* Cook: Cutting Board (Cook00); the other methods' minigames are not ported yet */
					int m, dish = pause_cook_request(cook_k, &cook_n, &m);
					if (dish >= 0 && m == 0 && cook00_start(cook_k, cook_n, dish)) { cooking_dish = dish; ui_start_cut(); dbg_phase = "cutting board"; }
					else if (dish >= 0 && m == 1 && cook01_start(cook_k, cook_n, dish)) { cooking_dish = dish; ui_start_grill(); dbg_phase = "grilling"; }
					else if (dish >= 0) dbg_phase = item_name(dish);
				}
				if (r == PAUSE_QUIT) { sound_stop(CH_AMB_BEACH); sound_stop(CH_AMB_WAVES); ui_sand_tint(0xffffffff); menu_start(); st = ST_TITLE; }
			} else {
				u32 before = survival_time_ms();
				float px0 = pc.x, pz0 = pc.z;
				game_update(down, held);
				bush_update(pc.x, pc.z, pc.x - px0, pc.z - pz0); /* walked-through bushes rustle */
				rain_tick();
				u32 now = survival_time_ms(), el = now >= before ? now - before : now + 86400000u - before;
				if (camp_lit) { camp_fuel = camp_fuel > el ? camp_fuel - el : 0; if (!camp_fuel) camp_lit = false; } /* FUN_800c9ca4 */
				lucy_update(pc.x, pc.z);
				exits_update();
				float wx = pc.x - spawn_x, wz = pc.z - spawn_z;
				(void)wx; (void)wz;
				/* chapter 0 steps (FUN_8018cab4): 1 = scene 0001 in EVBOX 104 (around the start), 4 = 0004 in EVBOX 103 */
				if (!scene1_done && !ui_start_reading() && in_evbox(104, pc.x, pc.y, pc.z)) { scene1_done = true; want_scene = 1; }
				if (!scene4_done && !ui_start_reading() && in_evbox(103, pc.x, pc.y, pc.z)) { scene4_done = true; want_scene = 4; }
				if (!scene7_done && slept && !ui_start_reading() &&
				    (in_evbox(106, pc.x, pc.y, pc.z) || camp_near_raft(pc.x, pc.z, FIRE_REACH))) want_scene = 7; /* its hull fills most of the box */
				/* camp tutorials the first time Aidan reaches the kitchen area / the campfire (reference video 26:20) */
				if (log_is_down() && !ui_start_reading() && !paused) {
					if (!cook_taught && near_kitchen_at(pc.x, pc.y, pc.z)) { cook_taught = true; ui_start_cook(); }
					else if (!campfire_taught && near_fire_at(pc.x, pc.y, pc.z)) { campfire_taught = true; ui_start_campfire(); }
				}
				if (scene5_pending) { /* the log scene starts on the beach: wait until Aidan is down there too */
					float lc[3];
					log_center(lc);
					float dx = pc.x - lc[0], dz = pc.z - lc[2];
					/* user: out on the beach, a few steps from the log, so dropping onto it can be tried first */
					if (pc.y < lc[1] - 12.0f && !climb_active() && dx * dx + dz * dz > SCENE5_AWAY * SCENE5_AWAY) { scene5_pending = false; want_scene = 5; }
				}
				if (want_scene == 10 && !xf_to) { /* the log is over the edge: the step jumps the clock 4 h and cuts to 0010 */
					want_scene = 0;
					camp_fuel_add(4); /* FUN_800ca758(fire manager, 4 h, fire 0): fuel for the fire lit in 0006 */
					if (scene_load("0010")) { scene_ingame = 10; st = ST_SCENE; }
					else log_set_down(true);
				}
				if (want_scene && !ui_start_reading() && pick_t < 0.0f && !xf_to) { xf_to = want_scene; want_scene = 0; }
				if ((down & KEY_START) && !minigame() && !sh.on) { paused = pause_open(); dbg_phase = "menu (START)"; } /* 3DS: START = the Wii pause button */
				menu_pressed = -1;
				if (held & KEY_TOUCH) {
					touchPosition tp;
					hidTouchRead(&tp);
					menu_pressed = !minigame() && !sh.on ? hud_button_hit(tp.px, tp.py) : -1; /* minigames own the touch screen */
					if ((down & KEY_TOUCH) && menu_pressed >= 0 && !ui_start_reading()) {
						static bool (*const open[4])(void) = { pause_open_items, pause_open_make, pause_open_save, pause_open };
						paused = open[menu_pressed](); dbg_phase = "menu (touch)";
					}
				}
			}
		}

		if (!xf_to && xfade > 0.0f) xfade -= 1.0f / (30.0f * XFADE_SECONDS);
		for (; item_day < survival_day(); item_day++) items_new_day();
		if (area_ix) camp_set(false, false, false, -1);
		else camp_set(scene4_done, log_is_down(), camp_lit, scene_ingame == 7 || scene_ingame == 9 ? -1 : raft_stage); /* these scenes bring their own */ /* the camp pieces by story step (camp.c) */
		audio_update();
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		if (st == ST_TITLE) {
			menu_draw(top, bottom);
			if (loading) { pause_set_fade(menu_list_k()); C2D_SceneBegin(top); pause_draw(); } /* fading in over the title's island */
		}
		else if (st == ST_SCENE) scene_frame(scene_ingame || strcmp(opening[scene_idx], "0000") == 0);
		else game_draw();
		if (xfade > 0.0f && st != ST_TITLE) {
			C2D_SceneBegin(top);
			C2D_DrawRectSolid(0, 0, 0.995f, 400, 240, C2D_Color32(0, 0, 0, (u8)(255 * (xfade > 1.0f ? 1.0f : xfade))));
		}
#ifdef DEBUG_HUD /* make EXTRA_CFLAGS=-DDEBUG_HUD: CPU/GPU ms of the previous frame, top-left of the touch screen */
		{
			static C2D_TextBuf dbuf;
			if (!dbuf) dbuf = C2D_TextBufNew(64);
			char line[64];
			snprintf(line, sizeof(line), "cpu %.1f gpu %.1f t %.0f", C3D_GetProcessingTime(), C3D_GetDrawingTime(), osGetTime() / 1000.0);
			C2D_TextBufClear(dbuf);
			C2D_Text dt;
			C2D_TextParse(&dt, dbuf, line);
			C2D_SceneBegin(bottom);
			C2D_DrawRectSolid(0, 0, 0.95f, 200, 16, C2D_Color32(0, 0, 0, 200));
			C2D_DrawText(&dt, C2D_WithColor, 2, 1, 0.96f, 0.5f, 0.5f, C2D_Color32(0, 255, 0, 255));
		}
#endif
		C3D_FrameEnd(0);
	}

	audio_exit();
	C2D_Fini();
	C3D_Fini();
	romfsExit();
	gfxExit();
	return 0;
}
