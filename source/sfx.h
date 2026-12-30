#ifndef MENU240_SFX_H
#define MENU240_SFX_H

#include <stdint.h>

#define SFX_SAMPLE_RATE 32000u

typedef enum {
	SFX_NONE = 0,
	SFX_SCROLL,
	SFX_SELECT,
	SFX_CANCEL,
	SFX_PIN_KEY,
	SFX_PIN_DEL,
	SFX_PIN_ERR,
	SFX_PIN_OK,
	SFX_COUNT
} sfx_id_t;

/* Navigation key bitmasks (match K_* in main.c). */
enum {
	SFX_K_UP    = 1,
	SFX_K_DOWN  = 2,
	SFX_K_LEFT  = 4,
	SFX_K_RIGHT = 8,
	SFX_K_A     = 16,
	SFX_K_B     = 32,
	SFX_K_TABL   = 64,
	SFX_K_TABR   = 128,
	SFX_K_HOME   = 256,
	SFX_K_SELECT = 32768
};

/* Synthesize all 16-bit mono PCM UI sound buffers into BSS (idempotent). */
void sfx_synth_init(void);

/* Return pointer and sample count of a synthesized clip (NULL if invalid). */
const int16_t *sfx_clip(sfx_id_t id, uint32_t *len_out);

/* Polyphonic mixer controls (caller guards IRQ around calls on Wii). */
void sfx_trigger(sfx_id_t id);
int  sfx_active(void);
void sfx_stop_all(void);

/* Mix active SFX voices onto optional stereo BGM frames (packed hi16|lo16). */
void sfx_mix_stereo_u32(uint32_t *dst, const uint32_t *bgm, uint32_t frames);

/* Pure navigation SFX triggers (shared by main.c and host unit tests). */
sfx_id_t sfx_nav_sound(int keys, int prev_sel, int new_sel,
                       int prev_tab, int new_tab,
                       int can_back, int has_item);
sfx_id_t sfx_overlay_sound(int keys);

#endif
