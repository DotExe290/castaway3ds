#pragma once
#include <3ds.h>
#include <citro3d.h>
#include <citro2d.h>
#include <stdint.h>
#include <stdbool.h>

/* Vertex layout written by tools/zmb.py (static) and by the CPU skinner: pos, uv, normal, rgba. */
typedef struct { float pos[3], uv[2], nrm[3]; u8 rgba[4]; } Vertex;

typedef struct { u32 tex, first, count; u8 dif[4], amb[4]; } Batch;

typedef struct {
	int nbatch, ntex;
	Batch *batch;
	C3D_Tex *tex;
	bool *tex_ok;
	Vertex *vbo;           /* linearAlloc */
	u16 *idx;              /* linearAlloc, NULL for non-indexed meshes */
	C3D_BufInfo buf;
	float (*box)[6];       /* per-batch bounds (min xyz, max xyz) from <mesh>.box, NULL = never culled */
} Mesh;

/* render.c */
void render_init(void);
void render_begin3d(const C3D_Mtx *proj);
void render_mesh(const Mesh *m, const C3D_Mtx *modelview);
void render_set_alpha(float a);
void render_set_light(const float rgb[3]);
void render_set_uvofs(const float (*ofs)[2], int n);
void light_mix(int light, const float w[4], float out[3]);
bool render_texanim_load(const char *path);
void render_texanim(u64 ms, bool on);
bool mesh_load_static(Mesh *m, const char *path, const char *tex_prefix);
bool mesh_load_textures(Mesh *m, const char *tex_prefix, int ntex);
void mesh_free(Mesh *m);
void *read_file(const char *path, size_t *size);

/* skin.c */
typedef struct { float m[3][4]; } Mtx34;
void mtx_mul(Mtx34 *o, const Mtx34 *a, const Mtx34 *b);
void mtx_quat(Mtx34 *o, const float q[4]);
void quat_slerp(float o[4], const float a[4], const float b[4], float t);
#define SKIN_MAX_FRAMES 32 /* tools/zmb.py */
typedef struct Skel Skel;
typedef struct { int mode, entry; float timer[2], period[2], delay[2]; const u8 *seq[2]; int count[2], frame[2]; } Expr;
void expr_reset(Expr *e);
void expr_update(Expr *e, const u8 *entries, int n, float t, float dt);
void skel_set_expression(Skel *s, int eye, int mouth);
void skel_set_cull_box(Skel *s, float pad); /* static-pose model: skip it when off screen */
void skel_tex_anim(Skel *s, float t);
bool sky_load(void);
int area_now(void); /* index of the area Aidan is in: 0 Aidan's Island, 4 Rocky Shoreline (0x802afa50) */
const char *area_file(const char *suffix); /* "romfs:/stage/areaNN<suffix>" of that area; valid until the call after next */
bool sea_load(void);
void climb_boxes_load(void);
void hud_area(void);
/* bush.c: walk-through bushes that rustle */
bool bush_load(void);
void bush_update(float x, float z, float dx, float dz);
void bush_draw(const C3D_Mtx *view);
/* camp.c */
bool camp_load(void);
void camp_set(bool rock, bool camp, bool lit, int raft);
bool camp_near_raft(float x, float z, float reach); /* up against the suitcase / raft */
void camp_push(float *x, float *z, float y, float r);
bool camp_near_fire(float x, float z, float reach); /* up against the pit from any side */
bool camp_near_rock(float x, float z, float reach); /* up against the kitchen rock */
void camp_draw(const C3D_Mtx *view);
void sky_set_rain(bool r);
/* rain.c */
void rain_set(bool r);
bool rain_on(void);
void rain_sound(void);
void rain_tick(void);
void rain_draw(void);
void sky_draw(const C3D_Mtx *view, float ex, float ey, float ez, const float weight[4]);
/* survival.c */
/* stat order at gamedata+0x9c08: 0 hydration (water +50 via FUN_8006e6bc), 1 fullness (food row field 8),
 * 2 stamina (largest activity factors, 0x802c1c70 column 2; Yellow Medicine +50), 3 strength (Red Medicine +50) */
enum { STAT_HYDRATION, STAT_FULLNESS, STAT_STAMINA, STAT_STRENGTH, STAT_COUNT };
void survival_start(void);
void survival_tick(void);
void survival_sprint(bool on); /* 3DS ZR sprint: heavier activity drain */
float survival_stat(int i);
size_t survival_state(void *out); /* raw state for the save file; returns its size */
void survival_restore(const void *in);
void survival_add(int i, float v);
u32 survival_time_ms(void);
int survival_day(void);
u32 survival_sleep(void); /* to 06:00 next day, night stats; returns game ms slept */
void survival_sky_weights(float w[4]);
/* sunshadow.c */
bool sunshadow_load(void);
void sunshadow_draw(const C3D_Mtx *view, const float sky_w[4]);
/* hobo.c */
bool hobo_load(void);
void hobo_start(float px, float py, float pz, float pyaw);
void hobo_place(float x, float y, float z, float yaw); /* exactly there (after a scene) */
bool hobo_update(float px, float pz); /* true = knocked a coconut loose this frame */
void hobo_pos(float out[3]);
void hobo_draw(const C3D_Mtx *view, const Skel *aidan, float ax, float ay, float az, float ayaw); /* riding: on Aidan's back bone */
bool hobo_riding(void);
/* items.c */
bool items_load(void);
void items_area(int n);
void items_reset(void);
enum { ITEM_EV_NONE, ITEM_EV_PICK, ITEM_EV_FULL, ITEM_EV_SHAKE, ITEM_EV_LAND };
int items_update(float px, float py, float pz, bool act, int *event);
enum { ITEM_ACT_NONE, ITEM_ACT_PICK, ITEM_ACT_SHAKE };
int items_action(float px, float py, float pz);
int items_shake_kind(float px, float py, float pz);
int items_aim(float ex, float ey, float ez, float dx, float dy, float dz, float cos_max, float range);
void items_hung_pos(int i, float out[3]);
bool items_still_hung(int i);
void items_knock(int i);
bool hobo_fetch(int item);   /* send Hobo up the palm holding hung item 'item' */
bool hobo_busy(void);
/* fire.c: fire starting minigame (CMiniGameHiokosi); tool 0 Fire Starter, 1 Fire Starter + */
enum { FIRE_EV_NONE, FIRE_EV_LIT, FIRE_EV_QUIT };
bool fire_start(int tool);
bool fire_active(void);
int fire_update(u32 down, u32 held);
void fire_draw(void);
void fire_draw3d(C3D_RenderTarget *target); /* before the C2D overlay */
enum { DIG_EV_NONE, DIG_EV_TAKEN, DIG_EV_FULL, DIG_EV_DONE, DIG_EV_DONE_TAKEN };
bool dig_load(void);
void dig_reset(void);
size_t dig_state(void *out);
void dig_restore(const void *in);
bool dig_active(void);
int dig_near(float px, float pz);
bool dig_start(int i);
int dig_update(u32 down, u32 held);
void dig_draw(void);
void dig_draw_world(const C3D_Mtx *view);
bool log_load(void);
bool log_is_down(void);
void log_set_down(bool d);
void log_center(float out[3]);
void log_draw(const C3D_Mtx *view);
bool log_ground(float x, float z, float from_y, float *y);
bool log_cut(float x, float z, float out[6]);
void log_set_frame(float f);
float log_frame(void);
void log_offset(float out[3]);
void hud_aim_draw(const char *label, float hx, float hy); /* first person: hand cursor + pointing label at the view centre */ /* item hung on the tree A would shake, or -1 */
void hud_context_draw(int icon, bool mash);
void hud_shake_draw(float sway, float progress, int trunk); /* touch-screen tree-shaking minigame */ /* mash: the A presses in and out (keep pressing A) */ /* top screen: A + context icon (CTX_*) for what A does */
enum { CTX_NONE, CTX_HAND, CTX_PALM, CTX_HOBO, CTX_CLIMB, CTX_SLEEP, CTX_FIRE, CTX_COOK, CTX_BUILD, CTX_RAFT }; /* romfs:/ui/ctx.t3x (convert.py CONTEXT_ICONS) */
/* climb.c */
typedef struct Anim Anim;
enum { CLIMB_NONE, CLIMB_UP, CLIMB_DOWN };
bool climb_load(Skel *player);
int climb_action(float px, float py, float pz, float yaw);
bool climb_active(void);
bool climb_dropping(void); /* a ledge / wall drop is playing */
int climb_cam_lock(void);
void climb_cam_offset(float o[3]);
int climb_press(float px, float py, float pz, float yaw);
bool climb_update(float *x, float *y, float *z, float *yaw, const Anim **anim, float *t); /* kind picked up or -1; event = what happened */
void items_draw(const C3D_Mtx *view);
const char *item_name(int kind);
int inv_count(void);
int inv_kind(int i);
int inv_amount(int i);
int inv_capacity(void);
bool inv_add(int kind);
int inv_total(int kind);
bool inv_take(int kind);
int make_tabs(void);
int make_tab_count(int t);
int make_tab_recipe(int t, int i);
int recipe_result(int r);
int recipe_ingredients(int r, int out[5]);
bool recipe_possible(int r);
bool recipe_make(int r);
size_t items_state(void *out);
size_t items_state_far(void *out); /* the item states of the other areas, after the v1 save data */
void items_restore_far(const void *in);
void items_restore(const void *in);
/* main.c: save / load the running game (sdmc:/3ds/castaway3ds/save.bin) */
#define SAVE_SLOTS 10
bool game_delete(int slot);
bool game_save(int slot); /* slot 1..SAVE_SLOTS */
bool game_slot_info(int slot, u32 *ms, int *day, float st[4]);
int game_save_slot(void); /* last saved / loaded slot */
bool game_save_exists(void);
int item_use(int slot); /* eat / drink the item in a bag slot: 1 done, 0 not edible raw, 2 empty bottle */
/* pause.c */
bool pause_load(void);
void pause_hud_info(float lx, float ly, float dx, float dy); /* touch screen: location plate at (lx, ly), Day / time at (dx, dy) */
void pause_hud_tab(int t, float cx, float y, bool pressed); /* touch screen: button t (0 Items, 1 Make, 2 Save, 3 Menu) art centred at cx */
bool pause_open(void); /* loads the menu art; false if it could not */
bool pause_open_items(void); /* same, straight to the Items page */
bool pause_open_make(void);  /* ... the Make Tools categories */
bool pause_open_save(void);  /* ... the menu with Save selected */
enum { PAUSE_OPEN, PAUSE_CLOSED, PAUSE_QUIT, PAUSE_LOAD };
int pause_update(u32 down); /* PAUSE_OPEN while up */
bool pause_open_load(void);   /* title screen Load: the save list in load mode */
int pause_load_slot(void);
void pause_set_fade(float a); /* overall alpha of the pause art (the title's Load list fading in) */    /* after PAUSE_LOAD: the slot to load (1..) */
bool pause_open_fire(void);   /* the Kindling menu (CysPauseFire), opened at the campfire */
int pause_fire_request(void); /* after it closes: fire-starting minigame to start (0 / 1), else -1 */
bool pause_open_cook(void);   /* Cooking (CysPauseMakeCookMethod -> CysPauseMakeCook), A at the kitchen rock */
int pause_cook_request(int kinds[5], int *n, int *method); /* after it closes: the dish chosen with Cook, else -1 */
/* cook.c */
bool cook_load(void);
int item_category(int kind);
bool cook_can_add(int m, int kind, const int *chosen, int n);
int cook_dish(int m, const int *kinds, int n);
void cook_dish_values(int dish, const int *kinds, int n, int stars, int *full, int *drink);
void cook_selftest(void);
/* cook00.c: Cutting Board minigame */
enum { COOK_EV_NONE, COOK_EV_DONE };
bool cook00_start(const int *kinds, int n, int dish_kind);
bool cook00_active(void);
int cook00_update(u32 down, u32 held);
int cook00_stars(void);
void cook00_draw3d(C3D_RenderTarget *target);
void cook00_draw(void);
void ui_start_cut(void);
/* cook01.c: Grilling minigame; ends in cook00.c's result plate */
bool cook01_start(const int *kinds, int n, int dish_kind);
bool cook01_active(void);
void cook01_update(u32 down, u32 held);
void cook01_draw3d(C3D_RenderTarget *target);
void cook01_draw(void);
void time_bar_draw(C2D_SpriteSheet s, float left); /* cook01.c: the Time bar, left 0..1 */
void ui_start_grill(void);
/* carp.c: building minigame (one stage of the suitcase raft) */
enum { CARP_EV_NONE, CARP_EV_DONE, CARP_EV_FAIL };
bool carp_start(int stage);
bool carp_active(void);
int carp_update(u32 held);
void carp_draw3d(C3D_RenderTarget *target);
void carp_draw(void);
enum { CROSS_EV_NONE, CROSS_EV_DONE, CROSS_EV_FAIL };
bool cross_start(void); /* the sea crossing on the raft */
bool cross_active(void);
int cross_update(u32 held);
void cross_draw3d(C3D_RenderTarget *target);
void cross_draw(void);
void ui_start_cross(void);
void lucy_area(int n);
void lucy_update(float px, float pz);
void lucy_draw(const C3D_Mtx *view);
bool lucy_pos(float out[3]);
void ui_start_carp(void);
bool pause_raft_request(void);        /* after pause_open_raft closed: build? */
void raft_use_materials(int stage);
void survival_pass(u32 minutes);      /* the clock and the stats go on this long */
void ui_start_raft(void);
bool pause_open_raft(int stage); /* building project: the suitcase raft's materials */
void items_new_day(void);
void item_food_sum(const int *kinds, int n, int *drink, int *full);
/* main.c: the camp fire for the Kindling menu */
enum { KINDLE_NO, KINDLE_FUEL, KINDLE_LIT, KINDLE_DRILL, KINDLE_BOW, KINDLE_FULL };
int camp_kindle(int kind);
int camp_hours(void);
void pause_draw(void);
void pause_debug_screen(int s);
/* hud.c */
bool hud_load(void);
void hud_draw(float px, float pz, float yaw, const float *lucy); /* lucy: her stats once she has joined, else NULL */
int hud_button_hit(int x, int y); /* 0 Items, 1 Make, 2 Save, 3 Menu, -1 */
void hud_buttons(int pressed);
bool hud_guard_ok(void); /* DEBUG_GUARD: the aim-label text is still intact */
void hud_badge_draw(bool first_person, bool pressed);
void hud_sprint_draw(bool pressed); /* top-right ZR sprint tab */
void ui_window_box(float x, float y, float w, float h, float depth);
void sea_draw(const C3D_Mtx *view);
bool skel_bone_pos(const Skel *s, const char *name, float out[3]);
typedef struct Anim Anim;
Skel *skel_load(const char *path, const char *tex_prefix);
Anim *anim_load(const char *path);
float anim_length(const Anim *a);
void skel_pose(Skel *s, const Anim *a, float t, bool loop);
void skel_crossfade(Skel *s, int frames);
bool skel_bone_world(const Skel *s, int b, Mtx34 *out);
const Mesh *skel_mesh(const Skel *s);
void skel_free(Skel *s);
void anim_free(Anim *a);

/* audio.c */
typedef struct Sound Sound;
bool audio_init(void);
void audio_exit(void);
bool audio_available(void);
void audio_update(void);
Sound *sound_load(const char *path);
void sound_play(const Sound *s, int channel, bool loop, float volume);
void sound_stop(int channel);
bool sound_active(int channel);
float sound_seconds(const Sound *s); /* length of one pass */
void sound_volume(int channel, float volume);
void sound_free(Sound *s);
void cook_result_open(int dish_kind, int stars, Sound *music); /* cook00.c: the result plate for the other cooking minigames */

/* collision.c */
bool ground_load(const char *path);
bool ground_height(float x, float z, float from_y, float *out_y);
u32 ground_attr(float x, float z, float from_y); /* COL_base surface code (beach sand 9, grass 4, ...), 0 if none */
bool objcol_load(const char *path);
bool objcol_nearest(float x, float z, float max_d, float out[5]); /* {x, z, y_min, y_max, radius} */
void objcol_push(float *x, float *z, float y, float r);

/* menu.c */
bool menu_load(void);
void ui_sound(int id); /* 0 confirm, 1 back, 2 move, 3 locked (UI ids of the cursor handler 0x8002fc38) */
void menu_start(void);
void menu_list(bool on);   /* the Load list is up over the title */
void menu_quiet(void);     /* title music / ambience off */
float menu_list_k(void);   /* 0 title .. 1 list (cross-fade) */
int menu_update(u32 down, float dt); /* chosen entry when done: 0 Survivor Mode, MENU_LOAD, else -1 */
enum { MENU_LOAD = 4 };
void menu_draw(C3D_RenderTarget *top, C3D_RenderTarget *bottom);

/* scene.c */
bool scene_load(const char *id);
void scene_unload(void); /* frees the scene's models (call when play resumes: the pause art needs the memory) */
bool scene_update(float dt);
void scene_set_extra(void (*fn)(const C3D_Mtx *view)); /* draw game objects with the stage */
void scene_set_sky(const float w[4]); /* time-of-day sky weights for in-game scenes */
bool scene_actor_pos(int kind, float out[3], float *yaw);
void scene_skip_to_end(void); /* debug: to the last frame of the last cut */ /* character kind 0 Aidan / 2 Hobo in the current cut */
void scene_draw(C3D_RenderTarget *top, const Mesh *stage, const Mesh *objs); /* objs: placed trees and shadows, may be NULL */
const char *scene_subtitle(void);
int scene_subtitle_speaker(void);

/* settings.c */
typedef struct { u32 magic, version; u8 cam_sens, invert_x, volume, subtitles; } Settings;
extern Settings settings;
void settings_load(void);
void settings_save(void);
void settings_apply(void);

/* ui.c */
bool ui_load(void);
void ui_sand(float w, float h);
void ui_bar(float x, float y, float w, float h, bool selected);
void ui_panel(float x, float y, float w, float h, float depth);
void ui_dialog(const char *text, float x, float y, int speaker); /* 320 px wide banner at (x, y) */
void ui_note(const char *text, float x, float y);
void ui_sand_tint(u32 rgba);
const C2D_ImageTint *ui_sand_tint_get(C2D_ImageTint *t);
void ui_dialog_fit(const char *full);
const char *ui_tree_tutorial(void); /* romfs:/ui/tut_tree.txt */ /* same banner, text centred */
enum { MSG_BAG_FULL, MSG_CANT_EAT, MSG_EMPTY, MSG_TOO_COLD, MSG_GATHER, MSG_ALMOST, MSG_RAFT_DONE, MSG_NO_GOOD, MSG_FOLLOW, MSG_COUNT }; /* romfs:/ui/msgs.txt, TextLink section 1 */
void ui_say(int msg);
void ui_say_text(const char *t);
int ui_start_count(void);          /* romfs:/ui/start.txt: got-bag, got-lighter, first tutorials */
const char *ui_start_line(int i);
bool ui_win_load(void);             /* tutorial window / got-item banner art (romfs:/ui/win.t3x) */
void ui_start_reset(int msg);       /* show start message msg next (ui_start_count() = none) */
bool ui_start_reading(void);
void ui_start_tree(void);
void ui_start_zl(void);
void ui_start_push(void);
void ui_start_sleep(void);
void ui_start_cook(void);
void ui_start_campfire(void);
void ui_start_dig(void);            /* the digging tutorial (first dig) */           /* the pushing tutorial (first push) */             /* the first-person / Hobo tutorial (after scene 0002) */           /* the tree-shaking tutorial window (after scene 0001) */
bool ui_start_update(bool a_pressed);
void ui_start_draw(void);
void ui_tutorial(const char *text);
void ui_say_draw(void); /* top screen */
/* font.c: the game's own text font */
bool font_load(void);
float font_width(const char *s, float scale);
float font_height(float scale);
void font_draw(const char *s, float x, float y, float depth, float scale, u32 color);
