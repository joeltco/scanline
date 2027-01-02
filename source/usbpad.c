/*
 * USB controller support for MENU240.
 *
 *  - Generic USB HID gamepads: the HID report descriptor is parsed, so any pad that
 *    reports buttons + a hat switch or X/Y axes works (SNES/NES-style USB pads,
 *    8BitDo in D-input mode, DualShock 4, most PC pads).
 *  - Xbox 360 wired (and XInput clones: interface class FF/5D/01).
 *  - PS3 DualShock 3 over USB (needs the 0xF4 enable report).
 *
 * Reads are asynchronous so a pad that sends nothing never stalls the menu.
 */
#include <gccore.h>
#include <ogc/usb.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <malloc.h>
#include <unistd.h>
#include "usbpad.h"
#include "usbkey.h"

#define MAXPADS 4
#define MAXKBDS 2
#define MAXSEEN 16
#define MAXREQS 12
#define MAXKREQS 4
#define MAXWREQS 8
#define KBD_RING_CAP 8
#define MAX_ERR_STREAK 3

enum { KIND_HID, KIND_X360, KIND_DS3, KIND_XBONE };

typedef struct { int off, size; } field_t;

typedef struct {
	u8 buf[64];            /* offset 0: 32-byte aligned for IOS58 DMA */
	volatile int in_flight;
	int slot;
	u32 gen;
	u8 _pad[20];           /* total 96 bytes (multiple of 32) */
} ureq_t;

typedef struct {
	u8 buf[32];            /* offset 0: 32-byte aligned for IOS58 DMA */
	volatile int in_flight;
	u8 _pad[28];           /* total 64 bytes (multiple of 32) */
} uwreq_t;

typedef struct {
	int used;
	u32 gen;
	s32 fd, dev_id;
	u16 vid, pid;
	int kind;
	int iface;
	u8 ep;
	u16 len;
	u8 *buf;               /* kept for unit test compat; live I/O uses req_pool */
	volatile int pending;
	volatile s32 result;
	volatile int removed;
	int err_streak;
	volatile u32 cb_ok, cb_err;
	volatile s32 last_err;
	volatile u8 guide;     /* Xbox One GIP sends Guide button in separate 0x07 packets */
	u8 report[64];
	int report_len;
	int triggers; /* per-pad LT/RT hysteresis */
	/* generic HID layout */
	int rid;               /* report id, or -1 when the device uses none */
	field_t btn[32]; int nbtn;
	field_t hat; int hat_min, hat_max;
	field_t ax, ay; int ax_min, ax_max, ay_min, ay_max;
	/* Z, Rx, Ry, Rz can be sticks or triggers. Learn resting positions. */
	struct { field_t field; int min, max, rest, sampled; } extra[4];
	field_t dp[4];         /* d-pad usages 0x90..0x93: up, down, right, left */
} upad_t;

typedef struct {
	int used;
	u32 gen;
	s32 fd, dev_id;
	u16 vid, pid;
	int iface;
	u8 ep;
	u16 len;
	volatile int pending;
	volatile s32 result;
	volatile int removed;
	int err_streak;
	volatile u32 cb_ok, cb_err;
	volatile s32 last_err;
	volatile s32 last_rc;
	volatile int last_len;
	s32 cfg_rc, proto_rc, set_proto_rc;
	int proto;
	u8 last_rpt[8];
	u8 rx_ring[KBD_RING_CAP][8];
	volatile u8 rx_head, rx_tail;
} ukbd_t;

typedef struct { s32 dev_id; u16 vid, pid; const char *reason; s32 rc; } dev_key_t;
typedef struct { s32 dev_id; u16 vid, pid; int fails; int cooldown; const char *reason; s32 rc; } retry_key_t;

static upad_t pads[MAXPADS];
static ukbd_t kbds[MAXKBDS];
static dev_key_t rejected[MAXSEEN];
static int nrejected = 0;
static retry_key_t retries[MAXSEEN];
static int nretries = 0;
static int inited = 0;
static s32 usb_init_rc = -999;
static int diag_boot_ios = -1, diag_boot_ven = -999, diag_boot_hid = -999, diag_reloaded = 0;
static u32 scan_runs = 0;
static s32 last_list_rc = -999;
static u8 last_list_cnt = 0;
static int scan_timer = 0;
static u32 next_gen = 1;
static ureq_t *req_pool = NULL;
static ureq_t *kreq_pool = NULL;
static uwreq_t *wreq_pool = NULL;

#ifdef HW_RVL
static s32 usb_hid = -1;

static void *usb_alloc(size_t sz)
{
	if (usb_hid < 0) usb_hid = iosCreateHeap(16384);
	if (usb_hid < 0) usb_hid = iosCreateHeap(8192);
	if (usb_hid >= 0) {
		void *p = iosAlloc(usb_hid, (s32)((sz + 31u) & ~31u));
		if (p) return p;
	}
	return memalign(32, (sz + 31u) & ~31u);
}

static void usb_free(void *p)
{
	if (!p) return;
	if (usb_hid >= 0 && (u32)p >= 0x90000000u) iosFree(usb_hid, p);
	else free(p);
}
#else
static void *usb_alloc(size_t sz) { return memalign(32, (sz + 31u) & ~31u); }
static void usb_free(void *p) { free(p); }
#endif

static int ensure_pools(void)
{
	if (!req_pool) {
		req_pool = (ureq_t *)usb_alloc(sizeof(ureq_t) * MAXREQS);
		if (req_pool) memset(req_pool, 0, sizeof(ureq_t) * MAXREQS);
	}
	if (!kreq_pool) {
		kreq_pool = (ureq_t *)usb_alloc(sizeof(ureq_t) * MAXKREQS);
		if (kreq_pool) memset(kreq_pool, 0, sizeof(ureq_t) * MAXKREQS);
	}
	if (!wreq_pool) {
		wreq_pool = (uwreq_t *)usb_alloc(sizeof(uwreq_t) * MAXWREQS);
		if (wreq_pool) memset(wreq_pool, 0, sizeof(uwreq_t) * MAXWREQS);
	}
	return (req_pool != NULL) ? 1 : 0;
}

static ureq_t *alloc_kbd_req(int slot, u32 gen)
{
	if (!ensure_pools() || !kreq_pool) return NULL;
	for (int i = 0; i < MAXKREQS; i++) {
		if (!kreq_pool[i].in_flight) {
			kreq_pool[i].in_flight = 1;
			kreq_pool[i].slot = slot;
			kreq_pool[i].gen = gen;
			memset(kreq_pool[i].buf, 0, sizeof(kreq_pool[i].buf));
#ifdef HW_RVL
			DCFlushRange(kreq_pool[i].buf, 32);
#endif
			return &kreq_pool[i];
		}
	}
	return NULL;
}

static ureq_t *alloc_read_req(int slot, u32 gen)
{
	if (!ensure_pools()) return NULL;
	for (int i = 0; i < MAXREQS; i++) {
		if (!req_pool[i].in_flight) {
			req_pool[i].in_flight = 1;
			req_pool[i].slot = slot;
			req_pool[i].gen = gen;
			memset(req_pool[i].buf, 0, sizeof(req_pool[i].buf));
			return &req_pool[i];
		}
	}
	return NULL;
}

static uwreq_t *alloc_write_req(void)
{
	if (!ensure_pools() || !wreq_pool) return NULL;
	for (int i = 0; i < MAXWREQS; i++) {
		if (!wreq_pool[i].in_flight) {
			wreq_pool[i].in_flight = 1;
			memset(wreq_pool[i].buf, 0, sizeof(wreq_pool[i].buf));
			return &wreq_pool[i];
		}
	}
	return NULL;
}

void usbpad_record_boot(int boot_ios, int boot_ven, int boot_hid, int reloaded)
{
	diag_boot_ios = boot_ios;
	diag_boot_ven = boot_ven;
	diag_boot_hid = boot_hid;
	diag_reloaded = reloaded;
}

/* ---------------------------------------------------------------- HID parse */

static u32 get_bits(const u8 *r, int rlen, field_t f)
{
	if (f.size <= 0) return 0;
	u32 v = 0;
	for (int i = 0; i < f.size && i < 32; i++) {
		int bit = f.off + i;
		if ((bit >> 3) >= rlen) break;
		if (r[bit >> 3] & (1 << (bit & 7))) v |= 1u << i;
	}
	return v;
}

static s32 sext(u32 v, int size, int is_signed)
{
	if (is_signed && size > 0 && size < 32 && (v & (1u << (size - 1)))) return (s32)(v | (~0u << size));
	return (s32)v;
}

static int parse_hid(upad_t *p, const u8 *d, int n)
{
	int page = 0, lmin = 0, lmax = 0, rsize = 0, rcount = 0, rid = -1;
	int usages[64], nus = 0, umin = -1, umax = -1;
	int bitpos = 0;          /* bit offset inside the current report (after the id byte) */
	int chosen_rid = -2;     /* report id we map from */
	int found = 0;

	memset(p->btn, 0, sizeof(p->btn));
	p->nbtn = 0;
	p->hat.size = p->ax.size = p->ay.size = 0;
	memset(p->extra, 0, sizeof(p->extra));
	memset(p->dp, 0, sizeof(p->dp));

	for (int i = 0; i < n;) {
		u8 b = d[i++];
		if (b == 0xFE) { /* long item */
			if (i + 1 >= n) break;
			i += 2 + d[i];
			continue;
		}
		int sz = b & 3; if (sz == 3) sz = 4;
		int type = (b >> 2) & 3, tag = b >> 4;
		u32 uv = 0;
		for (int k = 0; k < sz && i + k < n; k++) uv |= (u32)d[i + k] << (8 * k);
		s32 sv = sz == 1 ? (s8)uv : sz == 2 ? (s16)uv : (s32)uv;
		i += sz;

		if (type == 1) { /* global */
			switch (tag) {
			case 0: page = uv; break;
			case 1: lmin = sv; break;
			case 2: lmax = (lmin >= 0 && sz < 4) ? (s32)uv : sv; break;
			case 7: rsize = uv; break;
			case 8: rid = uv; bitpos = 0; break;
			case 9: rcount = uv; break;
			}
		} else if (type == 2) { /* local */
			switch (tag) {
			case 0: if (nus < 64) usages[nus++] = (sz == 4) ? (int)uv : (page << 16) | uv; break;
			case 1: umin = (page << 16) | uv; break;
			case 2: umax = (page << 16) | uv; break;
			}
		} else if (type == 0) { /* main */
			if (tag == 8) { /* input */
				int constant = uv & 1;
				for (int k = 0; k < rcount; k++) {
					field_t f = { bitpos, rsize };
					int u = -1;
					if (!constant) {
						if (nus) u = usages[k < nus ? k : nus - 1];
						else if (umin >= 0 && umin + k <= umax) u = umin + k;
					}
					if (u >= 0 && (chosen_rid == -2 || chosen_rid == rid)) {
						int up = u >> 16, us = u & 0xFFFF, hit = 1;
						if (up == 0x09 && us >= 1 && us <= 32) {
							p->btn[us - 1] = f;
							if (us > p->nbtn) p->nbtn = us;
						} else if (up == 0x01 && us == 0x39) { p->hat = f; p->hat_min = lmin; p->hat_max = lmax; }
						else if (up == 0x01 && us == 0x30) { p->ax = f; p->ax_min = lmin; p->ax_max = lmax; }
						else if (up == 0x01 && us == 0x31) { p->ay = f; p->ay_min = lmin; p->ay_max = lmax; }
						else if (up == 0x01 && us >= 0x32 && us <= 0x35) {
							int i = us - 0x32;
							p->extra[i].field = f;
							p->extra[i].min = lmin;
							p->extra[i].max = lmax;
						} else if (up == 0x01 && us >= 0x90 && us <= 0x93) p->dp[us - 0x90] = f;
						else hit = 0;
						if (hit) { chosen_rid = rid; found = 1; }
					}
					bitpos += rsize;
				}
			}
			nus = 0; umin = umax = -1;
		}
	}
	p->rid = (chosen_rid >= 0) ? chosen_rid : -1;
	return found;
}

/* ---------------------------------------------------------------- devices */

static s32 write_done_cb(s32 result, void *usrdata)
{
	(void)result;
	uwreq_t *w = (uwreq_t *)usrdata;
	if (w) w->in_flight = 0;
	return 0;
}

static s32 removal_cb(s32 result, void *usrdata)
{
	(void)result;
	uintptr_t tok = (uintptr_t)usrdata;
	int slot = (int)(tok & 0xFu);
	u32 gen = (u32)(tok >> 4);
	if (slot >= 0 && slot < MAXPADS && pads[slot].used && pads[slot].gen == gen)
		pads[slot].removed = 1;
	return 0;
}

static void apply_read_packet(upad_t *p, s32 result, const u8 *buf)
{
	p->result = result;
	if (result > 0) {
		p->cb_ok++;
		int n = result > 64 ? 64 : result;
		if (p->kind == KIND_X360) {
			/* Ignore LED/rumble/headset status reports so held inputs stay intact */
			if (n >= 20 && buf[0] == 0x00 && buf[1] >= 0x14) {
				memcpy(p->report, buf, n);
				p->report_len = n;
			}
		} else if (p->kind == KIND_XBONE) {
			if (buf[0] == 0x07 && n >= 5) {
				p->guide = buf[4] & 1;
			} else if (buf[0] == 0x20 && n >= 18) {
				memcpy(p->report, buf, n);
				p->report_len = n;
			}
		} else if (p->kind != KIND_HID || p->rid < 0 || buf[0] == p->rid) {
			/* only keep the report we mapped (or any for DS3) */
			memcpy(p->report, buf, n);
			p->report_len = n;
		}
	} else {
		p->cb_err++;
		p->last_err = result;
	}
	p->pending = 0;
}

static s32 read_req_cb(s32 result, void *usrdata)
{
	ureq_t *req = (ureq_t *)usrdata;
	if (!req) return 0;
	int slot = req->slot;
	if (slot >= 0 && slot < MAXPADS) {
		upad_t *p = &pads[slot];
		if (p->used && p->gen == req->gen)
			apply_read_packet(p, result, req->buf);
	}
	req->in_flight = 0;
	return 0;
}

static s32 __attribute__((unused)) read_cb(s32 result, void *usrdata)
{
	upad_t *p = (upad_t *)usrdata;
	if (!p->used || !p->buf) {
		p->pending = 0;
		return 0;
	}
	apply_read_packet(p, result, p->buf);
	return 0;
}

static void drop(upad_t *p)
{
	s32 fd = p->fd;
	p->used = 0;
	p->gen = ++next_gen;
	p->pending = 0;
	p->removed = 0;
	p->fd = -1;
	if (fd != -1) USB_CloseDevice(&fd);
	if (p->buf) usb_free(p->buf);
	u32 keep_gen = p->gen;
	memset(p, 0, sizeof(*p));
	p->fd = -1;
	p->gen = keep_gen;
}

static int same_key(s32 dev_id, u16 vid, u16 pid, const usb_device_entry *de)
{
	return dev_id == de->device_id && vid == de->vid && pid == de->pid;
}

static s32 kbd_removal_cb(s32 result, void *usrdata)
{
	(void)result;
	uintptr_t tok = (uintptr_t)usrdata;
	int slot = (int)(tok & 0xFu);
	u32 gen = (u32)(tok >> 4);
	if (slot >= 0 && slot < MAXKBDS && kbds[slot].used && kbds[slot].gen == gen)
		kbds[slot].removed = 1;
	return 0;
}

static void apply_kbd_packet(ukbd_t *k, s32 result, const u8 *buf)
{
	k->result = result;
	k->last_rc = result;
	if (result >= 0) {
		k->cb_ok++;
		int rlen = (result == 0 || result >= 8) ? 8 : (int)result;
		k->last_len = rlen;
		u8 pkt[8];
		memset(pkt, 0, sizeof(pkt));
		memcpy(pkt, buf, (size_t)rlen);
		memcpy(k->last_rpt, pkt, 8);
		u8 next_tail = (u8)((k->rx_tail + 1u) % KBD_RING_CAP);
		if (next_tail != k->rx_head) {
			memcpy(k->rx_ring[k->rx_tail], pkt, 8);
			k->rx_tail = next_tail;
		}
	} else {
		k->cb_err++;
		k->last_err = result;
	}
	k->pending = 0;
}

static s32 kbd_read_req_cb(s32 result, void *usrdata)
{
	ureq_t *req = (ureq_t *)usrdata;
	if (!req) return 0;
#ifdef HW_RVL
	DCInvalidateRange(req->buf, 32);
#endif
	int slot = req->slot;
	if (slot >= 0 && slot < MAXKBDS) {
		ukbd_t *k = &kbds[slot];
		if (k->used && k->gen == req->gen)
			apply_kbd_packet(k, result, req->buf);
	}
	req->in_flight = 0;
	return 0;
}

static void drop_kbd(ukbd_t *k)
{
	s32 fd = k->fd;
	u8 ep = k->ep;
	k->used = 0;
	k->gen = ++next_gen;
	k->pending = 0;
	k->removed = 0;
	k->fd = -1;
	if (fd != -1) {
		USB_ClearHalt(fd, ep);
		USB_CloseDevice(&fd);
	}
	u32 keep_gen = k->gen;
	memset(k, 0, sizeof(*k));
	k->fd = -1;
	k->gen = keep_gen;
	usbkey_set_connected(usbpad_kbd_count() > 0);
}

static int is_open(const usb_device_entry *de)
{
	for (int i = 0; i < MAXPADS; i++)
		if (pads[i].used && same_key(pads[i].dev_id, pads[i].vid, pads[i].pid, de)) return 1;
	for (int i = 0; i < MAXKBDS; i++)
		if (kbds[i].used && same_key(kbds[i].dev_id, kbds[i].vid, kbds[i].pid, de)) return 1;
	for (int i = 0; i < nrejected; i++)
		if (same_key(rejected[i].dev_id, rejected[i].vid, rejected[i].pid, de)) return 1;
	return 0;
}

static void reject_why(const usb_device_entry *de, const char *reason, s32 rc)
{
	if (nrejected < MAXSEEN) {
		rejected[nrejected].dev_id = de->device_id;
		rejected[nrejected].vid = de->vid;
		rejected[nrejected].pid = de->pid;
		rejected[nrejected].reason = reason;
		rejected[nrejected].rc = rc;
		nrejected++;
	}
}

static void __attribute__((unused)) reject(const usb_device_entry *de)
{
	reject_why(de, "rejected", 0);
}

static int retry_should_skip(const usb_device_entry *de)
{
	for (int i = 0; i < nretries; i++) {
		if (same_key(retries[i].dev_id, retries[i].vid, retries[i].pid, de)) {
			if (retries[i].cooldown > 0) {
				retries[i].cooldown--;
				return 1;
			}
			return 0;
		}
	}
	return 0;
}

static void retry_note_fail(const usb_device_entry *de, const char *reason, s32 rc)
{
	for (int i = 0; i < nretries; i++) {
		if (same_key(retries[i].dev_id, retries[i].vid, retries[i].pid, de)) {
			retries[i].fails++;
			retries[i].reason = reason;
			retries[i].rc = rc;
			retries[i].cooldown = (retries[i].fails <= 8) ? 0 : 4;
			return;
		}
	}
	if (nretries < MAXSEEN) {
		retries[nretries].dev_id = de->device_id;
		retries[nretries].vid = de->vid;
		retries[nretries].pid = de->pid;
		retries[nretries].fails = 1;
		retries[nretries].cooldown = 0;
		retries[nretries].reason = reason;
		retries[nretries].rc = rc;
		nretries++;
	}
}

static void retry_clear(const usb_device_entry *de)
{
	int kept = 0;
	for (int i = 0; i < nretries; i++) {
		if (!same_key(retries[i].dev_id, retries[i].vid, retries[i].pid, de))
			retries[kept++] = retries[i];
	}
	nretries = kept;
}

/* Extract the exact HID report descriptor length from the interface's extra
 * descriptors (USB_DT_HID = 0x21, USB_DT_REPORT = 0x22). Many USB gamepads do
 * not answer standalone GET_DESCRIPTOR(HID) requests, so reading it from the
 * already-fetched configuration descriptor avoids a failed size query. */
static int hid_report_desc_len(const usb_interfacedesc *id)
{
	if (!id || !id->extra || id->extra_size < 9) return -1;
	const u8 *p = id->extra;
	int left = id->extra_size;
	while (left >= 2) {
		if (p[0] == 0) { p++; left--; continue; } /* skip USBv5 4-byte alignment padding */
		int len = p[0];
		if (len < 2 || len > left) break;
		if (p[1] == 0x21 && len >= 9) {
			int ndesc = p[5];
			for (int j = 0; j < ndesc && 6 + j * 3 + 3 <= len; j++) {
				if (p[6 + j * 3] == 0x22)
					return p[6 + j * 3 + 1] | (p[6 + j * 3 + 2] << 8);
			}
		}
		p += len;
		left -= len;
	}
	return -1;
}

/* libogc's USB_GetReportDescriptorSize() uses an unaligned stack buffer (rejected
 * by IOS58 with -4) and does not byte-swap little-endian wDescriptorLength on PPC.
 * Query USB_GetHIDDescriptor() into a 32-byte-aligned buffer and parse LE bytes. */
static int fetch_hid_report_desc_len(s32 fd, const usb_interfacedesc *id)
{
	int rsz = hid_report_desc_len(id);
	if (rsz > 0 && rsz <= 1024) return rsz;
	u8 *hd = usb_alloc(32);
	if (!hd) return -1;
	memset(hd, 0, 32);
	if (USB_GetHIDDescriptor(fd, id->bInterfaceNumber, (usb_hiddesc *)hd, 9) >= 0 &&
	    hd[0] >= 9 && hd[1] == 0x21 && hd[5] >= 1 && hd[6] == 0x22) {
		rsz = hd[7] | (hd[8] << 8);
	}
	usb_free(hd);
	return rsz;
}

static void try_open(usb_device_entry *de)
{
	if (retry_should_skip(de)) return;
	upad_t *p = NULL;
	int slot_idx = 0;
	for (int i = 0; i < MAXPADS; i++) if (!pads[i].used) { p = &pads[i]; slot_idx = i; break; }
	ukbd_t *kb = NULL;
	int kslot_idx = 0;
	for (int i = 0; i < MAXKBDS; i++) if (!kbds[i].used) { kb = &kbds[i]; kslot_idx = i; break; }
	if (!p && !kb) return;
	if (!ensure_pools()) return;

	s32 fd = -1;
	s32 open_rc = USB_OpenDevice(de->device_id, de->vid, de->pid, &fd);
	if (open_rc < 0) { retry_note_fail(de, "open_err", open_rc); return; }

	usb_devdesc udd;
	memset(&udd, 0, sizeof(udd));
	s32 desc_rc = USB_GetDescriptors(fd, &udd);
	if (desc_rc < 0 || !udd.configurations) {
		USB_CloseDevice(&fd);
		retry_note_fail(de, "desc_err", desc_rc);
		return;
	}

	if (p) {
		u32 gen = ++next_gen;
		memset(p, 0, sizeof(*p));
		p->fd = -1;
		p->gen = gen;
	}

	int iface = -1, kind = -1, transient_hid_err = 0;
	const char *fail_reason = "no_match_iface";
	s32 fail_rc = 0;
	u8 ep = 0, out_ep = 0; u16 mps = 0;
	int kbd_iface = -1;
	u8 kbd_ep = 0, kbd_cfg = 0, kbd_alt = 0;

	usb_configurationdesc *cfg = &udd.configurations[0];
	for (int i = 0; i < cfg->bNumInterfaces && kind < 0; i++) {
		usb_interfacedesc *id = &cfg->interfaces[i];

		/* Detect standard USB HID boot-protocol keyboard (wired & 2.4 GHz dongles) */
		if (id->bInterfaceClass == USB_CLASS_HID && id->bInterfaceProtocol == USB_PROTOCOL_KEYBOARD) {
			if (kbd_iface < 0) {
				for (int e = 0; e < id->bNumEndpoints; e++) {
					usb_endpointdesc *ed = &id->endpoints[e];
					if ((ed->bmAttributes & 3) == USB_ENDPOINT_INTERRUPT &&
					    (ed->bEndpointAddress & USB_ENDPOINT_IN)) {
						kbd_iface = id->bInterfaceNumber;
						kbd_cfg = cfg->bConfigurationValue;
						kbd_alt = id->bAlternateSetting;
						kbd_ep = ed->bEndpointAddress;
						break;
					}
				}
			}
			continue;
		}

		if (!p) continue;
		int k = -1;
		if (de->vid == 0x054C && de->pid == 0x0268) k = KIND_DS3;
		else if (id->bInterfaceClass == 0xFF && id->bInterfaceSubClass == 0x5D && id->bInterfaceProtocol == 0x01) k = KIND_X360;
		else if (id->bInterfaceClass == 0xFF && id->bInterfaceSubClass == 0x47 && id->bInterfaceProtocol == 0xD0) k = KIND_XBONE;
		else if (id->bInterfaceClass == USB_CLASS_HID && id->bInterfaceProtocol != 1 /* keyboard */ && id->bInterfaceProtocol != 2 /* mouse */) k = KIND_HID;
		if (k < 0) continue;

		u8 cand_ep = 0, cand_out = 0; u16 cand_mps = 0;
		for (int e = 0; e < id->bNumEndpoints; e++) {
			usb_endpointdesc *ed = &id->endpoints[e];
			if ((ed->bmAttributes & 3) != USB_ENDPOINT_INTERRUPT) continue;
			if ((ed->bEndpointAddress & USB_ENDPOINT_IN) && !cand_ep) {
				cand_ep = ed->bEndpointAddress; cand_mps = ed->wMaxPacketSize;
			} else if (!(ed->bEndpointAddress & USB_ENDPOINT_IN) && !cand_out) {
				cand_out = ed->bEndpointAddress;
			}
		}
		if (!cand_ep) { fail_reason = "no_intr_in_ep"; continue; }

		if (k == KIND_HID) {
			int rsz = fetch_hid_report_desc_len(fd, id);
			u8 *rd = usb_alloc(1024);
			int ok = 0;
			if (rd) {
				int tries[3], ntries = 0;
				if (rsz > 0 && rsz <= 1024) tries[ntries++] = rsz;
				if (rsz != 256) tries[ntries++] = 256;
				if (rsz != 512) tries[ntries++] = 512;
				for (int t = 0; t < ntries && !ok; t++) {
					memset(rd, 0, 1024);
					int got = USB_GetReportDescriptor(fd, id->bInterfaceNumber, rd, tries[t]);
					fail_rc = got;
					if (got >= 0)
						ok = parse_hid(p, rd, got > 0 ? got : tries[t]);
				}
				usb_free(rd);
			} else {
				transient_hid_err = 1;
			}
			if (!ok) {
				if (fail_rc < 0) transient_hid_err = 1;
				fail_reason = fail_rc < 0 ? "rdesc_err" : "hid_parse_fail";
				continue; /* composite HID device: keep checking remaining interfaces */
			}
		}

		ep = cand_ep; out_ep = cand_out; mps = cand_mps;
		iface = id->bInterfaceNumber; kind = k;
	}
	USB_FreeDescriptors(&udd);

	if (kind < 0 && kbd_iface >= 0 && kb) {
		retry_clear(de);

		/* Match libogc libwiikeyboard/usbkeyboard.c proven IOS58 init sequence:
		 * 1) Check/set USB configuration and alternate interface when needed.
		 * 2) Query GET_PROTOCOL into a 32-byte-aligned IOS heap buffer first;
		 *    only send SET_PROTOCOL(0) if not already in Boot Protocol.
		 * 3) Deliberately omit SET_IDLE(0) — libwiikeyboard does not send it and
		 *    Semico (1a2c) composite keyboards stall/silence EP 0x81 on SET_IDLE(0).
		 */
		u8 conf = 0;
		s32 cfg_rc = USB_GetConfiguration(fd, &conf);
		if (cfg_rc >= 0 && kbd_cfg != 0 && conf != kbd_cfg)
			cfg_rc = USB_SetConfiguration(fd, kbd_cfg);
		if (kbd_alt != 0)
			USB_SetAlternativeInterface(fd, (u8)kbd_iface, kbd_alt);

		s32 proto_rc = -1;
		s32 set_proto_rc = 0;
		int cur_proto = -1;
		u8 *pbuf = (u8 *)usb_alloc(32);
		if (pbuf) {
			memset(pbuf, 0xFF, 32);
#ifdef HW_RVL
			DCFlushRange(pbuf, 32);
#endif
			proto_rc = USB_WriteCtrlMsg(fd, USB_REQTYPE_INTERFACE_GET, USB_REQ_GETPROTOCOL,
			                            0, (u16)kbd_iface, 1, pbuf);
#ifdef HW_RVL
			DCInvalidateRange(pbuf, 32);
#endif
			if (proto_rc >= 0) cur_proto = (int)pbuf[0];
			usb_free(pbuf);
		}
		if (cur_proto != 0) {
			set_proto_rc = USB_WriteCtrlMsg(fd, USB_REQTYPE_INTERFACE_SET, USB_REQ_SETPROTOCOL,
			                                0, (u16)kbd_iface, 0, NULL);
		}

		u32 kgen = ++next_gen;
		memset(kb, 0, sizeof(*kb));
		kb->used = 1;
		kb->gen = kgen;
		kb->fd = fd;
		kb->dev_id = de->device_id;
		kb->vid = de->vid;
		kb->pid = de->pid;
		kb->iface = kbd_iface;
		kb->ep = kbd_ep;
		kb->len = 8; /* Fixed 8-byte Boot Protocol reads (matches usbkeyboard.c) */
		kb->cfg_rc = cfg_rc;
		kb->proto_rc = proto_rc;
		kb->set_proto_rc = set_proto_rc;
		kb->proto = cur_proto;
		kb->result = 0;
		kb->last_rc = 0;
		kb->last_len = 0;
		kb->pending = 0;
		kb->removed = 0;
		kb->err_streak = 0;

		USB_DeviceRemovalNotifyAsync(kb->fd, kbd_removal_cb,
			(void *)(uintptr_t)((kb->gen << 4) | ((u32)kslot_idx & 0xFu)));
		usbkey_set_connected(true);
		return;
	}

	if (kind < 0 || !p) {
		USB_CloseDevice(&fd);
		if (kbd_iface >= 0 && !kb) {
			/* Keyboard slot full — do not permanently reject */
			return;
		}
		if (transient_hid_err)
			retry_note_fail(de, fail_reason, fail_rc);
		else
			reject_why(de, fail_reason, fail_rc);
		return;
	}

	p->fd = fd;
	retry_clear(de);

	if (kind == KIND_DS3) {
		u8 *en = usb_alloc(32);
		if (en) {
			memset(en, 0, 32);
			en[0] = 0x42; en[1] = 0x0c; en[2] = 0; en[3] = 0;
			/* HID SET_REPORT, feature report 0xF4: start sending input reports */
			USB_WriteCtrlMsg(p->fd, 0x21, 0x09, 0x03F4, iface, 4, en);
			usb_free(en);
		}
	} else if (kind == KIND_X360 && out_ep) {
		/* Set solid player LED (0x06..0x09) using IRQ-safe static pool */
		uwreq_t *led = alloc_write_req();
		if (led) {
			led->buf[0] = 0x01; led->buf[1] = 0x03; led->buf[2] = (u8)(0x06 + slot_idx);
			if (USB_WriteIntrMsgAsync(p->fd, out_ep, 3, led->buf, write_done_cb, led) < 0)
				led->in_flight = 0;
		}
	} else if (kind == KIND_XBONE && out_ep) {
		/* GIP power-on command so Xbox One / Series controllers start sending 0x20 input packets */
		uwreq_t *init = alloc_write_req();
		if (init) {
			init->buf[0] = 0x05; init->buf[1] = 0x20; init->buf[2] = 0x00;
			init->buf[3] = 0x01; init->buf[4] = 0x00;
			if (USB_WriteIntrMsgAsync(p->fd, out_ep, 5, init->buf, write_done_cb, init) < 0)
				init->in_flight = 0;
		}
	}

	p->used = 1;
	p->dev_id = de->device_id;
	p->vid = de->vid; p->pid = de->pid;
	p->kind = kind;
	p->iface = iface;
	p->ep = ep;
	p->len = mps ? (mps > 64 ? 64 : mps) : 64;
	p->result = 0;
	p->pending = 0;
	p->removed = 0;
	p->err_streak = 0;

	USB_DeviceRemovalNotifyAsync(p->fd, removal_cb,
		(void *)(uintptr_t)((p->gen << 4) | ((u32)slot_idx & 0xFu)));
}

void usbpad_init(void)
{
	usb_init_rc = USB_Initialize();
	ensure_pools();
	for (int i = 0; i < MAXPADS; i++) {
		memset(&pads[i], 0, sizeof(pads[i]));
		pads[i].fd = -1;
		pads[i].gen = ++next_gen;
	}
	for (int i = 0; i < MAXKBDS; i++) {
		memset(&kbds[i], 0, sizeof(kbds[i]));
		kbds[i].fd = -1;
		kbds[i].gen = ++next_gen;
	}
	usbkey_reset();
	nrejected = 0;
	nretries = 0;
	inited = 1;
	scan_timer = 0;
}

static void scan(void)
{
	scan_runs++;
	usb_device_entry list[16];
	u8 cnt = 0;
	last_list_rc = USB_GetDeviceList(list, 16, 0, &cnt);
	if (last_list_rc < 0) return;
	last_list_cnt = cnt;
	/* forget pads that were unplugged — even if an async read is pending */
	for (int i = 0; i < MAXPADS; i++) {
		if (!pads[i].used) continue;
		int present = 0;
		for (int k = 0; k < cnt; k++)
			if (same_key(pads[i].dev_id, pads[i].vid, pads[i].pid, &list[k])) present = 1;
		if (!present) drop(&pads[i]);
	}
	/* forget USB keyboards that were unplugged */
	for (int i = 0; i < MAXKBDS; i++) {
		if (!kbds[i].used) continue;
		int present = 0;
		for (int k = 0; k < cnt; k++)
			if (same_key(kbds[i].dev_id, kbds[i].vid, kbds[i].pid, &list[k])) present = 1;
		if (!present) drop_kbd(&kbds[i]);
	}
	/* prune rejected devices that were unplugged so replugging retries cleanly */
	int kept = 0;
	for (int i = 0; i < nrejected; i++) {
		int present = 0;
		for (int k = 0; k < cnt; k++)
			if (same_key(rejected[i].dev_id, rejected[i].vid, rejected[i].pid, &list[k])) present = 1;
		if (present) rejected[kept++] = rejected[i];
	}
	nrejected = kept;
	int rkept = 0;
	for (int i = 0; i < nretries; i++) {
		int present = 0;
		for (int k = 0; k < cnt; k++)
			if (same_key(retries[i].dev_id, retries[i].vid, retries[i].pid, &list[k])) present = 1;
		if (present) retries[rkept++] = retries[i];
	}
	nretries = rkept;
	for (int k = 0; k < cnt; k++)
		if (!is_open(&list[k])) try_open(&list[k]);
}

/* ---------------------------------------------------------------- mapping */

static int map_hid(upad_t *p)
{
	const u8 *r = p->report;
	int rl = p->report_len;
	if (p->rid >= 0) { r++; rl--; }  /* report id prefix */
	if (rl <= 0) return 0;
	int k = 0;

	if (p->hat.size) {
		int v = (int)get_bits(r, rl, p->hat) - p->hat_min;
		int range = p->hat_max - p->hat_min + 1;
		if (range == 8 && v >= 0 && v < 8) {
			static const int hm[8] = { USBPAD_UP, USBPAD_UP | USBPAD_RIGHT, USBPAD_RIGHT, USBPAD_DOWN | USBPAD_RIGHT,
			                           USBPAD_DOWN, USBPAD_DOWN | USBPAD_LEFT, USBPAD_LEFT, USBPAD_UP | USBPAD_LEFT };
			k |= hm[v];
		} else if (range == 4 && v >= 0 && v < 4) {
			static const int hm4[4] = { USBPAD_UP, USBPAD_RIGHT, USBPAD_DOWN, USBPAD_LEFT };
			k |= hm4[v];
		}
	}
	if (p->ax.size) {
		s32 v = sext(get_bits(r, rl, p->ax), p->ax.size, p->ax_min < 0);
		s32 c = (p->ax_min + p->ax_max) / 2, t = (p->ax_max - p->ax_min) * 3 / 10;
		if (t > 0) { if (v < c - t) k |= USBPAD_LEFT; else if (v > c + t) k |= USBPAD_RIGHT; }
	}
	if (p->ay.size) {
		s32 v = sext(get_bits(r, rl, p->ay), p->ay.size, p->ay_min < 0);
		s32 c = (p->ay_min + p->ay_max) / 2, t = (p->ay_max - p->ay_min) * 3 / 10;
		if (t > 0) { if (v < c - t) k |= USBPAD_UP; else if (v > c + t) k |= USBPAD_DOWN; }
	}
	if (get_bits(r, rl, p->dp[0])) k |= USBPAD_UP;
	if (get_bits(r, rl, p->dp[1])) k |= USBPAD_DOWN;
	if (get_bits(r, rl, p->dp[2])) k |= USBPAD_RIGHT;
	if (get_bits(r, rl, p->dp[3])) k |= USBPAD_LEFT;

	/* face buttons 1-4 confirm, 5/6 (shoulders) switch online tabs, 7=select (System), 8=start */
	for (int b = 0; b < p->nbtn && b < 16; b++) {
		if (!p->btn[b].size || !get_bits(r, rl, p->btn[b])) continue;
		if (b <= 3) k |= USBPAD_A;
		else if (b == 4) k |= USBPAD_TABL;
		else if (b == 5) k |= USBPAD_TABR;
		else if (b == 6) k |= USBPAD_SELECT;
		else if (b == 7) k |= USBPAD_START;
	}
	return k;
}

/* Normalize both Xbox report formats to eight bits. */
static int map_triggers(upad_t *p, int lt, int rt)
{
	int left = lt >= 64 || (lt > 30 && (p->triggers & USBPAD_ZL));
	int right = rt >= 64 || (rt > 30 && (p->triggers & USBPAD_ZR));
	p->triggers = (left ? USBPAD_ZL : 0) | (right ? USBPAD_ZR : 0);
	return p->triggers;
}

static int map_x360(upad_t *p)
{
	const u8 *r = p->report;
	if (p->report_len < 4 || r[0] != 0x00) return 0;
	int k = 0;
	if (r[2] & 0x01) k |= USBPAD_UP;
	if (r[2] & 0x02) k |= USBPAD_DOWN;
	if (r[2] & 0x04) k |= USBPAD_LEFT;
	if (r[2] & 0x08) k |= USBPAD_RIGHT;
	if (r[2] & 0x20) k |= USBPAD_SELECT; /* back / select */
	if (r[2] & 0x10) k |= USBPAD_START;  /* start */
	if (r[3] & 0x01) k |= USBPAD_TABL;   /* LB */
	if (r[3] & 0x02) k |= USBPAD_TABR;   /* RB */
	if (r[3] & 0x04) k |= USBPAD_HOME;   /* guide */
	if (r[3] & 0x10) k |= USBPAD_A;      /* A */
	if (r[3] & 0x20) k |= USBPAD_B;      /* B */
	if (p->report_len >= 6) k |= map_triggers(p, r[4], r[5]);
	if (p->report_len >= 10) {
		s16 lx = (s16)(r[6] | (r[7] << 8)), ly = (s16)(r[8] | (r[9] << 8));
		if (lx < -16000) k |= USBPAD_LEFT;
		if (lx >  16000) k |= USBPAD_RIGHT;
		if (ly >  16000) k |= USBPAD_UP;
		if (ly < -16000) k |= USBPAD_DOWN;
	}
	return k;
}

static int map_ds3(upad_t *p)
{
	const u8 *r = p->report;
	if (p->report_len < 5 || r[0] != 0x01) return 0;
	int k = 0;
	if (r[2] & 0x10) k |= USBPAD_UP;
	if (r[2] & 0x20) k |= USBPAD_RIGHT;
	if (r[2] & 0x40) k |= USBPAD_DOWN;
	if (r[2] & 0x80) k |= USBPAD_LEFT;
	if (r[2] & 0x01) k |= USBPAD_SELECT; /* select */
	if (r[2] & 0x08) k |= USBPAD_START;  /* start */
	if (r[3] & 0x04) k |= USBPAD_TABL;   /* L1 */
	if (r[3] & 0x08) k |= USBPAD_TABR;   /* R1 */
	if (r[3] & 0x40) k |= USBPAD_A;      /* cross */
	if (r[3] & 0x20) k |= USBPAD_B;      /* circle */
	if (r[4] & 0x01) k |= USBPAD_HOME;   /* PS */
	return k;
}

static int map_xbone(upad_t *p)
{
	const u8 *r = p->report;
	int k = p->guide ? USBPAD_HOME : 0;
	if (p->report_len < 6 || r[0] != 0x20) return k;
	if (r[5] & 0x01) k |= USBPAD_UP;
	if (r[5] & 0x02) k |= USBPAD_DOWN;
	if (r[5] & 0x04) k |= USBPAD_LEFT;
	if (r[5] & 0x08) k |= USBPAD_RIGHT;
	if (r[4] & 0x08) k |= USBPAD_SELECT; /* view / back */
	if (r[4] & 0x04) k |= USBPAD_START;  /* menu / start */
	if (r[5] & 0x10) k |= USBPAD_TABL;   /* LB */
	if (r[5] & 0x20) k |= USBPAD_TABR;   /* RB */
	if (r[4] & 0x10) k |= USBPAD_A;      /* A */
	if (r[4] & 0x20) k |= USBPAD_B;      /* B */
	if (p->report_len >= 10) k |= map_triggers(p, (r[6] | r[7] << 8) >> 2, (r[8] | r[9] << 8) >> 2);
	if (p->report_len >= 14) {
		s16 lx = (s16)(r[10] | (r[11] << 8)), ly = (s16)(r[12] | (r[13] << 8));
		if (lx < -16000) k |= USBPAD_LEFT;
		if (lx >  16000) k |= USBPAD_RIGHT;
		if (ly >  16000) k |= USBPAD_UP;
		if (ly < -16000) k |= USBPAD_DOWN;
	}
	return k;
}

int usbpad_ready(int slot)
{
	return slot >= 0 && slot < MAXPADS && pads[slot].used && pads[slot].report_len > 0;
}

int usbpad_slot_keys(int slot)
{
	if (!usbpad_ready(slot)) return 0;
	upad_t *p = &pads[slot];
	switch (p->kind) {
	case KIND_HID:   return map_hid(p);
	case KIND_X360:  return map_x360(p);
	case KIND_DS3:   return map_ds3(p);
	case KIND_XBONE: return map_xbone(p);
	}
	return 0;
}

int usbpad_extra(void)
{
	int extra = 0;
	for (int i = 0; i < MAXPADS; i++) {
		if (!usbpad_ready(i)) continue;
		const upad_t *p = &pads[i];
		const u8 *r = p->report;
		int n = p->report_len;
		if (p->kind == KIND_X360 && n >= 4 && r[0] == 0x00) {
			if (r[3] & 0x40) extra |= USBPAD_X;
			if (r[3] & 0x80) extra |= USBPAD_Y;
		} else if (p->kind == KIND_XBONE && n >= 6 && r[0] == 0x20) {
			if (r[4] & 0x40) extra |= USBPAD_X;
			if (r[4] & 0x80) extra |= USBPAD_Y;
		} else if (p->kind == KIND_DS3 && n >= 5 && r[0] == 0x01) {
			if (r[3] & 0x80) extra |= USBPAD_X; /* square */
			if (r[3] & 0x10) extra |= USBPAD_Y; /* triangle */
		}
	}
	return extra;
}

/* The title accepts even buttons that have no menu action, such as X/Y,
   stick clicks and the higher numbered buttons on generic HID pads. */
unsigned usbpad_buttons(int slot)
{
	if (!usbpad_ready(slot)) return 0;
	const upad_t *p = &pads[slot];
	const u8 *r = p->report;
	int n = p->report_len;
	if (p->kind == KIND_X360) {
		if (n < 4 || r[0] != 0) return 0;
		unsigned bits = r[2] | (r[3] << 8);
		if (n >= 6 && r[4] > 30) bits |= 1u << 16;
		if (n >= 6 && r[5] > 30) bits |= 1u << 17;
		return bits;
	}
	if (p->kind == KIND_XBONE) {
		unsigned bits = p->guide ? (1u << 16) : 0;
		if (n >= 6 && r[0] == 0x20) {
			bits |= (unsigned)(r[4] | (r[5] << 8));
			if (n >= 10) {
				u16 lt = (u16)(r[6] | (r[7] << 8)), rt = (u16)(r[8] | (r[9] << 8));
				if (lt > 128) bits |= 1u << 17;
				if (rt > 128) bits |= 1u << 18;
			}
		}
		return bits;
	}
	if (p->kind == KIND_DS3)
		return n >= 5 && r[0] == 1 ? r[2] | (r[3] << 8) | ((r[4] & 1) << 16) : 0;
	if (p->rid >= 0) { r++; n--; }
	unsigned bits = 0;
	for (int i = 0; i < p->nbtn; i++)
		if (get_bits(r, n, p->btn[i])) bits |= 1u << i;
	return bits;
}

/* Include unmapped controls and a smaller dead zone than menu navigation. */
static int axis_active(const u8 *r, int n, field_t f, int min, int max, int rest)
{
	if (f.size <= 0 || f.off + f.size > n*8) return 0;
	int v = sext(get_bits(r, n, f), f.size, min < 0);
	long long limit = ((long long)max - min) / 8;
	return v < rest - limit || v > rest + limit;
}

int usbpad_active(void)
{
	for (int i = 0; i < MAXPADS; i++) {
		if (!usbpad_ready(i)) continue;
		if (usbpad_buttons(i)) return 1;
		upad_t *p = &pads[i];
		const u8 *r = p->report;
		int n = p->report_len;
		if (p->kind == KIND_X360 && r[0] == 0) {
			for (int j = 6; j < 14 && j+1 < n; j += 2) {
				s16 v = (s16)(r[j] | (r[j+1] << 8));
				if (v < -8000 || v > 8000) return 1;
			}
		} else if (p->kind == KIND_XBONE && r[0] == 0x20) {
			for (int j = 10; j < 18 && j+1 < n; j += 2) {
				s16 v = (s16)(r[j] | (r[j+1] << 8));
				if (v < -8000 || v > 8000) return 1;
			}
		} else if (p->kind == KIND_DS3 && r[0] == 1 && n >= 10) {
			for (int j = 6; j < 10; j++)
				if (r[j] < 96 || r[j] > 159) return 1;
		} else if (p->kind == KIND_HID) {
			if (p->rid >= 0) { r++; n--; }
			if (axis_active(r, n, p->ax, p->ax_min, p->ax_max, (p->ax_min+p->ax_max)/2) ||
			    axis_active(r, n, p->ay, p->ay_min, p->ay_max, (p->ay_min+p->ay_max)/2)) return 1;
			for (int j = 0; j < 4; j++) {
				field_t f = p->extra[j].field;
				if (!f.size || f.off + f.size > n*8) continue;
				if (!p->extra[j].sampled) {
					p->extra[j].rest = sext(get_bits(r, n, f), f.size, p->extra[j].min < 0);
					p->extra[j].sampled = 1;
				}
				if (axis_active(r, n, f, p->extra[j].min, p->extra[j].max, p->extra[j].rest)) return 1;
			}
		}
	}
	return 0;
}

int usbpad_read(void)
{
	if (!inited) return 0;
	int need_scan = 0;
	for (int i = 0; i < MAXPADS; i++) {
		upad_t *p = &pads[i];
		if (p->used && p->removed) {
			drop(p);
			need_scan = 1;
		}
	}
	for (int i = 0; i < MAXKBDS; i++) {
		ukbd_t *kb = &kbds[i];
		if (kb->used && kb->removed) {
			drop_kbd(kb);
			need_scan = 1;
		}
	}
	if (need_scan || --scan_timer <= 0) {
		scan();
		scan_timer = (usbpad_count() || usbpad_kbd_count()) ? 60 : 15;
	}
	int k = 0;
	for (int i = 0; i < MAXPADS; i++) {
		upad_t *p = &pads[i];
		if (!p->used) continue;
		if (p->removed) { drop(p); scan_timer = 0; continue; }
		if (!p->pending) {
			if (p->result > 0) {
				p->err_streak = 0;
				p->result = 0;
			} else if (p->result < 0) {
				s32 err = p->result;
				p->result = 0;
				p->err_streak++;
				if (err == -6 || p->err_streak >= MAX_ERR_STREAK) {
					drop(p);
					scan_timer = 0;
					continue;
				}
				USB_ClearHalt(p->fd, p->ep);
			}
			ureq_t *req = alloc_read_req(i, p->gen);
			if (req) {
				p->pending = 1;
				if (USB_ReadIntrMsgAsync(p->fd, p->ep, p->len, req->buf, read_req_cb, req) < 0) {
					req->in_flight = 0;
					p->pending = 0;
					p->err_streak++;
					if (p->err_streak >= MAX_ERR_STREAK) {
						drop(p);
						scan_timer = 0;
						continue;
					}
					USB_ClearHalt(p->fd, p->ep);
				}
			}
		}
		if (p->report_len <= 0) continue;
		switch (p->kind) {
		case KIND_HID:   k |= map_hid(p);   break;
		case KIND_X360:  k |= map_x360(p);  break;
		case KIND_DS3:   k |= map_ds3(p);   break;
		case KIND_XBONE: k |= map_xbone(p); break;
		}
	}
	/* Poll USB HID boot-protocol keyboards cleanly alongside gamepads */
	for (int i = 0; i < MAXKBDS; i++) {
		ukbd_t *kb = &kbds[i];
		if (!kb->used) continue;
		if (kb->removed) { drop_kbd(kb); scan_timer = 0; continue; }
		while (kb->rx_head != kb->rx_tail) {
			u8 rep[8];
			memcpy(rep, kb->rx_ring[kb->rx_head], 8);
			kb->rx_head = (u8)((kb->rx_head + 1u) % KBD_RING_CAP);
			usbkey_feed_report(rep, 8);
		}
		if (!kb->pending) {
			if (kb->result >= 0) {
				kb->err_streak = 0;
				kb->result = 0;
			} else {
				s32 err = kb->result;
				kb->result = 0;
				kb->err_streak++;
				if (err == -6 || kb->err_streak >= MAX_ERR_STREAK) {
					drop_kbd(kb);
					scan_timer = 0;
					continue;
				}
				USB_ClearHalt(kb->fd, kb->ep);
			}
			ureq_t *req = alloc_kbd_req(i, kb->gen);
			if (req) {
				kb->pending = 1;
				s32 rrc = USB_ReadIntrMsgAsync(kb->fd, kb->ep, 8, req->buf, kbd_read_req_cb, req);
				if (rrc < 0) {
					req->in_flight = 0;
					kb->pending = 0;
					kb->cb_err++;
					kb->last_err = rrc;
					kb->last_rc = rrc;
					kb->err_streak++;
					if (kb->err_streak >= MAX_ERR_STREAK) {
						drop_kbd(kb);
						scan_timer = 0;
						continue;
					}
					USB_ClearHalt(kb->fd, kb->ep);
				}
			}
		}
	}
	usbkey_set_connected(usbpad_kbd_count() > 0);
	usbkey_tick();
	return k;
}

int usbpad_count(void)
{
	int n = 0;
	for (int i = 0; i < MAXPADS; i++) if (pads[i].used) n++;
	return n;
}

int usbpad_kbd_count(void)
{
	int n = 0;
	for (int i = 0; i < MAXKBDS; i++) if (kbds[i].used) n++;
	return n;
}

#if !defined(FORWARDER) && !defined(GECKO_BOOT)
static void dputf(char *buf, size_t sz, size_t *pos, const char *fmt, ...)
{
	if (*pos + 1 >= sz) return;
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf + *pos, sz - *pos, fmt, ap);
	va_end(ap);
	if (n > 0) {
		size_t rem = sz - 1 - *pos;
		*pos += (size_t)n < rem ? (size_t)n : rem;
	}
}

static void dput_hex(char *buf, size_t sz, size_t *pos, const u8 *src, int n)
{
	static const char hx[] = "0123456789abcdef";
	for (int i = 0; i < n && *pos + 2 < sz; i++) {
		buf[(*pos)++] = hx[src[i] >> 4];
		buf[(*pos)++] = hx[src[i] & 0xf];
	}
	if (*pos < sz) buf[*pos] = 0;
}

int usbpad_diag(char *out, size_t out_sz)
{
	if (!out || out_sz < 64) return 0;
	size_t pos = 0;
	out[0] = 0;
#ifdef HW_RVL
	int ios = IOS_GetVersion();
#else
	int ios = 0;
#endif

	usb_device_entry list[16];
	u8 cnt = 0;
	s32 r_all = USB_GetDeviceList(list, 16, 0, &cnt);
	if (r_all < 0) cnt = 0;

	dputf(out, out_sz, &pos,
	      "{\"ios\":%d,\"inited\":%d,\"init_rc\":%d,\"scans\":%u,\"last_rc\":%d,\"last_cnt\":%u,"
	      "\"boot\":{\"ios\":%d,\"reloaded\":%d},\"list_rc\":%d,\"devices\":[",
	      ios, inited, (int)usb_init_rc, (unsigned)scan_runs, (int)last_list_rc, (unsigned)last_list_cnt,
	      diag_boot_ios, diag_reloaded, (int)r_all);

	for (int d = 0; d < cnt && d < 16; d++) {
		usb_device_entry *de = &list[d];
		int slot = -1, kslot = -1;
		for (int i = 0; i < MAXPADS; i++)
			if (pads[i].used && same_key(pads[i].dev_id, pads[i].vid, pads[i].pid, de)) { slot = i; break; }
		for (int i = 0; i < MAXKBDS; i++)
			if (kbds[i].used && same_key(kbds[i].dev_id, kbds[i].vid, kbds[i].pid, de)) { kslot = i; break; }
		const char *rej = "";
		s32 rej_rc = 0;
		for (int i = 0; i < nrejected; i++)
			if (same_key(rejected[i].dev_id, rejected[i].vid, rejected[i].pid, de)) {
				rej = rejected[i].reason; rej_rc = rejected[i].rc; break;
			}
		if (!rej[0]) {
			for (int i = 0; i < nretries; i++)
				if (same_key(retries[i].dev_id, retries[i].vid, retries[i].pid, de)) {
					rej = retries[i].reason; rej_rc = retries[i].rc; break;
				}
		}
		dputf(out, out_sz, &pos,
		      "%s{\"id\":%d,\"vid\":\"%04x\",\"pid\":\"%04x\",\"slot\":%d,\"kslot\":%d,\"rej\":\"%s\",\"rej_rc\":%d}",
		      d ? "," : "", (int)de->device_id, (unsigned)de->vid, (unsigned)de->pid,
		      slot, kslot, rej, (int)rej_rc);
	}

	dputf(out, out_sz, &pos, "],\"pads\":[");
	int np = 0;
	for (int i = 0; i < MAXPADS; i++) {
		upad_t *p = &pads[i];
		if (!p->used) continue;
		const char *kname = p->kind == KIND_X360 ? "x360" :
		                    p->kind == KIND_XBONE ? "xbone" :
		                    p->kind == KIND_DS3 ? "ds3" : "hid";
		dputf(out, out_sz, &pos,
		      "%s{\"slot\":%d,\"id\":%d,\"vid\":\"%04x\",\"pid\":\"%04x\",\"kind\":\"%s\","
		      "\"if\":%d,\"ep\":\"%02x\",\"pend\":%d,\"rc\":%d,\"ok\":%u,\"err\":%u,\"lerr\":%d,"
		      "\"rlen\":%d,\"keys\":%d,\"btns\":%u,\"rep\":\"",
		      np++ ? "," : "", i, (int)p->dev_id, (unsigned)p->vid, (unsigned)p->pid, kname,
		      p->iface, p->ep, p->pending, (int)p->result,
		      (unsigned)p->cb_ok, (unsigned)p->cb_err, (int)p->last_err,
		      p->report_len, usbpad_slot_keys(i), usbpad_buttons(i));
		if (p->report_len > 0) dput_hex(out, out_sz, &pos, p->report, p->report_len > 32 ? 32 : p->report_len);
		dputf(out, out_sz, &pos, "\"}");
	}
	dputf(out, out_sz, &pos, "],\"kbds\":[");
	int nk = 0;
	for (int i = 0; i < MAXKBDS; i++) {
		ukbd_t *kb = &kbds[i];
		if (!kb->used) continue;
		dputf(out, out_sz, &pos,
		      "%s{\"slot\":%d,\"id\":%d,\"vid\":\"%04x\",\"pid\":\"%04x\",\"if\":%d,\"ep\":\"%02x\",\"len\":%u,"
		      "\"pend\":%d,\"ok\":%u,\"err\":%u,\"lerr\":%d,\"last_rc\":%d,\"last_len\":%d,"
		      "\"cfg_rc\":%d,\"proto\":%d,\"proto_rc\":%d,\"set_proto_rc\":%d,\"last_rpt\":\"",
		      nk++ ? "," : "", i, (int)kb->dev_id, (unsigned)kb->vid, (unsigned)kb->pid,
		      kb->iface, kb->ep, (unsigned)kb->len, kb->pending,
		      (unsigned)kb->cb_ok, (unsigned)kb->cb_err, (int)kb->last_err,
		      (int)kb->last_rc, kb->last_len,
		      (int)kb->cfg_rc, kb->proto, (int)kb->proto_rc, (int)kb->set_proto_rc);
		dput_hex(out, out_sz, &pos, kb->last_rpt, 8);
		dputf(out, out_sz, &pos, "\"}");
	}
	dputf(out, out_sz, &pos, "]}");
	return (int)pos;
}
#endif

void usbpad_shutdown(void)
{
	if (!inited) return;
	inited = 0;
	for (int i = 0; i < MAXPADS; i++) {
		if (!pads[i].used) continue;
		s32 fd = pads[i].fd;
		pads[i].used = 0;
		pads[i].gen = ++next_gen;
		pads[i].fd = -1;
		if (fd != -1) USB_CloseDevice(&fd);
		if (pads[i].buf) usb_free(pads[i].buf);
		u32 keep_gen = pads[i].gen;
		memset(&pads[i], 0, sizeof(pads[i]));
		pads[i].fd = -1;
		pads[i].gen = keep_gen;
	}
	for (int i = 0; i < MAXKBDS; i++) {
		if (!kbds[i].used) continue;
		s32 fd = kbds[i].fd;
		u8 ep = kbds[i].ep;
		kbds[i].used = 0;
		kbds[i].gen = ++next_gen;
		kbds[i].fd = -1;
		if (fd != -1) {
			USB_ClearHalt(fd, ep);
			USB_CloseDevice(&fd);
		}
		u32 keep_gen = kbds[i].gen;
		memset(&kbds[i], 0, sizeof(kbds[i]));
		kbds[i].fd = -1;
		kbds[i].gen = keep_gen;
	}
	usbkey_set_connected(false);
	for (int t = 0; t < 50; t++) {
		int busy = 0;
		if (req_pool) {
			for (int i = 0; i < MAXREQS; i++)
				if (req_pool[i].in_flight) busy = 1;
		}
		if (kreq_pool) {
			for (int i = 0; i < MAXKREQS; i++)
				if (kreq_pool[i].in_flight) busy = 1;
		}
		if (wreq_pool) {
			for (int i = 0; i < MAXWREQS; i++)
				if (wreq_pool[i].in_flight) busy = 1;
		}
		if (!busy) break;
		usleep(1000);
	}
	if (usb_init_rc >= 0) {
		USB_Deinitialize();
		usb_init_rc = -1;
	}
}
