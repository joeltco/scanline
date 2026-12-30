#include "sfx.h"
#include "sfx_data.h"
#include <stddef.h>
#include <string.h>

enum {
	SFX_SCROLL_LEN  = SFX_SCROLL_SRC_LEN * 2u,
	SFX_SELECT_LEN  = SFX_SELECT_SRC_LEN * 2u,
	SFX_CANCEL_LEN  = SFX_CANCEL_SRC_LEN * 2u,
	SFX_PIN_KEY_LEN = 1440u,
	SFX_PIN_DEL_LEN = 1760u,
	SFX_PIN_ERR_LEN = 8000u,
	SFX_PIN_OK_LEN  = 10240u,
	SFX_VOICES      = 3,
	BGM_GAIN_FULL   = 256,
	BGM_GAIN_DUCK   = 128
};

static int16_t pcm_scroll[SFX_SCROLL_LEN];
static int16_t pcm_select[SFX_SELECT_LEN];
static int16_t pcm_cancel[SFX_CANCEL_LEN];
static int16_t pcm_pin_key[SFX_PIN_KEY_LEN];
static int16_t pcm_pin_del[SFX_PIN_DEL_LEN];
static int16_t pcm_pin_err[SFX_PIN_ERR_LEN];
static int16_t pcm_pin_ok[SFX_PIN_OK_LEN];
static int synth_ready;
static int32_t bgm_gain = BGM_GAIN_FULL;

typedef struct {
	const int16_t *pcm;
	uint32_t pos;
	uint32_t len;
} sfx_voice_t;

static sfx_voice_t voices[SFX_VOICES];

static inline int16_t clamp16(int32_t v)
{
	return v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v;
}

#ifdef __GNUC__
#define SFX_NOINLINE __attribute__((noinline))
#else
#define SFX_NOINLINE
#endif

static SFX_NOINLINE void decode_2x(int16_t *dst, const int8_t *src,
                                   uint32_t src_len, int32_t scale)
{
	for (uint32_t i = 0; i < src_len; i++) {
		int32_t a = (int32_t)src[i] * scale;
		int32_t b = (i + 1u < src_len) ? (int32_t)src[i + 1u] * scale : 0;
		dst[i * 2u]      = clamp16(a);
		dst[i * 2u + 1u] = clamp16((a + b) >> 1);
	}
}

static inline int32_t tri_wave(uint32_t phase)
{
	/* phase in 0..65535 -> triangle in -1024..1024 */
	uint32_t p = phase & 0xffffu;
	return (p < 32768u) ? ((int32_t)p >> 4) - 1024 : 3072 - ((int32_t)p >> 4);
}

static inline int32_t sq_wave(uint32_t phase, uint32_t duty)
{
	/* Zero-DC pulse wave for any duty in 0..65535 */
	int32_t dc = (int32_t)(duty >> 5) - 1024;
	int32_t raw = ((phase & 0xffffu) < duty) ? 1024 : -1024;
	return raw - dc;
}

static SFX_NOINLINE void synth_pin_clips(void)
{
	/* SFX_PIN_KEY: crisp 1320 Hz tactile keypad pip (45 ms) */
	uint32_t ph = 0;
	for (uint32_t i = 0; i < SFX_PIN_KEY_LEN; i++) {
		uint32_t freq = 1320u + (i < 240u ? 180u : 0u);
		ph += (freq * 65536u) / SFX_SAMPLE_RATE;
		int32_t env = 256;
		if (i < 64u) env = (int32_t)(i * 4u);
		else if (i > 480u) {
			uint32_t rem = SFX_PIN_KEY_LEN - 1u - i;
			env = (int32_t)((rem * 256u) / (SFX_PIN_KEY_LEN - 480u));
		}
		int32_t w = (tri_wave(ph) * 2 + sq_wave(ph, 20000u)) / 3;
		pcm_pin_key[i] = clamp16((w * env * 24) >> 8);
	}
	pcm_pin_key[0] = 0;
	pcm_pin_key[SFX_PIN_KEY_LEN - 1u] = 0;

	/* SFX_PIN_DEL: short descending mechanical backspace tick (55 ms) */
	ph = 0;
	for (uint32_t i = 0; i < SFX_PIN_DEL_LEN; i++) {
		uint32_t freq = 660u - (i * 220u) / SFX_PIN_DEL_LEN;
		ph += (freq * 65536u) / SFX_SAMPLE_RATE;
		int32_t env = 256;
		if (i < 64u) env = (int32_t)(i * 4u);
		else {
			uint32_t rem = SFX_PIN_DEL_LEN - 1u - i;
			env = (int32_t)((rem * 256u) / (SFX_PIN_DEL_LEN - 64u));
		}
		int32_t w = (tri_wave(ph) + sq_wave(ph, 32768u)) >> 1;
		pcm_pin_del[i] = clamp16((w * env * 23) >> 8);
	}
	pcm_pin_del[0] = 0;
	pcm_pin_del[SFX_PIN_DEL_LEN - 1u] = 0;

	/* SFX_PIN_ERR: double low retro buzz (165 Hz then 125 Hz, 250 ms) */
	ph = 0;
	uint32_t ph2 = 0;
	for (uint32_t i = 0; i < SFX_PIN_ERR_LEN; i++) {
		int32_t env = 0;
		uint32_t freq = 165u;
		if (i < 3200u) {
			freq = 165u;
			if (i < 96u) env = (int32_t)((i * 256u) / 96u);
			else if (i > 2944u) env = (int32_t)(((3200u - i) * 256u) / 256u);
			else env = 240;
		} else if (i >= 4000u && i < SFX_PIN_ERR_LEN - 1u) {
			uint32_t j = i - 4000u;
			uint32_t seg = SFX_PIN_ERR_LEN - 4000u;
			freq = 125u;
			if (j < 96u) env = (int32_t)((j * 256u) / 96u);
			else if (j > seg - 480u) env = (int32_t)(((seg - 1u - j) * 256u) / 480u);
			else env = 256;
		}
		ph += (freq * 65536u) / SFX_SAMPLE_RATE;
		ph2 += ((freq * 3u / 2u) * 65536u) / SFX_SAMPLE_RATE;
		int32_t w = (sq_wave(ph, 32768u) * 3 + tri_wave(ph2)) >> 2;
		pcm_pin_err[i] = clamp16((w * env * 23) >> 8);
	}
	pcm_pin_err[0] = 0;
	pcm_pin_err[SFX_PIN_ERR_LEN - 1u] = 0;

	/* SFX_PIN_OK: 4-step ascending retro unlock chime (C6-E6-G6-C7, 320 ms) */
	static const uint16_t notes[4] = { 1046u, 1318u, 1568u, 2093u };
	ph = 0;
	for (uint32_t i = 0; i < SFX_PIN_OK_LEN; i++) {
		uint32_t step = i / 2560u;
		if (step > 3u) step = 3u;
		uint32_t j = i - step * 2560u;
		uint32_t freq = notes[step];
		ph += (freq * 65536u) / SFX_SAMPLE_RATE;
		int32_t env;
		if (j < 64u) env = (int32_t)(j * 4u);
		else if (step < 3u) env = 256 - (int32_t)((j * 110u) / 2560u);
		else {
			uint32_t rem = 2559u - j;
			env = (int32_t)((rem * 256u) / 2496u);
		}
		int32_t w = (tri_wave(ph) * 2 + sq_wave(ph, 16384u)) / 3;
		pcm_pin_ok[i] = clamp16((w * env * 28) >> 8);
	}
	pcm_pin_ok[0] = 0;
	pcm_pin_ok[SFX_PIN_OK_LEN - 1u] = 0;
}

SFX_NOINLINE void sfx_synth_init(void)
{
	if (synth_ready) return;
	decode_2x(pcm_scroll, sfx_scroll_src, SFX_SCROLL_SRC_LEN, SFX_SCROLL_SCALE);
	decode_2x(pcm_select, sfx_select_src, SFX_SELECT_SRC_LEN, SFX_SELECT_SCALE);
	decode_2x(pcm_cancel, sfx_cancel_src, SFX_CANCEL_SRC_LEN, SFX_CANCEL_SCALE);
	synth_pin_clips();
	bgm_gain = BGM_GAIN_FULL;
	synth_ready = 1;
}

SFX_NOINLINE const int16_t *sfx_clip(sfx_id_t id, uint32_t *len_out)
{
	if (!synth_ready) sfx_synth_init();
	static int16_t *const clips[] = {
		NULL, pcm_scroll, pcm_select, pcm_cancel,
		pcm_pin_key, pcm_pin_del, pcm_pin_err, pcm_pin_ok
	};
	static const uint16_t lens[] = {
		0, SFX_SCROLL_LEN, SFX_SELECT_LEN, SFX_CANCEL_LEN,
		SFX_PIN_KEY_LEN, SFX_PIN_DEL_LEN, SFX_PIN_ERR_LEN, SFX_PIN_OK_LEN
	};
	if ((unsigned)id >= SFX_COUNT) {
		if (len_out) *len_out = 0;
		return NULL;
	}
	if (len_out) *len_out = lens[id];
	return clips[id];
}

void sfx_trigger(sfx_id_t id)
{
	uint32_t len = 0;
	const int16_t *p = sfx_clip(id, &len);
	if (!p) return;
	int slot = 0;
	uint32_t min_rem = 0xffffffffu;
	for (int v = 0; v < SFX_VOICES; v++) {
		if (!voices[v].pcm) { slot = v; break; }
		uint32_t rem = voices[v].len - voices[v].pos;
		if (rem < min_rem) { min_rem = rem; slot = v; }
	}
	voices[slot].pcm = p;
	voices[slot].pos = 0;
	voices[slot].len = len;
}

int sfx_active(void)
{
	for (int v = 0; v < SFX_VOICES; v++)
		if (voices[v].pcm) return 1;
	return 0;
}

void sfx_stop_all(void)
{
	memset(voices, 0, sizeof(voices));
	bgm_gain = BGM_GAIN_FULL;
}

void sfx_mix_stereo_u32(uint32_t *dst, const uint32_t *bgm, uint32_t frames)
{
	for (uint32_t i = 0; i < frames; i++) {
		int32_t sfx = 0;
		int active = 0;
		for (int v = 0; v < SFX_VOICES; v++) {
			if (voices[v].pcm) {
				active = 1;
				sfx += voices[v].pcm[voices[v].pos++];
				if (voices[v].pos >= voices[v].len) voices[v].pcm = NULL;
			}
		}
		if (active) {
			if (bgm_gain > BGM_GAIN_DUCK) {
				bgm_gain -= 4;
				if (bgm_gain < BGM_GAIN_DUCK) bgm_gain = BGM_GAIN_DUCK;
			}
		} else if (bgm_gain < BGM_GAIN_FULL) {
			bgm_gain += 1;
		}
		int32_t c0 = sfx, c1 = sfx;
		if (bgm) {
			uint32_t w = bgm[i];
			c0 += ((int32_t)(int16_t)(w >> 16) * bgm_gain) >> 8;
			c1 += ((int32_t)(int16_t)(w & 0xffffu) * bgm_gain) >> 8;
		}
		dst[i] = ((uint32_t)(uint16_t)clamp16(c0) << 16) | (uint16_t)clamp16(c1);
	}
}

sfx_id_t sfx_nav_sound(int keys, int prev_sel, int new_sel,
                       int prev_tab, int new_tab,
                       int can_back, int has_item)
{
	if (prev_tab != new_tab) return SFX_SCROLL;
	if (!(keys & (SFX_K_TABL | SFX_K_TABR))) {
		if ((keys & SFX_K_B) && can_back) return SFX_CANCEL;
		if ((keys & SFX_K_A) && has_item) return SFX_SELECT;
	}
	return prev_sel != new_sel ? SFX_SCROLL : SFX_NONE;
}

sfx_id_t sfx_overlay_sound(int keys)
{
	if (keys & SFX_K_B) return SFX_CANCEL;
	if (keys & (SFX_K_UP | SFX_K_DOWN)) return SFX_SCROLL;
	if (keys & (SFX_K_A | SFX_K_LEFT | SFX_K_RIGHT)) return SFX_SELECT;
	return SFX_NONE;
}
