#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "render_shbin.h"

static DVLB_s *vsh_dvlb;
static shaderProgram_s program;
static int uLoc_projection, uLoc_modelView, uLoc_material, uLoc_uvofs;
static const float (*uv_ofs)[2]; /* per-batch texture scroll for the next render_mesh calls (NULL = none) */
static int uv_n;
static C3D_AttrInfo attr;

void *read_file(const char *path, size_t *size)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	void *buf = malloc(n);
	if (buf && fread(buf, 1, n, f) != (size_t)n) { free(buf); buf = NULL; }
	fclose(f);
	if (size) *size = n;
	return buf;
}

void render_init(void)
{
	vsh_dvlb = DVLB_ParseFile((u32 *)render_shbin, render_shbin_size);
	shaderProgramInit(&program);
	shaderProgramSetVsh(&program, &vsh_dvlb->DVLE[0]);
	uLoc_projection = shaderInstanceGetUniformLocation(program.vertexShader, "projection");
	uLoc_modelView = shaderInstanceGetUniformLocation(program.vertexShader, "modelView");
	uLoc_material = shaderInstanceGetUniformLocation(program.vertexShader, "material");
	uLoc_uvofs = shaderInstanceGetUniformLocation(program.vertexShader, "uvofs");

	AttrInfo_Init(&attr);
	AttrInfo_AddLoader(&attr, 0, GPU_FLOAT, 3);         /* position */
	AttrInfo_AddLoader(&attr, 1, GPU_FLOAT, 2);         /* texcoord */
	AttrInfo_AddLoader(&attr, 2, GPU_FLOAT, 3);         /* normal */
	AttrInfo_AddLoader(&attr, 3, GPU_UNSIGNED_BYTE, 4); /* colour */
}

/* Re-binds our state each frame because citro2d shares the GPU context. */
static C3D_Mtx cur_proj; /* for frustum culling in render_mesh */

void render_begin3d(const C3D_Mtx *proj)
{
	cur_proj = *proj;
	C3D_BindProgram(&program);
	C3D_SetAttrInfo(&attr);
	C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL); /* equal passes: eye/mouth materials are coplanar decals drawn after the face */
	C3D_CullFace(GPU_CULL_NONE); /* shortcut: GX cull mode per material not ported yet; draws both faces */
	C3D_AlphaTest(true, GPU_GREATER, 0);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
	for (int i = 1; i < 6; i++) C3D_TexEnvInit(C3D_GetTexEnv(i));
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uLoc_projection, proj);
}

static float draw_alpha = 1.0f;
static float light_rgb[3] = { 1.0f, 1.0f, 1.0f };

/* Time-of-day light colour multiplied into every material (see light_mix); white = unlit as before. */
void render_set_light(const float rgb[3]) { light_rgb[0] = rgb[0]; light_rgb[1] = rgb[1]; light_rgb[2] = rgb[2]; }

/* Wii main.dol 0x800c8958: each of the three lights is the sky-weight blend (dawn / day / evening / night, the weights
 * FUN_800c8170 also gives the sky) of a per-light table, area mode 0 tables 0x802d6a48 / 0x802d6a78 / 0x802d6aa8
 * (pointer list 0x802f2dd0).
 * shortcut: light 0 on the island and light 1 on characters is unverified (the GX code that binds them is not traced). */
static const float light_tab[2][4][3] = {
	{ {0.63529f, 0.58824f, 0.81569f}, {1, 1, 1}, {1.0f, 0.74118f, 0.69020f}, {0.35294f, 0.43137f, 0.54902f} },
	{ {0.63529f, 0.58824f, 0.81569f}, {1, 1, 1}, {0.70588f, 0.54902f, 0.50980f}, {0.27451f, 0.35294f, 0.47059f} },
};
void light_mix(int light, const float w[4], float out[3])
{
	for (int c = 0; c < 3; c++) {
		out[c] = 0.0f;
		for (int k = 0; k < 4; k++) out[c] += w[k] * light_tab[light][k][c];
	}
}

/* Whole-draw alpha tint (sky crossfade weights). */
void render_set_alpha(float a) { draw_alpha = a; }

/* Stage texture flipbooks (romfs:/stage/area00.tanm, tools/convert.py; free-running like the Wii's FUN_801ccee8):
 * while enabled, batches drawn with a flipbook's first texture show its current frame instead. */
#define TEX_REMAP 64
static u16 remap[TEX_REMAP];
static bool remap_on;
static u8 *tanm;
static size_t tanm_n;

bool render_texanim_load(const char *path)
{
	free(tanm);
	tanm = read_file(path, &tanm_n);
	return tanm && tanm_n >= 8 && !memcmp(tanm, "CTAN", 4);
}

/* ms: a free-running clock; picks each flipbook's frame and enables the remap for the next render_mesh calls */
void render_texanim(u64 ms, bool on)
{
	remap_on = on && tanm;
	if (!remap_on) return;
	for (int i = 0; i < TEX_REMAP; i++) remap[i] = i;
	u32 n, tick = (u32)(ms * 60 / 1000);
	memcpy(&n, tanm + 4, 4);
	size_t o = 8;
	for (u32 k = 0; k < n && o + 4 <= tanm_n; k++) {
		u32 nf;
		memcpy(&nf, tanm + o, 4);
		if (o + 4 + nf * 8 > tanm_n || nf == 0) break;
		const u8 *fr = tanm + o + 4, *ks = fr + nf * 4;
		u32 first, last, t, f = 0;
		memcpy(&first, fr, 4); memcpy(&last, ks + (nf - 1) * 4, 4);
		t = last ? tick % last : 0;
		for (u32 i = 0; i < nf; i++) { u32 e; memcpy(&e, ks + i * 4, 4); if (t < e) { f = i; break; } }
		u32 tex; memcpy(&tex, fr + f * 4, 4);
		if (first < TEX_REMAP) remap[first] = tex;
		o += 4 + nf * 8;
	}
}

void render_set_uvofs(const float (*ofs)[2], int n) { uv_ofs = ofs; uv_n = n; }

/* True if the box (model space) lies wholly outside one side of the view (clip |x|, |y| <= w) or behind the eye.
 * The tilted 3DS projection only swaps x and y, so the symmetric test holds. */
static bool box_outside(const C3D_Mtx *pmv, const float b[6])
{
	int out[5] = { 0 };
	for (int i = 0; i < 8; i++) {
		C3D_FVec c = Mtx_MultiplyFVec4(pmv, FVec4_New(b[i & 1 ? 3 : 0], b[i & 2 ? 4 : 1], b[i & 4 ? 5 : 2], 1.0f));
		out[0] += c.x > c.w; out[1] += c.x < -c.w; out[2] += c.y > c.w; out[3] += c.y < -c.w; out[4] += c.w <= 0.0f;
	}
	for (int k = 0; k < 5; k++) if (out[k] == 8) return true;
	return false;
}

void render_mesh(const Mesh *m, const C3D_Mtx *modelview)
{
	C3D_Mtx pmv;
	if (m->box) Mtx_Multiply(&pmv, &cur_proj, modelview);
	C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, uLoc_modelView, modelview);
	C3D_SetBufInfo((C3D_BufInfo *)&m->buf);
	C3D_TexEnv *env = C3D_GetTexEnv(0);
	for (int i = 0; i < m->nbatch; i++) {
		const Batch *b = &m->batch[i];
		if (m->box && box_outside(&pmv, m->box[i])) continue; /* chunk off screen (tools/convert.py chunk_cmsh) */
		C3D_TexEnvInit(env);
		u32 tx = remap_on && b->tex < TEX_REMAP ? remap[b->tex] : b->tex;
		if (tx < (u32)m->ntex && m->tex_ok[tx]) {
			C3D_TexBind(0, &m->tex[tx]);
			C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
			C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);
		} else {
			C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
			C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
		}
		/* Alpha test per material (Wii main.dol: 0x801f462c): converter stores the "alpha > ref" threshold in amb[3]. */
		/* amb[3]: alpha-test threshold (even part) + additive flag (bit 0), tools/zmb.py from FUN_801f462c */
		u8 ref = b->amb[3] & 0xfe;
		bool add = b->amb[3] & 1;
		C3D_AlphaTest(true, GPU_GREATER, ref ? ref : 1); /* alpha 1 = transparent decal texel (convert.py) */
		if (add) {
			C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE, GPU_SRC_ALPHA, GPU_ONE);
			C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_COLOR);
		}
		/* Material diffuse, already rescaled 255/149 by the converter (CzanModel::Bind 0x801c4b7c). */
		C3D_FVUnifSet(GPU_VERTEX_SHADER, uLoc_uvofs, uv_ofs && i < uv_n ? uv_ofs[i][0] : 0.0f, uv_ofs && i < uv_n ? uv_ofs[i][1] : 0.0f, 0.0f, 0.0f);
		C3D_FVUnifSet(GPU_VERTEX_SHADER, uLoc_material, b->dif[0] / 255.0f * light_rgb[0], b->dif[1] / 255.0f * light_rgb[1], b->dif[2] / 255.0f * light_rgb[2], b->dif[3] / 255.0f * draw_alpha);
		if (m->idx) C3D_DrawElements(GPU_TRIANGLES, b->count, C3D_UNSIGNED_SHORT, m->idx + b->first);
		else C3D_DrawArrays(GPU_TRIANGLES, b->first, b->count);
		if (add) { /* back to render_begin3d's state */
			C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
			C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
		}
	}
	C3D_AlphaTest(true, GPU_GREATER, 0); /* leave the default for later 3D and citro2d passes */
}

bool mesh_load_textures(Mesh *m, const char *tex_prefix, int ntex)
{
	char path[128];
	m->ntex = ntex;
	m->tex = calloc(ntex, sizeof(C3D_Tex));
	m->tex_ok = calloc(ntex, sizeof(bool));
	for (int i = 0; i < ntex; i++) {
		snprintf(path, sizeof(path), "%s_%02d.t3x", tex_prefix, i);
		FILE *f = fopen(path, "rb");
		if (!f) continue;
		Tex3DS_Texture t = Tex3DS_TextureImportStdio(f, &m->tex[i], NULL, false);
		fclose(f);
		if (!t) continue;
		Tex3DS_TextureFree(t);
		C3D_TexSetFilter(&m->tex[i], GPU_LINEAR, GPU_LINEAR);
		C3D_TexSetWrap(&m->tex[i], GPU_REPEAT, GPU_REPEAT); /* GX default wrap for stage textures */
		m->tex_ok[i] = true;
	}
	return true;
}

/* CMSH from tools/zmb.py convert(): 'CMSH', u32 ver, ntex, nbatch; names[32]; batches; Vertex[]. */
bool mesh_load_static(Mesh *m, const char *path, const char *tex_prefix)
{
	char path_box[128];
	size_t size;
	u8 *d = read_file(path, &size);
	if (!d || memcmp(d, "CMSH", 4)) { free(d); return false; }
	u32 ntex, nbatch;
	memcpy(&ntex, d + 8, 4);
	memcpy(&nbatch, d + 12, 4);
	size_t boff = 16 + ntex * 32, voff = boff + nbatch * sizeof(Batch);
	memset(m, 0, sizeof(*m));
	m->nbatch = nbatch;
	m->batch = malloc(nbatch * sizeof(Batch));
	memcpy(m->batch, d + boff, nbatch * sizeof(Batch));
	m->vbo = linearAlloc(size - voff);
	if (!m->vbo) { free(d); free(m->batch); memset(m, 0, sizeof(*m)); return false; } /* out of GPU memory */
	memcpy(m->vbo, d + voff, size - voff);
	GSPGPU_FlushDataCache(m->vbo, size - voff);
	free(d);
	BufInfo_Init(&m->buf);
	BufInfo_Add(&m->buf, m->vbo, sizeof(Vertex), 4, 0x3210);
	snprintf(path_box, sizeof(path_box), "%s.box", path); /* optional chunk bounds: 'CBOX', u32 n, n x f32[6] */
	u8 *bx = read_file(path_box, &size);
	u32 nbox = 0;
	if (bx && size >= 8 && !memcmp(bx, "CBOX", 4)) memcpy(&nbox, bx + 4, 4);
	if (nbox == nbatch && size >= 8 + nbox * 24 && (m->box = malloc(nbox * 24))) memcpy(m->box, bx + 8, nbox * 24);
	free(bx);
	/* stage textures are indexed by the TPL image order; the TPL can hold more images than the ZMB names */
	char probe[128];
	int n = 0;
	for (;; n++) {
		snprintf(probe, sizeof(probe), "%s_%02d.t3x", tex_prefix, n);
		FILE *f = fopen(probe, "rb");
		if (!f) break;
		fclose(f);
	}
	return mesh_load_textures(m, tex_prefix, n);
}

void mesh_free(Mesh *m)
{
	for (int i = 0; i < m->ntex; i++) if (m->tex_ok[i]) C3D_TexDelete(&m->tex[i]);
	free(m->tex); free(m->tex_ok); free(m->batch); free(m->box);
	if (m->vbo) linearFree(m->vbo);
	if (m->idx) linearFree(m->idx);
	memset(m, 0, sizeof(*m));
}
