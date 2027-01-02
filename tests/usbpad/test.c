#include "../../source/usbpad.c"
#include <stdio.h>
static int fails = 0;
#define CHECK(name, got, want) do { int g_=(got), w_=(want); printf("%-44s %s (got 0x%x want 0x%x)\n", name, g_==w_?"PASS":"FAIL", g_, w_); if (g_!=w_) fails++; } while (0)

static int run(upad_t *p, const u8 *rep, int n) { memcpy(p->report, rep, n); p->report_len = n; return map_hid(p); }

int main(void) {
	upad_t p;
	/* A: typical SNES-style USB pad, no report id: X,Y 8-bit 0..255, 8 buttons */
	static const u8 dA[] = {
		0x05,0x01, 0x09,0x05, 0xA1,0x01,
		0x15,0x00, 0x26,0xFF,0x00, 0x75,0x08, 0x95,0x02, 0x09,0x30, 0x09,0x31, 0x81,0x02,
		0x05,0x09, 0x19,0x01, 0x29,0x08, 0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x08, 0x81,0x02,
		0xC0 };
	memset(&p, 0, sizeof p);
	CHECK("A parses", parse_hid(&p, dA, sizeof dA), 1);
	CHECK("A no report id", p.rid, -1);
	{ u8 r[] = {0x80,0x80,0x00}; CHECK("A neutral", run(&p, r, 3), 0); }
	{ u8 r[] = {0x80,0x00,0x00}; CHECK("A up", run(&p, r, 3), USBPAD_UP); }
	{ u8 r[] = {0xFF,0x80,0x00}; CHECK("A right", run(&p, r, 3), USBPAD_RIGHT); }
	{ u8 r[] = {0x80,0x80,0x01}; CHECK("A button1 -> A", run(&p, r, 3), USBPAD_A); }
	{ u8 r[] = {0x80,0x80,0x10}; CHECK("A button5 -> tab L", run(&p, r, 3), USBPAD_TABL); }
	{ u8 r[] = {0x80,0x80,0x20}; CHECK("A button6 -> tab R", run(&p, r, 3), USBPAD_TABR); }
	{ u8 r[] = {0x80,0x80,0x40}; CHECK("A button7 -> select", run(&p, r, 3), USBPAD_SELECT); }
	{ u8 r[] = {0x80,0x80,0x80}; CHECK("A button8 -> start", run(&p, r, 3), USBPAD_START); }

	/* B: report id 1, 12 buttons, 4-bit hat 0..7 with null, padding, signed 16-bit axes */
	static const u8 dB[] = {
		0x05,0x01, 0x09,0x05, 0xA1,0x01, 0x85,0x01,
		0x05,0x09, 0x19,0x01, 0x29,0x0C, 0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x0C, 0x81,0x02,
		0x05,0x01, 0x09,0x39, 0x15,0x00, 0x25,0x07, 0x75,0x04, 0x95,0x01, 0x81,0x42,
		0x16,0x00,0x80, 0x26,0xFF,0x7F, 0x75,0x10, 0x95,0x02, 0x09,0x30, 0x09,0x31, 0x81,0x02,
		0xC0 };
	memset(&p, 0, sizeof p);
	CHECK("B parses", parse_hid(&p, dB, sizeof dB), 1);
	CHECK("B report id", p.rid, 1);
	/* bytes: id, btn lo, btn hi(4 bits)|hat(4 bits), x lo, x hi, y lo, y hi */
	{ u8 r[] = {1, 0,0x80, 0,0, 0,0}; CHECK("B hat null + centred", run(&p, r, 7), 0); }
	{ u8 r[] = {1, 0,0x00, 0,0, 0,0}; CHECK("B hat 0 = up", run(&p, r, 7), USBPAD_UP); }
	{ u8 r[] = {1, 0,0x40, 0,0, 0,0}; CHECK("B hat 4 = down", run(&p, r, 7), USBPAD_DOWN); }
	{ u8 r[] = {1, 0,0x30, 0,0, 0,0}; CHECK("B hat 3 = down-right", run(&p, r, 7), USBPAD_DOWN|USBPAD_RIGHT); }
	{ u8 r[] = {1, 0,0x80, 0x00,0x80, 0,0}; CHECK("B x = -32768 -> left", run(&p, r, 7), USBPAD_LEFT); }
	{ u8 r[] = {1, 0,0x80, 0,0, 0xFF,0x7F}; CHECK("B y = +32767 -> down", run(&p, r, 7), USBPAD_DOWN); }
	{ u8 r[] = {1, 0x02,0x80, 0,0, 0,0}; CHECK("B button2 -> A", run(&p, r, 7), USBPAD_A); }
	{ u8 r[] = {1, 0x00,0x81, 0,0, 0,0}; CHECK("B button9 ignored", run(&p, r, 7), 0); }
	pads[0] = p; pads[0].used = 1;
	CHECK("Title sees HID button 9", usbpad_buttons(0), 1 << 8);
	CHECK("Title ignores an unused slot", usbpad_buttons(1), 0);

	/* Trigger thresholds, independent latches and simultaneous bumpers. */
	for (int one = 0; one <= 1; one++) {
		upad_t pad = {0}, other = {0};
		pad.report_len = 20;
		pad.report[0] = one ? 0x20 : 0;
		int (*map)(upad_t *) = one ? map_xbone : map_x360;
		u8 *lt = pad.report + (one ? 6 : 4);
		u8 *rt = lt + (one ? 2 : 1);
		u8 *buttons = pad.report + (one ? 5 : 3);
		int scale = one ? 4 : 1;
		*lt = 63 * scale;
		*rt = 30 * scale;
		CHECK("LT below press, RT at deadzone", map(&pad), 0);
		other = pad;
		if (one) lt[1] = 1;
		*lt = 64 * scale;
		CHECK("LT press threshold", map(&pad), USBPAD_ZL);
		CHECK("Second pad has separate latch", map(&other), 0);
		if (one) lt[1] = 0;
		*lt = 31 * scale;
		*buttons = one ? 0x20 : 2;
		CHECK("LT held through jitter + RB", map(&pad), USBPAD_ZL | USBPAD_TABR);
		*buttons = 0;
		*rt = 255;
		if (one) rt[1] = 3;
		CHECK("Both triggers", map(&pad), USBPAD_ZL | USBPAD_ZR);
		*lt = 30 * scale;
		*rt = 40 * scale;
		if (one) rt[1] = 0;
		*buttons = one ? 0x10 : 1;
		CHECK("LT release, RT held + LB", map(&pad), USBPAD_ZR | USBPAD_TABL);
		*buttons = 0;
		*rt = 30 * scale;
		CHECK("RT release", map(&pad), 0);
		*rt = 63 * scale;
		CHECK("RT below re-arm", map(&pad), 0);
		*rt = 64 * scale;
		if (one) rt[1] = 1;
		CHECK("RT fresh press", map(&pad), USBPAD_ZR);
	}
	/* X360 / DS3 fixed layouts */
	memset(&p, 0, sizeof p);
	{ u8 r[20] = {0x00,0x14,0x01,0x10}; memcpy(p.report,r,20); p.report_len=20; CHECK("X360 up + A", map_x360(&p), USBPAD_UP|USBPAD_A); }
	{ u8 r[20] = {0x00,0x14,0x00,0x02}; memcpy(p.report,r,20); p.report_len=20; CHECK("X360 RB -> tab R", map_x360(&p), USBPAD_TABR); }
	{ u8 r[20] = {0x00,0x14,0x20,0x00}; memcpy(p.report,r,20); p.report_len=20; CHECK("X360 Back -> select", map_x360(&p), USBPAD_SELECT); }
	{ u8 r[20] = {0x00,0x14,0x10,0x00}; memcpy(p.report,r,20); p.report_len=20; CHECK("X360 Start -> start", map_x360(&p), USBPAD_START); }
	{ u8 r[49] = {0x01,0x00,0x40,0x40}; memcpy(p.report,r,49); p.report_len=49; CHECK("DS3 down + cross", map_ds3(&p), USBPAD_DOWN|USBPAD_A); }
	{ u8 r[49] = {0x01,0x00,0x01,0x00}; memcpy(p.report,r,49); p.report_len=49; CHECK("DS3 Select -> select", map_ds3(&p), USBPAD_SELECT); }
	{ u8 r[49] = {0x01,0x00,0x08,0x00}; memcpy(p.report,r,49); p.report_len=49; CHECK("DS3 Start -> start", map_ds3(&p), USBPAD_START); }
	pads[0] = p; pads[0].used = 1; pads[0].kind = KIND_DS3;
	pads[0].report[2] = 0; pads[0].report[3] = 0x90;
	CHECK("Title sees DS3 triangle and square", usbpad_buttons(0), 0x9000);
	pads[0].kind = KIND_X360; pads[0].report[0] = 0; pads[0].report[3] = 0xc0;
	pads[0].report[4] = 255;
	CHECK("Title sees Xbox X, Y and LT", usbpad_buttons(0), 0x1c000);
	CHECK("Unmapped Xbox buttons prevent idle", usbpad_active(), 1);
	memset(pads[0].report, 0, sizeof pads[0].report);
	CHECK("Centred Xbox pad", usbpad_active(), 0);
	pads[0].report[13] = 64;
	CHECK("Xbox right stick prevents idle", usbpad_active(), 1);
	pads[0].kind = KIND_DS3;
	pads[0].report[0] = 1;
	memset(pads[0].report+6, 128, 4);
	CHECK("Centred DS3", usbpad_active(), 0);
	pads[0].report[6] = 80;
	CHECK("DS3 left stick prevents idle", usbpad_active(), 1);
	pads[0].kind = KIND_HID;
	parse_hid(&pads[0], dA, sizeof dA);
	u8 centre[] = {128,128,0};
	run(&pads[0], centre, 3);
	CHECK("Centred HID", usbpad_active(), 0);
	pads[0].report[0] = 175;
	CHECK("HID below navigation threshold", usbpad_active(), 1);
	CHECK("HID activity leaves menu alone", usbpad_slot_keys(0), 0);

	/* HID descriptor length parsing from interface extra bytes (including 4-byte padded) */
	{
		u8 extra[] = { 9, 0x21, 0x11, 0x01, 0x00, 0x01, 0x22, 0x4D, 0x01 };
		usb_interfacedesc id;
		memset(&id, 0, sizeof id);
		id.extra = extra;
		id.extra_size = sizeof extra;
		CHECK("HID extra report length (0x014D)", hid_report_desc_len(&id), 0x014D);
		u8 padded[] = { 5, 0x24, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		                9, 0x21, 0x11, 0x01, 0x00, 0x01, 0x22, 0x5A, 0x00 };
		id.extra = padded;
		id.extra_size = sizeof padded;
		CHECK("HID extra after 4-byte padding (0x005A)", hid_report_desc_len(&id), 0x005A);
	}
	/* OH0 devices share dev_id=0; reject must distinguish by VID/PID */
	{
		usb_device_entry a = { 0, 0x1234, 0x0001, 0 };
		usb_device_entry b = { 0, 0x1234, 0x0002, 0 };
		nrejected = 0;
		reject(&a);
		CHECK("OH0 reject blocks same VID/PID", is_open(&a), 1);
		CHECK("OH0 reject allows other VID/PID", is_open(&b), 0);
	}
	/* X360 read_cb ignores non-input status packets (e.g. 01 03 06 LED status) */
	{
		upad_t xp;
		u8 xbuf[32];
		memset(&xp, 0, sizeof xp);
		xp.used = 1; xp.kind = KIND_X360; xp.fd = -434175965; xp.buf = xbuf;
		memset(xbuf, 0, sizeof xbuf);
		xbuf[0] = 0x00; xbuf[1] = 0x14; xbuf[2] = 0x02; xbuf[3] = 0x10; /* Down + A */
		read_cb(20, &xp);
		CHECK("X360 input packet captured", map_x360(&xp), USBPAD_DOWN|USBPAD_A);
		xbuf[0] = 0x01; xbuf[1] = 0x03; xbuf[2] = 0x06; /* LED status reply */
		read_cb(3, &xp);
		CHECK("X360 LED status does not clobber input", map_x360(&xp), USBPAD_DOWN|USBPAD_A);
		/* Negative USBv5 fd closed on drop() and usbpad_shutdown() */
		xp.buf = NULL;
		fake_close_calls = 0;
		drop(&xp);
		CHECK("Negative USBv5 fd closed on drop", fake_close_calls, 1);

		inited = 1;
		memset(&pads[0], 0, sizeof pads[0]);
		pads[0].used = 1; pads[0].fd = -434175965; pads[0].pending = 0;
		fake_close_calls = 0;
		usbpad_shutdown();
		CHECK("Negative USBv5 fd closed on shutdown", fake_close_calls, 1);
		CHECK("Shutdown clears inited", inited, 0);
	}
	/* Xbox One / Series GIP packets (0x20 input + 0x07 guide) */
	{
		upad_t gp;
		u8 gbuf[32];
		memset(&gp, 0, sizeof gp);
		gp.used = 1; gp.kind = KIND_XBONE; gp.fd = -100; gp.buf = gbuf;
		memset(gbuf, 0, sizeof gbuf);
		gbuf[0] = 0x20; gbuf[4] = 0x10; gbuf[5] = 0x01; /* A + D-pad Up */
		read_cb(18, &gp);
		CHECK("XBOne GIP up + A", map_xbone(&gp), USBPAD_UP|USBPAD_A);
		gbuf[0] = 0x20; gbuf[4] = 0x20; gbuf[5] = 0x20; /* B + RB */
		gbuf[10] = 0x00; gbuf[11] = 0x80; /* left stick X = -32768 -> LEFT */
		read_cb(18, &gp);
		CHECK("XBOne GIP B + RB + stick left", map_xbone(&gp), USBPAD_B|USBPAD_TABR|USBPAD_LEFT);
		memset(gbuf, 0, sizeof gbuf);
		gbuf[0] = 0x20; gbuf[4] = 0x08; /* View -> SELECT */
		read_cb(18, &gp);
		CHECK("XBOne GIP View -> select", map_xbone(&gp), USBPAD_SELECT);
		gbuf[0] = 0x20; gbuf[4] = 0x04; /* Menu -> START */
		read_cb(18, &gp);
		CHECK("XBOne GIP Menu -> start", map_xbone(&gp), USBPAD_START);
		gbuf[0] = 0x20; gbuf[4] = 0x20; gbuf[5] = 0x20;
		gbuf[10] = 0x00; gbuf[11] = 0x80;
		read_cb(18, &gp);
		gbuf[0] = 0x07; gbuf[4] = 0x01; /* Guide down */
		read_cb(6, &gp);
		CHECK("XBOne GIP Guide adds HOME", map_xbone(&gp) & USBPAD_HOME, USBPAD_HOME);
		pads[0] = gp; pads[0].buf = NULL;
		CHECK("XBOne GIP title sees Guide+B+RB", usbpad_buttons(0) != 0, 1);
		gbuf[0] = 0x07; gbuf[4] = 0x00; /* Guide up */
		read_cb(6, &gp);
		CHECK("XBOne GIP Guide release clears HOME", map_xbone(&gp) & USBPAD_HOME, 0);
	}
	/* Extra buttons (X/Square, Y/Triangle) via usbpad_extra() for Game Action Popup */
	{
		memset(pads, 0, sizeof pads);
		pads[0].used = 1; pads[0].kind = KIND_X360; pads[0].report_len = 20;
		pads[0].report[0] = 0x00; pads[0].report[1] = 0x14;
		CHECK("X360 neutral extra=0", usbpad_extra(), 0);
		pads[0].report[3] = 0x40;
		CHECK("X360 X -> USBPAD_X", usbpad_extra(), USBPAD_X);
		pads[0].report[3] = 0x80;
		CHECK("X360 Y -> USBPAD_Y", usbpad_extra(), USBPAD_Y);
		pads[0].kind = KIND_XBONE; pads[0].report_len = 18;
		memset(pads[0].report, 0, sizeof pads[0].report);
		pads[0].report[0] = 0x20; pads[0].report[4] = 0x40;
		CHECK("XBOne X -> USBPAD_X", usbpad_extra(), USBPAD_X);
		pads[0].kind = KIND_DS3; pads[0].report_len = 49;
		memset(pads[0].report, 0, sizeof pads[0].report);
		pads[0].report[0] = 0x01; pads[0].report[3] = 0x80;
		CHECK("DS3 Square -> USBPAD_X", usbpad_extra(), USBPAD_X);
		pads[0].report[3] = 0x10;
		CHECK("DS3 Triangle -> USBPAD_Y", usbpad_extra(), USBPAD_Y);
		memset(pads, 0, sizeof pads);
	}
	/* USB HID Boot-Protocol Keyboard: decoding, Shift/CapsLock, 6KRO rollover, key-repeat & coexistence */
	{
		usbkey_state_t ks;
		usbkey_state_init(&ks);
		usbkey_event_t ev;

		/* Printable ASCII: 'a', 'Z' (LShift), '!' (RShift+1), '/' and '?' */
		u8 r1[8] = { 0x00, 0, 0x04, 0, 0, 0, 0, 0 }; /* 'a' */
		usbkey_state_feed_report(&ks, r1, 8);
		CHECK("KBD 'a' event queued", usbkey_state_pop(&ks, &ev), 1);
		CHECK("KBD 'a' kind CHAR", ev.kind, USBKEY_CHAR);
		CHECK("KBD 'a' char", ev.ch, 'a');

		u8 r2[8] = { USBKEY_MOD_LSHIFT, 0, 0x1D, 0, 0, 0, 0, 0 }; /* 'Z' */
		usbkey_state_feed_report(&ks, r2, 8);
		CHECK("KBD 'Z' queued", usbkey_state_pop(&ks, &ev), 1);
		CHECK("KBD 'Z' char", ev.ch, 'Z');

		u8 r3[8] = { USBKEY_MOD_RSHIFT, 0, 0x1E, 0x38, 0, 0, 0, 0 }; /* '!' and '?' */
		usbkey_state_feed_report(&ks, r3, 8);
		CHECK("KBD RShift+1 -> '!'", usbkey_state_pop(&ks, &ev) && ev.ch == '!', 1);
		CHECK("KBD RShift+/ -> '?'", usbkey_state_pop(&ks, &ev) && ev.ch == '?', 1);

		/* CapsLock toggles letters only, NOT digits/punctuation */
		u8 r_caps[8] = { 0, 0, 0x39, 0, 0, 0, 0, 0 };
		usbkey_state_feed_report(&ks, r_caps, 8);
		CHECK("KBD CapsLock on", ks.capslock, 1);
		CHECK("KBD CapsLock emits no event", usbkey_state_pending(&ks), 0);

		u8 r_ca[8] = { 0, 0, 0x04, 0x1E, 0, 0, 0, 0 }; /* 'A' and '1' */
		usbkey_state_feed_report(&ks, r_ca, 8);
		CHECK("KBD CapsLock 'a' -> 'A'", usbkey_state_pop(&ks, &ev) && ev.ch == 'A', 1);
		CHECK("KBD CapsLock '1' stays '1'", usbkey_state_pop(&ks, &ev) && ev.ch == '1', 1);

		/* Shift + CapsLock -> lowercase letter */
		u8 r_sca[8] = { USBKEY_MOD_LSHIFT, 0, 0x05, 0, 0, 0, 0, 0 }; /* 'b' */
		usbkey_state_feed_report(&ks, r_sca, 8);
		CHECK("KBD Shift+CapsLock 'b' -> 'b'", usbkey_state_pop(&ks, &ev) && ev.ch == 'b', 1);

		/* Turn CapsLock back off */
		usbkey_state_feed_report(&ks, r_caps, 8);
		CHECK("KBD CapsLock off", ks.capslock, 0);

		/* 6-key rollover: hold 'h', add 'i', phantom ErrorRollOver (0x01) must be ignored */
		u8 r_h[8] = { 0, 0, 0x0B, 0, 0, 0, 0, 0 };
		u8 r_hi[8] = { 0, 0, 0x0B, 0x0C, 0, 0, 0, 0 };
		u8 r_err[8] = { 0, 0, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01 };
		u8 r_hi2[8] = { 0, 0, 0x0B, 0x0C, 0x2C, 0, 0, 0 }; /* 'h','i',' ' */
		usbkey_state_feed_report(&ks, r_h, 8);
		usbkey_state_feed_report(&ks, r_hi, 8);
		usbkey_state_feed_report(&ks, r_err, 8);
		usbkey_state_feed_report(&ks, r_hi2, 8);
		CHECK("KBD rollover 1st='h'", usbkey_state_pop(&ks, &ev) && ev.ch == 'h', 1);
		CHECK("KBD rollover 2nd='i'", usbkey_state_pop(&ks, &ev) && ev.ch == 'i', 1);
		CHECK("KBD rollover 3rd=' ' (no re-trigger after phantom)", usbkey_state_pop(&ks, &ev) && ev.ch == ' ', 1);
		CHECK("KBD rollover queue empty", usbkey_state_pending(&ks), 0);

		/* Special keys: Backspace, Enter, Esc, Tab, Arrows */
		u8 r_sp1[8] = { 0, 0, 0x2A, 0x28, 0x29, 0x2B, 0, 0 };
		u8 r_sp2[8] = { 0, 0, 0x50, 0x4F, 0x52, 0x51, 0, 0 };
		usbkey_state_feed_report(&ks, r_sp1, 8);
		usbkey_state_feed_report(&ks, r_sp2, 8);
		CHECK("KBD Backspace", usbkey_state_pop(&ks, &ev) && ev.kind == USBKEY_BACKSPACE, 1);
		CHECK("KBD Enter",     usbkey_state_pop(&ks, &ev) && ev.kind == USBKEY_ENTER, 1);
		CHECK("KBD Esc",       usbkey_state_pop(&ks, &ev) && ev.kind == USBKEY_ESC, 1);
		CHECK("KBD Tab",       usbkey_state_pop(&ks, &ev) && ev.kind == USBKEY_TAB, 1);
		CHECK("KBD Left",      usbkey_state_pop(&ks, &ev) && ev.kind == USBKEY_LEFT, 1);
		CHECK("KBD Right",     usbkey_state_pop(&ks, &ev) && ev.kind == USBKEY_RIGHT, 1);
		CHECK("KBD Up",        usbkey_state_pop(&ks, &ev) && ev.kind == USBKEY_UP, 1);
		CHECK("KBD Down",      usbkey_state_pop(&ks, &ev) && ev.kind == USBKEY_DOWN, 1);

		/* Key repeat after USBKEY_REPEAT_DELAY frames, stops cleanly on release */
		u8 r_bs[8] = { 0, 0, 0x2A, 0, 0, 0, 0, 0 };
		u8 r_up[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
		usbkey_state_feed_report(&ks, r_up, 8);
		usbkey_state_feed_report(&ks, r_bs, 8);
		CHECK("KBD initial Backspace", usbkey_state_pop(&ks, &ev) && ev.kind == USBKEY_BACKSPACE, 1);
		for (int t = 0; t < USBKEY_REPEAT_DELAY - 1; t++) usbkey_state_tick(&ks);
		CHECK("KBD no early repeat", usbkey_state_pending(&ks), 0);
		usbkey_state_tick(&ks);
		CHECK("KBD repeat fires at delay", usbkey_state_pop(&ks, &ev) && ev.kind == USBKEY_BACKSPACE, 1);
		usbkey_state_feed_report(&ks, r_up, 8);
		for (int t = 0; t < 30; t++) usbkey_state_tick(&ks);
		CHECK("KBD repeat stops after release", usbkey_state_pending(&ks), 0);

		/* Coexistence: USB keyboard in kbds[0] does not consume gamepad slots or alter usbpad_count() */
		memset(pads, 0, sizeof pads);
		memset(kbds, 0, sizeof kbds);
		usbkey_reset();
		pads[0].used = 1; pads[0].fd = -100; pads[0].kind = KIND_X360; pads[0].report_len = 20;
		pads[0].report[0] = 0x00; pads[0].report[1] = 0x14; pads[0].report[3] = 0x10; /* A */
		kbds[0].used = 1; kbds[0].fd = -200; kbds[0].gen = 42;
		u8 kpkt[8] = { 0, 0, 0x0A, 0, 0, 0, 0, 0 }; /* 'g' */
		apply_kbd_packet(&kbds[0], 8, kpkt);
		CHECK("Coexist: usbpad_count() ignores kbd", usbpad_count(), 1);
		CHECK("Coexist: usbpad_kbd_count() sees kbd", usbpad_kbd_count(), 1);
		CHECK("Coexist: pad A still mapped", usbpad_slot_keys(0), USBPAD_A);
		CHECK("Coexist: kbd ring buffered packet", kbds[0].rx_head != kbds[0].rx_tail, 1);
		usbkey_feed_report(kbds[0].rx_ring[kbds[0].rx_head], 8);
		kbds[0].rx_head = (u8)((kbds[0].rx_head + 1u) % KBD_RING_CAP);
		CHECK("Coexist: kbd decoded 'g'", usbkey_pop(&ev) && ev.ch == 'g', 1);
		inited = 1;
		fake_close_calls = 0;
		usbpad_shutdown();
		CHECK("Coexist: shutdown closes both pad & kbd", fake_close_calls, 2);
		memset(pads, 0, sizeof pads);
		memset(kbds, 0, sizeof kbds);
	}
	printf(fails ? "\n%d FAILED\n" : "\nALL PASS\n", fails);
	return fails != 0;
}
