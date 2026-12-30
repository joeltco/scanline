/* Host unit tests for Scanline synthesized PCM UI SFX and navigation triggers. */
#include "../source/sfx.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static double window_rms(const int16_t *p, uint32_t start, uint32_t count)
{
	double acc = 0.0;
	for (uint32_t i = 0; i < count; i++) {
		double v = (double)p[start + i];
		acc += v * v;
	}
	return sqrt(acc / (double)count);
}

static double est_freq_hz(const int16_t *p, uint32_t start, uint32_t count)
{
	uint32_t zc = 0;
	for (uint32_t i = 1; i < count; i++) {
		int16_t a = p[start + i - 1];
		int16_t b = p[start + i];
		if ((a < 0 && b >= 0) || (a > 0 && b <= 0)) zc++;
	}
	return ((double)zc * 0.5 * (double)SFX_SAMPLE_RATE) / (double)(count - 1u);
}

static void check_waveform(sfx_id_t id, const char *name,
                           uint32_t min_len, uint32_t max_len,
                           int min_peak, int max_peak, double min_rms)
{
	uint32_t len = 0;
	const int16_t *p = sfx_clip(id, &len);
	assert(p != NULL);
	assert(len >= min_len && len <= max_len);

	int peak = 0;
	double mean = 0.0;
	for (uint32_t i = 0; i < len; i++) {
		int a = abs((int)p[i]);
		if (a > peak) peak = a;
		mean += (double)p[i];
	}
	mean /= (double)len;

	/* High-amplitude punchy non-clipping chiptune level (~70-80% FS) and low DC offset. */
	assert(peak >= min_peak && peak <= max_peak);
	assert(fabs(mean) < (double)peak * 0.05);

	/* Click-free fade-in and fade-out: exact zero endpoints, gentle edges. */
	assert(p[0] == 0);
	assert(p[len - 1] == 0);
	double head_rms = window_rms(p, 0, 16);
	double tail_rms = window_rms(p, len - 48, 48);
	double body_rms = window_rms(p, 0, len);
	printf("SFX %-6s: %u samples (%.1f ms), peak=%d, body_rms=%.1f, head_rms=%.1f, tail_rms=%.1f\n",
	       name, len, (double)len * 1000.0 / (double)SFX_SAMPLE_RATE,
	       peak, body_rms, head_rms, tail_rms);
	assert(body_rms >= min_rms);
	assert(head_rms < (double)peak * 0.30);
	assert(tail_rms < (double)peak * 0.15);
}

static void test_waveforms_and_signatures(void)
{
	sfx_synth_init();
	assert(sfx_clip(SFX_NONE, NULL) == NULL);
	assert(sfx_clip(SFX_COUNT, NULL) == NULL);

	check_waveform(SFX_SCROLL, "scroll", 1200, 2200, 20000, 28000, 7000.0);
	check_waveform(SFX_SELECT, "select", 5500, 8000, 21000, 28000, 9000.0);
	check_waveform(SFX_CANCEL, "cancel", 5000, 7500, 20000, 28000, 9000.0);
	check_waveform(SFX_PIN_KEY, "pinkey", 1200, 1800, 18000, 28000, 6000.0);
	check_waveform(SFX_PIN_DEL, "pindel", 1400, 2200, 18000, 28000, 7000.0);
	check_waveform(SFX_PIN_ERR, "pinerr", 6500, 9500, 18000, 28000, 8000.0);
	check_waveform(SFX_PIN_OK,  "pinok",  8500, 12000, 18000, 28000, 7000.0);

	uint32_t l_scr, l_sel, l_can, l_pk, l_pd, l_pe, l_po;
	const int16_t *p_scr = sfx_clip(SFX_SCROLL, &l_scr);
	const int16_t *p_sel = sfx_clip(SFX_SELECT, &l_sel);
	const int16_t *p_can = sfx_clip(SFX_CANCEL, &l_can);
	const int16_t *p_pk  = sfx_clip(SFX_PIN_KEY, &l_pk);
	const int16_t *p_pd  = sfx_clip(SFX_PIN_DEL, &l_pd);
	const int16_t *p_pe  = sfx_clip(SFX_PIN_ERR, &l_pe);
	const int16_t *p_po  = sfx_clip(SFX_PIN_OK,  &l_po);

	/* Scroll is crisp/short; select and cancel are fuller distinct retro cues. */
	assert(l_scr < l_can && l_scr < l_sel);

	/* Distinct pitch contours: select ascends (760->980 Hz), cancel descends (680->424 Hz). */
	double sel_f1 = est_freq_hz(p_sel, 160, 1400);
	double sel_f2 = est_freq_hz(p_sel, 2400, 3200);
	double can_f1 = est_freq_hz(p_can, 160, 1800);
	double can_f2 = est_freq_hz(p_can, 4000, 1800);
	double scr_f  = est_freq_hz(p_scr, 64, 1400);
	double pk_f   = est_freq_hz(p_pk, 80, 900);
	double pd_f   = est_freq_hz(p_pd, 80, 1200);
	double pe_f   = est_freq_hz(p_pe, 200, 2400);
	double po_f1  = est_freq_hz(p_po, 200, 2000);
	double po_f2  = est_freq_hz(p_po, 7800, 2000);
	printf("Pitch est : scroll=%.0f Hz, select=%.0f->%.0f Hz, cancel=%.0f->%.0f Hz, "
	       "pinkey=%.0f Hz, pindel=%.0f Hz, pinerr=%.0f Hz, pinok=%.0f->%.0f Hz\n",
	       scr_f, sel_f1, sel_f2, can_f1, can_f2, pk_f, pd_f, pe_f, po_f1, po_f2);

	assert(sel_f2 > sel_f1 * 1.15);
	assert(can_f2 < can_f1 * 0.85);
	assert(scr_f > 450.0 && scr_f < 2500.0);
	assert(pk_f > pd_f * 1.5);
	assert(pe_f < 400.0);
	assert(po_f2 > po_f1 * 1.5);

	/* Pairwise waveforms must differ substantially. */
	uint32_t common = l_scr;
	assert(memcmp(p_scr, p_sel, common * sizeof(int16_t)) != 0);
	assert(memcmp(p_scr, p_can, common * sizeof(int16_t)) != 0);
	assert(memcmp(p_sel, p_can, l_can * sizeof(int16_t)) != 0);
	assert(memcmp(p_pk,  p_pd,  l_pk * sizeof(int16_t)) != 0);
	assert(memcmp(p_pe,  p_po,  l_pe * sizeof(int16_t)) != 0);
}

static void test_mixer_and_saturation(void)
{
	uint32_t out[256];
	uint32_t bgm[256];

	sfx_stop_all();
	assert(!sfx_active());

	/* Silence when idle. */
	sfx_mix_stereo_u32(out, NULL, 256);
	for (int i = 0; i < 256; i++) assert(out[i] == 0);

	/* Trigger scroll and drain it completely, verifying full-amplitude centered stereo. */
	sfx_trigger(SFX_SCROLL);
	assert(sfx_active());
	uint32_t len = 0;
	const int16_t *clip = sfx_clip(SFX_SCROLL, &len);
	uint32_t played = 0;
	int non_zero = 0;
	int out_peak = 0;
	while (sfx_active()) {
		sfx_mix_stereo_u32(out, NULL, 256);
		for (int i = 0; i < 256; i++) {
			int16_t c0 = (int16_t)(out[i] >> 16);
			int16_t c1 = (int16_t)(out[i] & 0xffffu);
			assert(c0 == c1); /* mono centered in stereo */
			if (played + (uint32_t)i < len) assert(c0 == clip[played + (uint32_t)i]);
			else assert(c0 == 0);
			if (c0 != 0) non_zero++;
			if (abs((int)c0) > out_peak) out_peak = abs((int)c0);
		}
		played += 256;
		assert(played <= len + 512);
	}
	assert(non_zero > 1000);
	assert(out_peak >= 20000);

	/* Smooth BGM ducking during SFX and recovery when idle. */
	sfx_stop_all();
	for (int i = 0; i < 256; i++)
		bgm[i] = ((uint32_t)(uint16_t)20000 << 16) | (uint16_t)(int16_t)(-20000);
	/* Idle pass: BGM passes through at 100%. */
	sfx_mix_stereo_u32(out, bgm, 256);
	assert((int16_t)(out[255] >> 16) == 20000);
	assert((int16_t)(out[255] & 0xffffu) == -20000);

	/* Active polyphonic mixing + saturation clamping against full-scale BGM. */
	for (int i = 0; i < 256; i++)
		bgm[i] = ((uint32_t)(uint16_t)32000 << 16) | (uint16_t)(int16_t)(-32000);
	sfx_trigger(SFX_SELECT);
	sfx_trigger(SFX_SCROLL);
	sfx_trigger(SFX_CANCEL);
	sfx_trigger(SFX_SELECT); /* voice steal must not crash or corrupt */
	assert(sfx_active());
	/* Verify clamp16 saturates rather than wrapping when large same-sign values add. */
	uint32_t pos_bgm[256];
	for (int i = 0; i < 256; i++)
		pos_bgm[i] = ((uint32_t)(uint16_t)32000 << 16) | (uint16_t)32000;
	sfx_mix_stereo_u32(out, pos_bgm, 256);
	int saw_clamped_pos = 0;
	for (int i = 0; i < 256; i++) {
		int16_t c0 = (int16_t)(out[i] >> 16);
		if (c0 == 32767) saw_clamped_pos = 1;
	}
	assert(saw_clamped_pos);

	/* Clean stop clears all voices and restores full BGM gain immediately. */
	sfx_stop_all();
	assert(!sfx_active());
	sfx_mix_stereo_u32(out, bgm, 16);
	assert((int16_t)(out[0] >> 16) == 32000);
	assert((int16_t)(out[0] & 0xffffu) == -32000);
}

static void test_navigation_triggers(void)
{
	/* Scrolling up/down/page when selection actually moves. */
	assert(sfx_nav_sound(SFX_K_DOWN, 0, 1, 0, 0, 0, 1) == SFX_SCROLL);
	assert(sfx_nav_sound(SFX_K_UP, 3, 2, 0, 0, 1, 1) == SFX_SCROLL);
	assert(sfx_nav_sound(SFX_K_RIGHT, 0, 12, 0, 0, 1, 1) == SFX_SCROLL);
	assert(sfx_nav_sound(SFX_K_LEFT, 12, 0, 0, 0, 1, 1) == SFX_SCROLL);

	/* No scroll sound when list has 0 or 1 item or page is already at boundary. */
	assert(sfx_nav_sound(SFX_K_UP, 0, 0, 0, 0, 0, 1) == SFX_NONE);
	assert(sfx_nav_sound(SFX_K_LEFT, 0, 0, 0, 0, 1, 1) == SFX_NONE);
	assert(sfx_nav_sound(SFX_K_RIGHT, 5, 5, 0, 0, 1, 1) == SFX_NONE);

	/* Games and System switching via Select triggers scroll. */
	assert(sfx_nav_sound(SFX_K_SELECT, 0, 0, 0, 1, 0, 1) == SFX_SCROLL);
	assert(sfx_nav_sound(SFX_K_SELECT, 0, 0, 1, 0, 0, 1) == SFX_SCROLL);
	assert(sfx_nav_sound(SFX_K_SELECT | SFX_K_B, 0, 0, 0, 1, 1, 1) == SFX_SCROLL);
	assert(sfx_nav_sound(SFX_K_TABR, 0, 0, 0, 0, 0, 1) == SFX_NONE);
	assert(sfx_nav_sound(SFX_K_TABL, 0, 0, 0, 0, 0, 1) == SFX_NONE);

	/* Select/confirm on A with valid item; silent on empty list. */
	assert(sfx_nav_sound(SFX_K_A, 2, 2, 0, 0, 0, 1) == SFX_SELECT);
	assert(sfx_nav_sound(SFX_K_A, 2, 2, 0, 0, 1, 1) == SFX_SELECT);
	assert(sfx_nav_sound(SFX_K_A, 0, 0, 2, 2, 0, 0) == SFX_NONE);

	/* HOME is disabled in menus (no HBC exit outside System) -> silent. */
	assert(sfx_nav_sound(SFX_K_HOME, 0, 0, 0, 0, 0, 1) == SFX_NONE);

	/* Cancel on B when inside a games library/folder; silent on Games home. */
	assert(sfx_nav_sound(SFX_K_B, 2, 2, 0, 0, 1, 1) == SFX_CANCEL);
	assert(sfx_nav_sound(SFX_K_B, 0, 0, 0, 0, 1, 0) == SFX_CANCEL); /* empty library still backs out */
	assert(sfx_nav_sound(SFX_K_B, 2, 2, 0, 0, 0, 1) == SFX_NONE);
	assert(sfx_nav_sound(SFX_K_B, 2, 2, 3, 3, 0, 1) == SFX_NONE);

	/* Overlay (USB Button Layout) triggers. */
	assert(sfx_overlay_sound(SFX_K_UP) == SFX_SCROLL);
	assert(sfx_overlay_sound(SFX_K_DOWN) == SFX_SCROLL);
	assert(sfx_overlay_sound(SFX_K_A) == SFX_SELECT);
	assert(sfx_overlay_sound(SFX_K_LEFT) == SFX_SELECT);
	assert(sfx_overlay_sound(SFX_K_RIGHT) == SFX_SELECT);
	assert(sfx_overlay_sound(SFX_K_B) == SFX_CANCEL);
	assert(sfx_overlay_sound(SFX_K_B | SFX_K_A) == SFX_CANCEL);
	assert(sfx_overlay_sound(0) == SFX_NONE);
}

int main(void)
{
	test_waveforms_and_signatures();
	test_mixer_and_saturation();
	test_navigation_triggers();
	puts("SFX synthesis, mixer, and navigation triggers: all cases passed");
	return 0;
}
