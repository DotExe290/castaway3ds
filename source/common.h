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
} Mesh;

/* render.c */
void render_init(void);
void render_begin3d(const C3D_Mtx *proj);
void render_mesh(const Mesh *m, const C3D_Mtx *modelview);
bool mesh_load_static(Mesh *m, const char *path, const char *tex_prefix);
bool mesh_load_textures(Mesh *m, const char *tex_prefix, int ntex);
void mesh_free(Mesh *m);
void *read_file(const char *path, size_t *size);

/* skin.c */
typedef struct Skel Skel;
typedef struct Anim Anim;
Skel *skel_load(const char *path, const char *tex_prefix);
Anim *anim_load(const char *path);
float anim_length(const Anim *a);
void skel_pose(Skel *s, const Anim *a, float t, bool loop);
const Mesh *skel_mesh(const Skel *s);

/* audio.c */
typedef struct Sound Sound;
bool audio_init(void);
void audio_exit(void);
Sound *sound_load(const char *path);
void sound_play(const Sound *s, int channel);

/* collision.c */
bool ground_load(const char *path);
bool ground_height(float x, float z, float from_y, float *out_y);

/* menu.c */
bool menu_load(void);
void menu_start(void);
int menu_update(u32 down, float dt);
void menu_draw(C3D_RenderTarget *top, C3D_RenderTarget *bottom);
