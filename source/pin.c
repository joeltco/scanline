#include "pin.h"
#include "menu_nav.h"
#include "wiilink.h"

#ifdef HW_RVL
#pragma GCC optimize("Os")
#include <ogc/lwp_watchdog.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum {
	PIN_HASH_ROUNDS = 256,
	PIN_REVEAL_FRAMES = 10,
	PIN_TAP_FRAMES = 4,
	PIN_SHAKE_FRAMES = 20,
	PIN_ERR_FLASH_FRAMES = 75,
	PIN_GRANT_FRAMES = 28,
	PIN_UPDATE_FRAMES = 38,
};

bool pin_valid_digits(const char *digits)
{
	if (!digits) return false;
	for (int i = 0; i < PIN_LEN; i++) {
		if (digits[i] < '0' || digits[i] > '9') return false;
	}
	return true;
}

void pin_hash_salted(const uint8_t salt[PIN_SALT_LEN],
                     const char digits[PIN_LEN],
                     uint8_t out[PIN_HASH_LEN])
{
	static const uint8_t domain[] = "SCANLINE-PIN-V1:";
	uint8_t sep = ':';
	wiilink_sha256_t ctx;
	wiilink_sha256_init(&ctx);
	wiilink_sha256_update(&ctx, domain, sizeof(domain) - 1u);
	wiilink_sha256_update(&ctx, salt, PIN_SALT_LEN);
	wiilink_sha256_update(&ctx, &sep, 1u);
	wiilink_sha256_update(&ctx, (const uint8_t *)digits, PIN_LEN);
	wiilink_sha256_final(&ctx, out);

	for (int r = 1; r < PIN_HASH_ROUNDS; r++) {
		wiilink_sha256_init(&ctx);
		wiilink_sha256_update(&ctx, out, PIN_HASH_LEN);
		wiilink_sha256_update(&ctx, salt, PIN_SALT_LEN);
		wiilink_sha256_final(&ctx, out);
	}
}

void pin_init_default(pin_store_t *st)
{
	static const uint8_t def_salt[PIN_SALT_LEN] = {
		0x53, 0x43, 0x41, 0x4e, 0x4c, 0x49, 0x4e, 0x45,
		0x32, 0x34, 0x30, 0x50, 0x50, 0x49, 0x4e, 0x31
	};
	memcpy(st->salt, def_salt, PIN_SALT_LEN);
	pin_hash_salted(st->salt, PIN_DEFAULT, st->hash);
	st->custom = false;
}

bool pin_load(pin_store_t *st, const char *path)
{
	pin_init_default(st);
	if (!path || !path[0]) return false;
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	char line[160];
	bool loaded = false;
	while (fgets(line, sizeof(line), f)) {
		char *p = line;
		while (*p == ' ' || *p == '\t') p++;
		if (*p == '#' || *p == '\r' || *p == '\n' || !*p) continue;
		p[strcspn(p, "\r\n")] = 0;
		/* Expected: v1:<32-hex-salt>:<64-hex-hash> */
		if (strncmp(p, "v1:", 3) != 0) continue;
		const char *salt_hex = p + 3;
		if (strlen(salt_hex) < PIN_SALT_LEN * 2 + 1 + PIN_HASH_LEN * 2) continue;
		if (salt_hex[PIN_SALT_LEN * 2] != ':') continue;
		const char *hash_hex = salt_hex + PIN_SALT_LEN * 2 + 1;
		if (strlen(hash_hex) != PIN_HASH_LEN * 2) continue;
		uint8_t salt[PIN_SALT_LEN], hash[PIN_HASH_LEN];
		if (!wiilink_hex_decode(salt_hex, PIN_SALT_LEN * 2, salt, PIN_SALT_LEN)) continue;
		if (!wiilink_hex_decode(hash_hex, PIN_HASH_LEN * 2, hash, PIN_HASH_LEN)) continue;
		memcpy(st->salt, salt, PIN_SALT_LEN);
		memcpy(st->hash, hash, PIN_HASH_LEN);
		st->custom = true;
		loaded = true;
		break;
	}
	fclose(f);
	return loaded;
}

bool pin_save(const pin_store_t *st, const char *path)
{
	if (!st || !path || !path[0]) return false;
	char salt_hex[PIN_SALT_LEN * 2 + 1];
	char hash_hex[PIN_HASH_LEN * 2 + 1];
	wiilink_hex_encode(st->salt, PIN_SALT_LEN, salt_hex);
	wiilink_hex_encode(st->hash, PIN_HASH_LEN, hash_hex);

	char tmp[256];
	int n = snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	if (n < 0 || (size_t)n >= sizeof(tmp)) return false;

	FILE *f = fopen(tmp, "wb");
	if (!f) return false;
	int wrote = fprintf(f, "# Scanline PIN v1 (salted SHA-256)\nv1:%s:%s\n",
	                    salt_hex, hash_hex);
	int fl = fflush(f);
	int cl = fclose(f);
	if (wrote <= 0 || fl != 0 || cl != 0) {
		remove(tmp);
		return false;
	}
	remove(path);
	if (rename(tmp, path) != 0) {
		/* Fallback direct write if rename across FAT fails */
		remove(tmp);
		f = fopen(path, "wb");
		if (!f) return false;
		wrote = fprintf(f, "# Scanline PIN v1 (salted SHA-256)\nv1:%s:%s\n",
		                salt_hex, hash_hex);
		fl = fflush(f);
		cl = fclose(f);
		return wrote > 0 && fl == 0 && cl == 0;
	}
	return true;
}

bool pin_verify(const pin_store_t *st, const char digits[PIN_LEN])
{
	if (!st || !pin_valid_digits(digits)) return false;
	uint8_t cand[PIN_HASH_LEN];
	pin_hash_salted(st->salt, digits, cand);
	return wiilink_ct_eq(cand, st->hash, PIN_HASH_LEN);
}

bool pin_set(pin_store_t *st, const char digits[PIN_LEN], uint32_t entropy)
{
	if (!st || !pin_valid_digits(digits)) return false;
	static uint32_t salt_seq = 0x51a7c0deu;
	salt_seq = salt_seq * 1664525u + 1013904223u + entropy;

	uint64_t t1 = (uint64_t)time(NULL);
#ifdef HW_RVL
	uint64_t t2 = gettime();
#else
	uint64_t t2 = (uint64_t)clock();
#endif
	uint8_t digest[32];
	wiilink_sha256_t ctx;
	wiilink_sha256_init(&ctx);
	wiilink_sha256_update(&ctx, st->salt, PIN_SALT_LEN);
	wiilink_sha256_update(&ctx, st->hash, PIN_HASH_LEN);
	wiilink_sha256_update(&ctx, (const uint8_t *)&salt_seq, sizeof(salt_seq));
	wiilink_sha256_update(&ctx, (const uint8_t *)&entropy, sizeof(entropy));
	wiilink_sha256_update(&ctx, (const uint8_t *)&t1, sizeof(t1));
	wiilink_sha256_update(&ctx, (const uint8_t *)&t2, sizeof(t2));
	wiilink_sha256_final(&ctx, digest);

	memcpy(st->salt, digest, PIN_SALT_LEN);
	pin_hash_salted(st->salt, digits, st->hash);
	st->custom = true;
	return true;
}

void pin_guard_init(pin_guard_t *g, int fps)
{
	g->fail_count = 0;
	g->lockout_frames = 0;
	g->fps = (fps == 50) ? 50 : 60;
}

void pin_guard_tick(pin_guard_t *g)
{
	if (g->lockout_frames > 0) {
		g->lockout_frames--;
		if (g->lockout_frames == 0) g->fail_count = 0;
	}
}

int pin_guard_lockout_secs(const pin_guard_t *g)
{
	if (g->lockout_frames <= 0) return 0;
	int fps = g->fps > 0 ? g->fps : 60;
	return (g->lockout_frames + fps - 1) / fps;
}

void pin_modal_open(pin_modal_t *m, pin_mode_t mode)
{
	memset(m, 0, sizeof(*m));
	m->mode = mode;
	m->step = (mode == PIN_MODE_CHANGE) ? PIN_STEP_CURRENT : PIN_STEP_AUTH;
	m->res = PIN_RES_OPEN;
	m->pending_res = PIN_RES_OPEN;
	m->cur_row = 0;
	m->cur_col = 0;
}

int pin_modal_shake_dx(const pin_modal_t *m)
{
	static const int8_t seq[PIN_SHAKE_FRAMES] = {
		-1, 1, -1, 1, -2, 2, -2, 2, -3, 3, -3, 3, -4, 4, -4, 4, -5, 5, -5, 5
	};
	if (m->shake_timer <= 0) return 0;
	int idx = m->shake_timer - 1;
	if (idx >= PIN_SHAKE_FRAMES) idx = PIN_SHAKE_FRAMES - 1;
	return seq[idx];
}

const char *pin_modal_title(const pin_modal_t *m)
{
	if (m->mode == PIN_MODE_WIIMENU) return "CONSOLE ACCESS";
	if (m->mode == PIN_MODE_HBC) return "HOMEBREW ACCESS";
	switch (m->step) {
	case PIN_STEP_CURRENT: return "CURRENT PIN";
	case PIN_STEP_NEW:     return "NEW PIN";
	case PIN_STEP_CONFIRM: return "CONFIRM PIN";
	default:               return "CHANGE PIN";
	}
}

const char *pin_modal_subtitle(const pin_modal_t *m)
{
	if (m->mode != PIN_MODE_CHANGE) return "ENTER 4-DIGIT PIN";
	switch (m->step) {
	case PIN_STEP_CURRENT: return "ENTER CURRENT PIN";
	case PIN_STEP_NEW:     return "ENTER NEW 4-DIGIT PIN";
	case PIN_STEP_CONFIRM: return "RE-ENTER NEW PIN";
	default:               return "ENTER 4-DIGIT PIN";
	}
}

static void clear_digits(pin_modal_t *m)
{
	memset(m->digits, 0, sizeof(m->digits));
	m->len = 0;
	m->reveal_timer = 0;
}

static void trigger_error(pin_modal_t *m, const char *msg)
{
	m->shake_timer = PIN_SHAKE_FRAMES;
	m->flash_timer = PIN_ERR_FLASH_FRAMES;
	m->flash_kind = PIN_FLASH_ERR;
	snprintf(m->status_msg, sizeof(m->status_msg), "%s", msg);
	clear_digits(m);
}

static sfx_id_t evaluate_pin(pin_modal_t *m, pin_store_t *st, pin_guard_t *g,
                             const char *save_path, uint32_t entropy)
{
	if (m->step == PIN_STEP_AUTH || m->step == PIN_STEP_CURRENT) {
		if (pin_verify(st, m->digits)) {
			g->fail_count = 0;
			g->lockout_frames = 0;
			if (m->step == PIN_STEP_AUTH) {
				m->flash_kind = PIN_FLASH_OK;
				m->flash_timer = PIN_GRANT_FRAMES + 4;
				m->done_timer = PIN_GRANT_FRAMES;
				m->pending_res = PIN_RES_GRANTED;
				snprintf(m->status_msg, sizeof(m->status_msg), "ACCESS GRANTED");
				return SFX_PIN_OK;
			}
			/* Current PIN verified -> advance to NEW PIN step */
			m->step = PIN_STEP_NEW;
			m->flash_kind = PIN_FLASH_NONE;
			m->flash_timer = 0;
			clear_digits(m);
			return SFX_PIN_OK;
		}
		g->fail_count++;
		if (g->fail_count >= PIN_MAX_ATTEMPTS) {
			g->lockout_frames = PIN_LOCKOUT_SECS * (g->fps > 0 ? g->fps : 60);
			trigger_error(m, "TOO MANY ATTEMPTS");
		} else {
			trigger_error(m, "INCORRECT PIN");
		}
		return SFX_PIN_ERR;
	}

	if (m->step == PIN_STEP_NEW) {
		memcpy(m->new_digits, m->digits, PIN_LEN + 1);
		m->step = PIN_STEP_CONFIRM;
		m->flash_kind = PIN_FLASH_NONE;
		m->flash_timer = 0;
		clear_digits(m);
		return SFX_SELECT;
	}

	/* PIN_STEP_CONFIRM */
	if (memcmp(m->digits, m->new_digits, PIN_LEN) != 0) {
		m->step = PIN_STEP_NEW;
		memset(m->new_digits, 0, sizeof(m->new_digits));
		trigger_error(m, "PINS DO NOT MATCH");
		return SFX_PIN_ERR;
	}

	pin_store_t updated = *st;
	pin_set(&updated, m->digits, entropy);
	if (save_path && save_path[0] && !pin_save(&updated, save_path)) {
		m->step = PIN_STEP_NEW;
		memset(m->new_digits, 0, sizeof(m->new_digits));
		trigger_error(m, "SD SAVE FAILED");
		return SFX_PIN_ERR;
	}
	*st = updated;
	g->fail_count = 0;
	g->lockout_frames = 0;
	memset(m->new_digits, 0, sizeof(m->new_digits));
	m->flash_kind = PIN_FLASH_OK;
	m->flash_timer = PIN_UPDATE_FRAMES + 4;
	m->done_timer = PIN_UPDATE_FRAMES;
	m->pending_res = PIN_RES_CHANGED;
	snprintf(m->status_msg, sizeof(m->status_msg), "PIN UPDATED");
	return SFX_PIN_OK;
}

sfx_id_t pin_modal_update(pin_modal_t *m, pin_store_t *st, pin_guard_t *g,
                          int keys, const char *save_path, uint32_t entropy)
{
	pin_guard_tick(g);
	if (m->reveal_timer > 0) m->reveal_timer--;
	if (m->tap_timer > 0) m->tap_timer--;
	if (m->shake_timer > 0) m->shake_timer--;
	if (m->flash_timer > 0) {
		m->flash_timer--;
		if (m->flash_timer == 0) m->flash_kind = PIN_FLASH_NONE;
	}
	if (m->done_timer > 0) {
		m->done_timer--;
		if (m->done_timer == 0) m->res = m->pending_res;
		return SFX_NONE;
	}
	if (m->res != PIN_RES_OPEN) return SFX_NONE;

	/* During lockout, allow B to cancel cleanly, block keypad input. */
	if (g->lockout_frames > 0) {
		if (keys & K_B) {
			m->res = PIN_RES_CANCELLED;
			return SFX_CANCEL;
		}
		if (keys & K_A) {
			m->shake_timer = 10;
			return SFX_PIN_ERR;
		}
		return SFX_NONE;
	}

	/* Allow smooth retry after shake finishes; ignore rapid A during peak shake. */
	if (keys & K_B) {
		if (m->len > 0) {
			m->len--;
			m->digits[m->len] = 0;
			m->reveal_timer = 0;
			return SFX_PIN_DEL;
		}
		if (m->mode == PIN_MODE_CHANGE && m->step == PIN_STEP_CONFIRM) {
			m->step = PIN_STEP_NEW;
			memset(m->new_digits, 0, sizeof(m->new_digits));
			clear_digits(m);
			return SFX_PIN_DEL;
		}
		m->res = PIN_RES_CANCELLED;
		return SFX_CANCEL;
	}

	if (keys & K_UP) {
		m->cur_row = (m->cur_row + 3) % 4;
		return SFX_SCROLL;
	}
	if (keys & K_DOWN) {
		m->cur_row = (m->cur_row + 1) % 4;
		return SFX_SCROLL;
	}
	if (keys & K_LEFT) {
		m->cur_col = (m->cur_col + 2) % 3;
		return SFX_SCROLL;
	}
	if (keys & K_RIGHT) {
		m->cur_col = (m->cur_col + 1) % 3;
		return SFX_SCROLL;
	}

	if ((keys & K_A) && m->shake_timer == 0) {
		static const char keymap[4][3] = {
			{ '1', '2', '3' },
			{ '4', '5', '6' },
			{ '7', '8', '9' },
			{ 'C', '0', 'D' }
		};
		char ch = keymap[m->cur_row][m->cur_col];
		m->tap_timer = PIN_TAP_FRAMES;
		if (ch == 'C') {
			if (m->len > 0) {
				clear_digits(m);
				return SFX_PIN_DEL;
			}
			return SFX_NONE;
		}
		if (ch == 'D') {
			if (m->len > 0) {
				m->len--;
				m->digits[m->len] = 0;
				m->reveal_timer = 0;
				return SFX_PIN_DEL;
			}
			return SFX_NONE;
		}
		if (m->len < PIN_LEN) {
			m->digits[m->len++] = ch;
			m->digits[m->len] = 0;
			m->reveal_timer = (m->len < PIN_LEN) ? PIN_REVEAL_FRAMES : 0;
			if (m->flash_kind == PIN_FLASH_ERR) {
				m->flash_kind = PIN_FLASH_NONE;
				m->flash_timer = 0;
			}
			if (m->len == PIN_LEN) {
				return evaluate_pin(m, st, g, save_path, entropy);
			}
			return SFX_PIN_KEY;
		}
	}

	return SFX_NONE;
}
