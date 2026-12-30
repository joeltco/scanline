#ifndef MENU240_PIN_H
#define MENU240_PIN_H

#include <stdbool.h>
#include <stdint.h>
#include "sfx.h"

#define PIN_LEN          4
#define PIN_SALT_LEN     16
#define PIN_HASH_LEN     32
#define PIN_DEFAULT      "0000"
#define PIN_FILE         "sd:/menu240/pin.cfg"
#define PIN_MAX_ATTEMPTS 3
#define PIN_LOCKOUT_SECS 5

typedef struct {
	uint8_t salt[PIN_SALT_LEN];
	uint8_t hash[PIN_HASH_LEN];
	bool custom;
} pin_store_t;

typedef struct {
	int fail_count;
	int lockout_frames;
	int fps;
} pin_guard_t;

typedef enum {
	PIN_MODE_WIIMENU = 0,
	PIN_MODE_HBC,
	PIN_MODE_CHANGE,
} pin_mode_t;

typedef enum {
	PIN_STEP_AUTH = 0,
	PIN_STEP_CURRENT,
	PIN_STEP_NEW,
	PIN_STEP_CONFIRM,
} pin_step_t;

typedef enum {
	PIN_RES_OPEN = 0,
	PIN_RES_CANCELLED,
	PIN_RES_GRANTED,
	PIN_RES_CHANGED,
} pin_res_t;

typedef enum {
	PIN_FLASH_NONE = 0,
	PIN_FLASH_ERR,
	PIN_FLASH_OK,
} pin_flash_t;

typedef struct {
	pin_mode_t mode;
	pin_step_t step;
	pin_res_t res;
	pin_res_t pending_res;
	int cur_row;
	int cur_col;
	char digits[PIN_LEN + 1];
	int len;
	char new_digits[PIN_LEN + 1];
	int reveal_timer;
	int tap_timer;
	int shake_timer;
	int flash_timer;
	pin_flash_t flash_kind;
	int done_timer;
	char status_msg[32];
} pin_modal_t;

/* Pure cryptographic & persistence helpers */
bool pin_valid_digits(const char *digits);
void pin_hash_salted(const uint8_t salt[PIN_SALT_LEN],
                     const char digits[PIN_LEN],
                     uint8_t out[PIN_HASH_LEN]);
void pin_init_default(pin_store_t *st);
bool pin_load(pin_store_t *st, const char *path);
bool pin_save(const pin_store_t *st, const char *path);
bool pin_verify(const pin_store_t *st, const char digits[PIN_LEN]);
bool pin_set(pin_store_t *st, const char digits[PIN_LEN], uint32_t entropy);

/* Persistent anti-brute-force lockout guard */
void pin_guard_init(pin_guard_t *g, int fps);
void pin_guard_tick(pin_guard_t *g);
int  pin_guard_lockout_secs(const pin_guard_t *g);

/* Interactive 3x4 keypad modal state machine */
void pin_modal_open(pin_modal_t *m, pin_mode_t mode);
int  pin_modal_shake_dx(const pin_modal_t *m);
const char *pin_modal_title(const pin_modal_t *m);
const char *pin_modal_subtitle(const pin_modal_t *m);
sfx_id_t pin_modal_update(pin_modal_t *m, pin_store_t *st, pin_guard_t *g,
                          int keys, const char *save_path, uint32_t entropy);

#endif
