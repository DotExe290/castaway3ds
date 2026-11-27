/* Nintendo DSP-ADPCM clips ('CDSP') and offline-rendered sequenced music ('CPCM', PCM16) from tools/convert.py,
 * played by the 3DS DSP. */
#include "common.h"
#include <stdlib.h>
#include <string.h>

typedef struct { /* 68 B, naturally aligned, matches tools/convert.py dsp_to_cdsp */
	char magic[4];
	u32 samples, nibbles, rate;
	u16 loop, gain; /* gain: Q15 sound/instrument/velocity volume from the Wii data, 0 = unity */
	u32 loop_start, loop_end;
	s16 coef[16];
	u16 pred_scale;
	s16 hist1, hist2;
	u16 pad1;
} CdspHeader;
_Static_assert(sizeof(CdspHeader) == 68, "CDSP header layout");

typedef struct { char magic[4]; u32 frames, rate; u16 channels, loop; u32 loop_frame; } CpcmHeader; /* 20 B */
_Static_assert(sizeof(CpcmHeader) == 20, "CPCM header layout");

struct Sound {
	CdspHeader h;
	bool pcm;
	u16 channels;
	u32 loop_frame;
	u8 *data; /* linearAlloc */
	ndspAdpcmData adpcm;
	ndspWaveBuf wave, wave_loop; /* PCM: intro once, then [loop_frame, end) repeating */
};

static bool audio_ok;

bool audio_init(void)
{
	audio_ok = R_SUCCEEDED(ndspInit()); /* needs sdmc:/3ds/dspfirm.cdc on hardware */
	if (audio_ok) ndspSetOutputMode(NDSP_OUTPUT_STEREO);
	return audio_ok;
}

bool audio_available(void) { return audio_ok; }

void audio_exit(void)
{
	if (audio_ok) ndspExit();
}

Sound *sound_load(const char *path)
{
	size_t size;
	u8 *d = read_file(path, &size);
	if (!d || size < sizeof(CpcmHeader)) { free(d); return NULL; }
	Sound *s = calloc(1, sizeof(Sound));
	size_t hdr;
	if (!memcmp(d, "CPCM", 4)) {
		CpcmHeader c;
		memcpy(&c, d, sizeof(c));
		hdr = sizeof(c);
		s->pcm = true;
		s->channels = c.channels;
		s->h.samples = c.frames; s->h.rate = c.rate; s->h.loop = c.loop;
		s->loop_frame = c.loop_frame < c.frames ? c.loop_frame : 0;
	} else if (!memcmp(d, "CDSP", 4) && size >= sizeof(CdspHeader)) {
		memcpy(&s->h, d, sizeof(CdspHeader));
		hdr = sizeof(CdspHeader);
	} else { free(d); free(s); return NULL; }
	size_t n = size - hdr;
	s->data = linearAlloc(n);
	if (!s->data) { free(d); free(s); return NULL; }
	memcpy(s->data, d + hdr, n);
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
	if (s->pcm) { /* music: intro buffer, then the loop region repeating */
		ndspChnSetFormat(ch, s->channels == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
		size_t frame = s->channels * sizeof(s16);
		memset(&s->wave, 0, sizeof(s->wave));
		memset(&s->wave_loop, 0, sizeof(s->wave_loop));
		float mix[12] = {volume, volume};
		ndspChnSetMix(ch, mix);
		if (s->loop_frame) {
			s->wave.data_vaddr = s->data;
			s->wave.nsamples = s->loop_frame;
			ndspChnWaveBufAdd(ch, &s->wave);
		}
		s->wave_loop.data_vaddr = s->data + s->loop_frame * frame;
		s->wave_loop.nsamples = s->h.samples - s->loop_frame;
		s->wave_loop.looping = loop;
		ndspChnWaveBufAdd(ch, &s->wave_loop);
		return;
	}
	if (s->h.gain) volume *= s->h.gain / 32767.0f;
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
