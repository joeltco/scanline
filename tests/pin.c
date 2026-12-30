/* Host unit & integration tests for Scanline 4-digit PIN security system. */
#include "../source/pin.h"
#include "../source/menu_nav.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static sfx_id_t tap_digit(pin_modal_t *m, pin_store_t *st, pin_guard_t *g,
                          char digit, const char *path, uint32_t *ent)
{
	int tr = 3, tc = 1; /* '0' */
	if (digit >= '1' && digit <= '9') {
		int n = digit - '1';
		tr = n / 3;
		tc = n % 3;
	}
	while (m->cur_row != tr) {
		sfx_id_t s = pin_modal_update(m, st, g, K_DOWN, path, (*ent)++);
		assert(s == SFX_SCROLL);
	}
	while (m->cur_col != tc) {
		sfx_id_t s = pin_modal_update(m, st, g, K_RIGHT, path, (*ent)++);
		assert(s == SFX_SCROLL);
	}
	return pin_modal_update(m, st, g, K_A, path, (*ent)++);
}

static sfx_id_t enter_pin(pin_modal_t *m, pin_store_t *st, pin_guard_t *g,
                          const char *digits, const char *path, uint32_t *ent)
{
	sfx_id_t last = SFX_NONE;
	for (int i = 0; i < 4; i++) {
		last = tap_digit(m, st, g, digits[i], path, ent);
		if (i < 3) assert(last == SFX_PIN_KEY);
	}
	return last;
}

static void tick_frames(pin_modal_t *m, pin_store_t *st, pin_guard_t *g,
                        int n, const char *path, uint32_t *ent)
{
	for (int i = 0; i < n; i++)
		pin_modal_update(m, st, g, 0, path, (*ent)++);
}

static void test_crypto_and_storage(void)
{
	pin_store_t st;
	pin_init_default(&st);
	assert(!st.custom);
	assert(pin_verify(&st, "0000"));
	assert(!pin_verify(&st, "0001"));
	assert(!pin_verify(&st, "1234"));
	assert(!pin_valid_digits("12a4"));
	assert(!pin_valid_digits("123"));

	/* Salted hashes differ across distinct salts for the exact same PIN. */
	pin_store_t a = st, b = st;
	assert(pin_set(&a, "2468", 111));
	assert(pin_set(&b, "2468", 222));
	assert(a.custom && b.custom);
	assert(memcmp(a.salt, b.salt, PIN_SALT_LEN) != 0);
	assert(memcmp(a.hash, b.hash, PIN_HASH_LEN) != 0);
	assert(pin_verify(&a, "2468") && pin_verify(&b, "2468"));
	assert(!pin_verify(&a, "0000"));

	/* Persist to disk and verify NO plaintext PIN is stored. */
	char dir[] = "/tmp/menu240-pin-test-XXXXXX";
	assert(mkdtemp(dir) != NULL);
	char path[256];
	snprintf(path, sizeof(path), "%s/pin.cfg", dir);
	assert(pin_save(&a, path));

	FILE *f = fopen(path, "rb");
	assert(f != NULL);
	char raw[512] = {0};
	size_t n = fread(raw, 1, sizeof(raw) - 1, f);
	fclose(f);
	assert(n > 40);
	assert(strstr(raw, "2468") == NULL); /* never plaintext */
	assert(strstr(raw, "v1:") != NULL);

	/* Reload cleanly and verify old/new PINs. */
	pin_store_t loaded;
	assert(pin_load(&loaded, path));
	assert(loaded.custom);
	assert(pin_verify(&loaded, "2468"));
	assert(!pin_verify(&loaded, "0000"));

	/* Corrupt file safely falls back to default 0000. */
	f = fopen(path, "wb");
	assert(f != NULL);
	fputs("v1:bad:data\n", f);
	fclose(f);
	assert(!pin_load(&loaded, path));
	assert(!loaded.custom);
	assert(pin_verify(&loaded, "0000"));

	remove(path);
	rmdir(dir);
}

static void test_auth_lockout_and_persistence(void)
{
	pin_store_t st;
	pin_guard_t g;
	pin_modal_t m;
	uint32_t ent = 1;
	pin_init_default(&st);
	pin_guard_init(&g, 60);

	/* Open Wii Menu PIN modal */
	pin_modal_open(&m, PIN_MODE_WIIMENU);
	assert(strcmp(pin_modal_title(&m), "CONSOLE ACCESS") == 0);

	/* Enter 2 digits, backspace with B, clear with CLR, then cancel with B on empty */
	assert(tap_digit(&m, &st, &g, '1', NULL, &ent) == SFX_PIN_KEY);
	assert(tap_digit(&m, &st, &g, '2', NULL, &ent) == SFX_PIN_KEY);
	assert(m.len == 2);
	assert(pin_modal_update(&m, &st, &g, K_B, NULL, ent++) == SFX_PIN_DEL);
	assert(m.len == 1);
	assert(pin_modal_update(&m, &st, &g, K_B, NULL, ent++) == SFX_PIN_DEL);
	assert(m.len == 0);
	assert(pin_modal_update(&m, &st, &g, K_B, NULL, ent++) == SFX_CANCEL);
	assert(m.res == PIN_RES_CANCELLED);

	/* 3 consecutive failed attempts trigger 5-second (300-frame) lockout */
	pin_modal_open(&m, PIN_MODE_HBC);
	assert(strcmp(pin_modal_title(&m), "HOMEBREW ACCESS") == 0);
	for (int attempt = 1; attempt <= 3; attempt++) {
		assert(enter_pin(&m, &st, &g, "9999", NULL, &ent) == SFX_PIN_ERR);
		assert(m.len == 0);
		assert(m.flash_kind == PIN_FLASH_ERR);
		assert(m.shake_timer > 0);
		assert(pin_modal_shake_dx(&m) != 0);
		tick_frames(&m, &st, &g, 25, NULL, &ent);
		assert(pin_modal_shake_dx(&m) == 0);
	}
	assert(g.lockout_frames > 0);
	assert(pin_guard_lockout_secs(&g) == 5);

	/* Closing and reopening modal must NOT clear lockout! */
	assert(pin_modal_update(&m, &st, &g, K_B, NULL, ent++) == SFX_CANCEL);
	assert(m.res == PIN_RES_CANCELLED);
	pin_modal_open(&m, PIN_MODE_WIIMENU);
	assert(pin_guard_lockout_secs(&g) >= 4);
	assert(pin_modal_update(&m, &st, &g, K_A, NULL, ent++) == SFX_PIN_ERR);
	assert(m.len == 0);

	/* Tick out the remaining 5-second lockout */
	tick_frames(&m, &st, &g, 310, NULL, &ent);
	assert(g.lockout_frames == 0);
	assert(g.fail_count == 0);

	/* Valid default PIN 0000 unlocks with SFX_PIN_OK and brief ACCESS GRANTED flash */
	assert(enter_pin(&m, &st, &g, "0000", NULL, &ent) == SFX_PIN_OK);
	assert(m.flash_kind == PIN_FLASH_OK);
	assert(strcmp(m.status_msg, "ACCESS GRANTED") == 0);
	assert(m.res == PIN_RES_OPEN);
	tick_frames(&m, &st, &g, 35, NULL, &ent);
	assert(m.res == PIN_RES_GRANTED);
}

static void test_change_pin_wizard(void)
{
	char dir[] = "/tmp/menu240-pin-chg-XXXXXX";
	assert(mkdtemp(dir) != NULL);
	char path[256];
	snprintf(path, sizeof(path), "%s/pin.cfg", dir);

	pin_store_t st;
	pin_guard_t g;
	pin_modal_t m;
	uint32_t ent = 42;
	pin_init_default(&st);
	pin_guard_init(&g, 60);

	pin_modal_open(&m, PIN_MODE_CHANGE);
	assert(m.step == PIN_STEP_CURRENT);
	assert(strcmp(pin_modal_title(&m), "CURRENT PIN") == 0);

	/* Wrong current PIN rejected */
	assert(enter_pin(&m, &st, &g, "1111", path, &ent) == SFX_PIN_ERR);
	assert(m.step == PIN_STEP_CURRENT);
	tick_frames(&m, &st, &g, 25, path, &ent);

	/* Correct current PIN (0000) advances to NEW PIN */
	assert(enter_pin(&m, &st, &g, "0000", path, &ent) == SFX_PIN_OK);
	assert(m.step == PIN_STEP_NEW);
	assert(strcmp(pin_modal_title(&m), "NEW PIN") == 0);

	/* Enter new PIN 4321 -> advances to CONFIRM PIN */
	assert(enter_pin(&m, &st, &g, "4321", path, &ent) == SFX_SELECT);
	assert(m.step == PIN_STEP_CONFIRM);
	assert(strcmp(pin_modal_title(&m), "CONFIRM PIN") == 0);

	/* Mismatch 4322 rejects and returns cleanly to NEW PIN */
	assert(enter_pin(&m, &st, &g, "4322", path, &ent) == SFX_PIN_ERR);
	assert(strcmp(m.status_msg, "PINS DO NOT MATCH") == 0);
	assert(m.step == PIN_STEP_NEW);
	tick_frames(&m, &st, &g, 25, path, &ent);

	/* Enter 4321 and confirm 4321 -> saves persistently and flashes PIN UPDATED */
	assert(enter_pin(&m, &st, &g, "4321", path, &ent) == SFX_SELECT);
	assert(m.step == PIN_STEP_CONFIRM);
	assert(enter_pin(&m, &st, &g, "4321", path, &ent) == SFX_PIN_OK);
	assert(strcmp(m.status_msg, "PIN UPDATED") == 0);
	tick_frames(&m, &st, &g, 45, path, &ent);
	assert(m.res == PIN_RES_CHANGED);

	/* Reload from disk in fresh store: old 0000 fails, new 4321 succeeds */
	pin_store_t st2;
	assert(pin_load(&st2, path));
	assert(!pin_verify(&st2, "0000"));
	assert(pin_verify(&st2, "4321"));

	remove(path);
	rmdir(dir);
}

int main(void)
{
	test_crypto_and_storage();
	test_auth_lockout_and_persistence();
	test_change_pin_wizard();
	puts("PIN crypto, lockout, and change-PIN wizard: all cases passed");
	return 0;
}
