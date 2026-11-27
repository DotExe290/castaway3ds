/* Nintendo DSP-ADPCM clips (converted to 'CDSP' by tools/convert.py) played natively by the 3DS DSP. */
#include "common.h"
#include <stdlib.h>
#include <string.h>

typedef struct { /* 68 B, naturally aligned, matches tools/convert.py dsp_to_cdsp */
	char magic[4];
	u32 samples, nibbles, rate;
	u16 loop, pad0;
	u32 loop_start, loop_end;
	s16 coef[16];
	u16 pred_scale;
	s16 hist1, hist2;
	u16 pad1;
} CdspHeader;
_Static_assert(sizeof(CdspHeader) == 68, "CDSP header layout");

struct Sound {
	CdspHeader h;
	u8 *data; /* linearAlloc */
	ndspAdpcmData adpcm;
	ndspWaveBuf wave;
};

static bool audio_ok;

bool audio_init(void)
{
	audio_ok = R_SUCCEEDED(ndspInit()); /* needs sdmc:/3ds/dspfirm.cdc on hardware */
	if (audio_ok) ndspSetOutputMode(NDSP_OUTPUT_STEREO);
	return audio_ok;
}

void audio_exit(void)
{
	if (audio_ok) ndspExit();
}

Sound *sound_load(const char *path)
{
	size_t size;
	u8 *d = read_file(path, &size);
	if (!d || memcmp(d, "CDSP", 4)) { free(d); return NULL; }
	Sound *s = calloc(1, sizeof(Sound));
	memcpy(&s->h, d, sizeof(CdspHeader));
	size_t n = size - sizeof(CdspHeader);
	s->data = linearAlloc(n);
	memcpy(s->data, d + sizeof(CdspHeader), n);
	DSP_FlushDataCache(s->data, n);
	free(d);
	return s;
}

void sound_play(const Sound *cs, int ch, bool loop, float volume)
{
	Sound *s = (Sound *)cs;
	if (!audio_ok || !s) return;
	ndspChnWaveBufClear(ch);
	ndspChnReset(ch);
	ndspChnSetInterp(ch, NDSP_INTERP_LINEAR);
	ndspChnSetRate(ch, (float)s->h.rate);
	ndspChnSetFormat(ch, NDSP_FORMAT_MONO_ADPCM);
	ndspChnSetAdpcmCoefs(ch, (u16 *)s->h.coef);
	s->adpcm.index = s->h.pred_scale;
	s->adpcm.history0 = s->h.hist1;
	s->adpcm.history1 = s->h.hist2;
	memset(&s->wave, 0, sizeof(s->wave));
	s->wave.data_adpcm = s->data;
	s->wave.nsamples = s->h.samples;
	s->wave.adpcm_data = &s->adpcm;
	s->wave.looping = loop;
	float mix[12] = {volume, volume};
	ndspChnSetMix(ch, mix);
	ndspChnWaveBufAdd(ch, &s->wave);
}

void sound_stop(int ch)
{
	if (audio_ok) ndspChnWaveBufClear(ch);
}

void sound_volume(int ch, float volume)
{
	if (!audio_ok) return;
	float mix[12] = {volume, volume};
	ndspChnSetMix(ch, mix);
}

void sound_free(Sound *s)
{
	if (!s) return;
	linearFree(s->data);
	free(s);
}
