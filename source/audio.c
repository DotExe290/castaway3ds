/* Nintendo DSP-ADPCM clips ('CDSP') and offline-rendered sequenced music ('CPCM', PCM16) from tools/convert.py,
 * played by the 3DS DSP. */
#include "common.h"
#include <stdio.h>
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
	u8 *data; /* linearAlloc: the whole clip (CDSP), or the 4 streaming slices (CPCM) */
	FILE *f;  /* CPCM: read slice by slice as it plays (loading the whole 4 MB file stalled the menus, user) */
	ndspAdpcmData adpcm;
	ndspWaveBuf wave;
	/* PCM music is streamed as small slices: one huge wave buffer slows Azahar's HLE DSP to ~40% speed (measured:
	 * 100% without the 4 MB title theme queued, 36-64% with it), which distorts playback. The slices are read from the
	 * file into 4 rotating buffers as each one finishes. */
	ndspWaveBuf chunk[4];
	u32 next_frame;
	int ch;          /* channel while streaming, -1 idle */
	bool loop_play;
};
#define STREAM_CHUNK 8192 /* frames per slice: 0.256 s at 32 kHz, 4 slices queued = ~1 s ahead */
#define MAX_STREAMS 2
static Sound *streams[MAX_STREAMS];

static bool audio_ok;
#define AUDIO_CHANNELS 24 /* NDSP hardware channels 0..23 */
/* Sound last queued on each channel: freeing a sound stops its channels first. NDSP keeps the queued wave buffer
 * (inside the Sound) and writes its status and links into it, so a sound freed while still playing (a minigame or
 * scene ending mid-effect) let NDSP write into reused memory: the garbled aim label / menu failures (user). */
static Sound *owner[AUDIO_CHANNELS];
static bool ch_ok(int ch) { return audio_ok && ch >= 0 && ch < AUDIO_CHANNELS; }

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
	FILE *mf = fopen(path, "rb");
	char magic[4];
	if (mf && fread(magic, 1, 4, mf) == 4 && !memcmp(magic, "CPCM", 4)) { /* music: header now, samples as they play */
		CpcmHeader c;
		Sound *s = calloc(1, sizeof(Sound));
		rewind(mf);
		if (!s || fread(&c, 1, sizeof(c), mf) != sizeof(c) || !c.channels) { free(s); fclose(mf); return NULL; }
		s->pcm = true;
		s->channels = c.channels;
		s->h.samples = c.frames; s->h.rate = c.rate; s->h.loop = c.loop;
		s->loop_frame = c.loop_frame < c.frames ? c.loop_frame : 0;
		s->ch = -1;
		s->f = mf;
		s->data = linearAlloc(4 * STREAM_CHUNK * c.channels * sizeof(s16));
		if (!s->data) { fclose(mf); free(s); return NULL; }
		return s;
	}
	if (mf) fclose(mf);
	size_t size;
	u8 *d = read_file(path, &size);
	if (!d || size < sizeof(CpcmHeader)) { free(d); return NULL; }
	Sound *s = calloc(1, sizeof(Sound));
	size_t hdr;
	if (!memcmp(d, "CDSP", 4) && size >= sizeof(CdspHeader)) {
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

/* Queue the next slice of a streaming sound; false once a non-looping sound has been fully queued. */
static bool stream_fill(Sound *s, ndspWaveBuf *b)
{
	if (s->next_frame >= s->h.samples) {
		if (!s->loop_play) return false;
		s->next_frame = s->loop_frame;
	}
	u32 n = s->h.samples - s->next_frame;
	if (n > STREAM_CHUNK) n = STREAM_CHUNK;
	size_t fb = s->channels * sizeof(s16);
	u8 *buf = s->data + (b - s->chunk) * STREAM_CHUNK * fb; /* this wave buffer's own slice buffer */
	fseek(s->f, sizeof(CpcmHeader) + (long)s->next_frame * fb, SEEK_SET);
	size_t got = fread(buf, fb, n, s->f);
	if (got < n) memset(buf + got * fb, 0, (n - got) * fb);
	DSP_FlushDataCache(buf, n * fb);
	b->data_vaddr = buf;
	b->nsamples = n;
	b->looping = false;
	s->next_frame += n;
	ndspChnWaveBufAdd(s->ch, b);
	return true;
}

static void stream_detach(int ch)
{
	for (int i = 0; i < MAX_STREAMS; i++)
		if (streams[i] && streams[i]->ch == ch) { streams[i]->ch = -1; streams[i] = NULL; }
}

/* Call once per frame: re-queues finished music slices. */
void audio_update(void)
{
	if (!audio_ok) return;
	for (int i = 0; i < MAX_STREAMS; i++) {
		Sound *s = streams[i];
		if (!s) continue;
		for (int k = 0; k < 4; k++)
			if (s->chunk[k].status == NDSP_WBUF_DONE && !stream_fill(s, &s->chunk[k])) break;
	}
}

void sound_play(const Sound *cs, int ch, bool loop, float volume)
{
	Sound *s = (Sound *)cs;
	if (!ch_ok(ch) || !s) return;
	ndspChnWaveBufClear(ch);
	owner[ch] = s;
	ndspChnReset(ch);
	ndspChnSetInterp(ch, NDSP_INTERP_LINEAR);
	ndspChnSetRate(ch, (float)s->h.rate);
	if (s->pcm) { /* music: streamed in slices from frame 0, wrapping to loop_frame when looping */
		ndspChnSetFormat(ch, s->channels == 2 ? NDSP_FORMAT_STEREO_PCM16 : NDSP_FORMAT_MONO_PCM16);
		float mix[12] = {volume, volume};
		ndspChnSetMix(ch, mix);
		stream_detach(ch);
		s->ch = ch;
		s->loop_play = loop;
		s->next_frame = 0;
		memset(s->chunk, 0, sizeof(s->chunk));
		for (int i = 0; i < 4; i++) stream_fill(s, &s->chunk[i]);
		for (int i = 0; i < MAX_STREAMS; i++) if (!streams[i]) { streams[i] = s; break; }
		return;
	}
	stream_detach(ch);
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

float sound_seconds(const Sound *s) { return s && s->h.rate ? (float)s->h.samples / s->h.rate : 0.0f; }
bool sound_active(int ch) { return ch_ok(ch) && ndspChnIsPlaying(ch); }

void sound_stop(int ch)
{
	if (!ch_ok(ch)) return;
	stream_detach(ch);
	ndspChnWaveBufClear(ch);
}

void sound_volume(int ch, float volume)
{
	if (!ch_ok(ch)) return;
	float mix[12] = {volume, volume};
	ndspChnSetMix(ch, mix);
}

void sound_free(Sound *s)
{
	if (!s) return;
	if (s->ch >= 0) sound_stop(s->ch);
	for (int c = 0; c < AUDIO_CHANNELS; c++)
		if (owner[c] == s) { if (audio_ok) { stream_detach(c); ndspChnWaveBufClear(c); } owner[c] = NULL; }
	if (s->f) fclose(s->f);
	linearFree(s->data);
	free(s);
}
