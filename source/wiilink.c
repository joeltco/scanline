#include "wiilink.h"
#include "scanline_clock.h"

#ifdef HW_RVL
#pragma GCC optimize("Os")
#endif

/* ------------------------------------------------------------------ SHA-256 */

static const uint32_t sha256_k[64] = {
	0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
	0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
	0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
	0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
	0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
	0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
	0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
	0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
	0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
	0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
	0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
	0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
	0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
	0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
	0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
	0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

static inline uint32_t rotr32(uint32_t x, unsigned n)
{
	return (x >> n) | (x << (32u - n));
}

static void sha256_transform(wiilink_sha256_t *ctx, const uint8_t block[64])
{
	uint32_t w[64];
	for (int i = 0; i < 16; i++) {
		w[i] = ((uint32_t)block[i * 4] << 24) |
		       ((uint32_t)block[i * 4 + 1] << 16) |
		       ((uint32_t)block[i * 4 + 2] << 8) |
		       ((uint32_t)block[i * 4 + 3]);
	}
	for (int i = 16; i < 64; i++) {
		uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
		uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}
	uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
	uint32_t e = ctx->state[4], f = ctx->state[5], g = ctx->state[6], h = ctx->state[7];
	for (int i = 0; i < 64; i++) {
		uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
		uint32_t ch = (e & f) ^ ((~e) & g);
		uint32_t temp1 = h + S1 + ch + sha256_k[i] + w[i];
		uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
		uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
		uint32_t temp2 = S0 + maj;
		h = g; g = f; f = e; e = d + temp1;
		d = c; c = b; b = a; a = temp1 + temp2;
	}
	ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c; ctx->state[3] += d;
	ctx->state[4] += e; ctx->state[5] += f; ctx->state[6] += g; ctx->state[7] += h;
}

void wiilink_sha256_init(wiilink_sha256_t *ctx)
{
	ctx->datalen = 0;
	ctx->bitlen = 0;
	ctx->state[0] = 0x6a09e667u; ctx->state[1] = 0xbb67ae85u;
	ctx->state[2] = 0x3c6ef372u; ctx->state[3] = 0xa54ff53au;
	ctx->state[4] = 0x510e527fu; ctx->state[5] = 0x9b05688cu;
	ctx->state[6] = 0x1f83d9abu; ctx->state[7] = 0x5be0cd19u;
}

void wiilink_sha256_update(wiilink_sha256_t *ctx, const uint8_t *data, size_t len)
{
	for (size_t i = 0; i < len; i++) {
		ctx->data[ctx->datalen++] = data[i];
		if (ctx->datalen == 64) {
			sha256_transform(ctx, ctx->data);
			ctx->bitlen += 512;
			ctx->datalen = 0;
		}
	}
}

void wiilink_sha256_final(wiilink_sha256_t *ctx, uint8_t hash[32])
{
	uint64_t total_bits = ctx->bitlen + (uint64_t)ctx->datalen * 8u;
	size_t i = ctx->datalen;
	ctx->data[i++] = 0x80;
	if (i > 56) {
		while (i < 64) ctx->data[i++] = 0;
		sha256_transform(ctx, ctx->data);
		i = 0;
	}
	while (i < 56) ctx->data[i++] = 0;
	for (int j = 7; j >= 0; j--)
		ctx->data[56 + (7 - j)] = (uint8_t)(total_bits >> (j * 8));
	sha256_transform(ctx, ctx->data);
	for (int j = 0; j < 8; j++) {
		hash[j * 4]     = (uint8_t)(ctx->state[j] >> 24);
		hash[j * 4 + 1] = (uint8_t)(ctx->state[j] >> 16);
		hash[j * 4 + 2] = (uint8_t)(ctx->state[j] >> 8);
		hash[j * 4 + 3] = (uint8_t)(ctx->state[j]);
	}
}

/* ------------------------------------------------------------------ helpers */

void wiilink_hex_encode(const uint8_t *in, size_t len, char *out)
{
	static const char hex[] = "0123456789abcdef";
	for (size_t i = 0; i < len; i++) {
		out[i * 2]     = hex[in[i] >> 4];
		out[i * 2 + 1] = hex[in[i] & 0x0f];
	}
	out[len * 2] = 0;
}

static int hex_nibble(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

bool wiilink_hex_decode(const char *hex, size_t hex_len, uint8_t *out, size_t out_len)
{
	if (hex_len != out_len * 2) return false;
	for (size_t i = 0; i < out_len; i++) {
		int hi = hex_nibble(hex[i * 2]);
		int lo = hex_nibble(hex[i * 2 + 1]);
		if (hi < 0 || lo < 0) return false;
		out[i] = (uint8_t)((hi << 4) | lo);
	}
	return true;
}

bool wiilink_ct_eq(const uint8_t *a, const uint8_t *b, size_t len)
{
	uint8_t diff = 0;
	for (size_t i = 0; i < len; i++) diff |= (uint8_t)(a[i] ^ b[i]);
	return diff == 0;
}

#if !defined(FORWARDER) && !defined(GECKO_BOOT)

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#ifdef HW_RVL
#include <gccore.h>
#include <network.h>
#include <poll.h>
#include <ogc/lwp_watchdog.h>
#include "usbpad.h"
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#endif

/* ------------------------------------------------------------------ platform */

#ifdef HW_RVL

typedef s32 wl_sock_t;
#define WL_INVALID_SOCK (-1)

static uint64_t wl_now_ms(void)
{
	return ticks_to_millisecs(gettime());
}

static int wl_ios_version(void)
{
	return IOS_GetVersion();
}

static bool wl_is_wouldblock(s32 rc)
{
	return rc == -EAGAIN || rc == -EWOULDBLOCK || rc == -EINTR ||
	       rc == -11 || rc == -115 || rc == -119;
}

static bool wl_is_accept_transient(s32 rc)
{
	return rc == -ECONNABORTED || rc == -113 || rc == -103;
}

static bool wl_is_net_fatal(s32 rc)
{
	return rc == -ENXIO || rc == -6 || rc == -ENETDOWN || rc == -ENETRESET ||
	       rc == -100 || rc == -102;
}

static int wl_getsockname(wl_sock_t s, struct sockaddr_in *sa)
{
	socklen_t len = sizeof(*sa);
	memset(sa, 0, sizeof(*sa));
	return net_getsockname(s, (struct sockaddr *)sa, &len);
}

static int wl_set_nonblock(wl_sock_t s)
{
	u32 one = 1;
	return net_ioctl(s, FIONBIO, &one);
}

static wl_sock_t wl_socket(int domain, int type, int proto)
{
	return net_socket(domain, type, proto);
}

static int wl_setsockopt(wl_sock_t s, int level, int opt, const void *val, socklen_t len)
{
	return net_setsockopt(s, level, opt, val, len);
}

static int wl_bind(wl_sock_t s, struct sockaddr_in *sa)
{
	sa->sin_len = 8;
	return net_bind(s, (struct sockaddr *)sa, sizeof(*sa));
}

static int wl_listen(wl_sock_t s, int backlog)
{
	return net_listen(s, (u32)backlog);
}

static wl_sock_t wl_accept(wl_sock_t s, struct sockaddr_in *sa)
{
	socklen_t len = sizeof(*sa);
	memset(sa, 0, sizeof(*sa));
	return net_accept(s, (struct sockaddr *)sa, &len);
}

static s32 wl_recv(wl_sock_t s, void *buf, size_t len)
{
	return net_recv(s, buf, (s32)len, 0);
}

static s32 wl_send(wl_sock_t s, const void *buf, size_t len)
{
	return net_send(s, buf, (s32)len, 0);
}

static s32 wl_recvfrom(wl_sock_t s, void *buf, size_t len, struct sockaddr_in *from)
{
	/* IOS IPv4 addresses are 8 bytes. libogc copies this length into sa_len. */
	socklen_t flen = 8;
	memset(from, 0, sizeof(*from));
	return net_recvfrom(s, buf, (s32)len, 0, (struct sockaddr *)from, &flen);
}

static s32 wl_sendto(wl_sock_t s, const void *buf, size_t len, struct sockaddr_in *to)
{
	to->sin_len = 8;
	return net_sendto(s, buf, (s32)len, 0, (struct sockaddr *)to, to->sin_len);
}

static void wl_close(wl_sock_t *s)
{
	if (*s >= 0) {
		net_close(*s);
		*s = WL_INVALID_SOCK;
	}
}

static int wl_poll_fds(wl_sock_t *fds, short *events, short *revents, int n)
{
	struct pollsd p[4];
	if (n <= 0 || n > 4) return 0;
	for (int i = 0; i < n; i++) {
		p[i].socket = fds[i];
		p[i].events = (u32)(uint16_t)events[i];
		p[i].revents = 0;
	}
	int r = net_poll(p, n, 0);
	for (int i = 0; i < n; i++) revents[i] = (short)p[i].revents;
	return r;
}

#else /* Linux / POSIX host */

typedef int wl_sock_t;
#define WL_INVALID_SOCK (-1)

static uint64_t wl_now_ms(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static int wl_ios_version(void)
{
	return 58;
}

static bool wl_is_wouldblock(int rc)
{
	return rc < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR);
}

static bool wl_is_accept_transient(int rc)
{
	return rc < 0 && (errno == ECONNABORTED || errno == ECONNRESET);
}

static bool wl_is_net_fatal(int rc)
{
	(void)rc;
	return false;
}

static int wl_getsockname(wl_sock_t s, struct sockaddr_in *sa)
{
	socklen_t len = sizeof(*sa);
	memset(sa, 0, sizeof(*sa));
	return getsockname(s, (struct sockaddr *)sa, &len);
}

static int wl_set_nonblock(wl_sock_t s)
{
	int fl = fcntl(s, F_GETFL, 0);
	if (fl < 0) return -1;
	return fcntl(s, F_SETFL, fl | O_NONBLOCK);
}

static wl_sock_t wl_socket(int domain, int type, int proto)
{
	return socket(domain, type, proto);
}

static int wl_setsockopt(wl_sock_t s, int level, int opt, const void *val, socklen_t len)
{
	return setsockopt(s, level, opt, val, len);
}

static int wl_bind(wl_sock_t s, struct sockaddr_in *sa)
{
	return bind(s, (struct sockaddr *)sa, sizeof(*sa));
}

static int wl_listen(wl_sock_t s, int backlog)
{
	return listen(s, backlog);
}

static wl_sock_t wl_accept(wl_sock_t s, struct sockaddr_in *sa)
{
	socklen_t len = sizeof(*sa);
	memset(sa, 0, sizeof(*sa));
	return accept(s, (struct sockaddr *)sa, &len);
}

static int wl_recv(wl_sock_t s, void *buf, size_t len)
{
	return (int)recv(s, buf, len, 0);
}

static int wl_send(wl_sock_t s, const void *buf, size_t len)
{
#ifdef MSG_NOSIGNAL
	return (int)send(s, buf, len, MSG_NOSIGNAL);
#else
	return (int)send(s, buf, len, 0);
#endif
}

static int wl_recvfrom(wl_sock_t s, void *buf, size_t len, struct sockaddr_in *from)
{
	socklen_t flen = sizeof(*from);
	memset(from, 0, sizeof(*from));
	return (int)recvfrom(s, buf, len, 0, (struct sockaddr *)from, &flen);
}

static int wl_sendto(wl_sock_t s, const void *buf, size_t len, struct sockaddr_in *to)
{
	return (int)sendto(s, buf, len, 0, (struct sockaddr *)to, sizeof(*to));
}

static void wl_close(wl_sock_t *s)
{
	if (*s >= 0) {
		close(*s);
		*s = WL_INVALID_SOCK;
	}
}

static int wl_poll_fds(wl_sock_t *fds, short *events, short *revents, int n)
{
	struct pollfd p[4];
	if (n <= 0 || n > 4) return 0;
	for (int i = 0; i < n; i++) {
		p[i].fd = fds[i];
		p[i].events = events[i];
		p[i].revents = 0;
	}
	int r = poll(p, (nfds_t)n, 0);
	for (int i = 0; i < n; i++) revents[i] = p[i].revents;
	return r;
}

#endif

bool wiilink_normalize_path(const char *raw, char *canonical, size_t canonical_sz)
{
	if (!raw || !canonical || canonical_sz < 4) return false;
	const char *p = raw;
	if ((p[0] == 's' || p[0] == 'S') && (p[1] == 'd' || p[1] == 'D') && p[2] == ':')
		p += 3;
	if (*p != '/') return false;

	size_t out = 0;
	canonical[out++] = '/';
	while (*p) {
		while (*p == '/') p++;
		if (!*p) break;
		const char *seg = p;
		while (*p && *p != '/') {
			unsigned char ch = (unsigned char)*p;
			if (ch < 0x20 || ch == 0x7f || ch == '\\' || ch == ':') return false;
			p++;
		}
		size_t seglen = (size_t)(p - seg);
		if (seglen == 1 && seg[0] == '.') return false;
		if (seglen == 2 && seg[0] == '.' && seg[1] == '.') return false;
		if (out > 1) {
			if (out + 1 >= canonical_sz) return false;
			canonical[out++] = '/';
		}
		if (out + seglen >= canonical_sz) return false;
		memcpy(canonical + out, seg, seglen);
		out += seglen;
	}
	canonical[out] = 0;
	return true;
}

bool wiilink_is_protected_rm(const char *canonical)
{
	if (!canonical || !canonical[0]) return true;
	if (!strcmp(canonical, "/")) return true;
	if (!strcasecmp(canonical, "/apps")) return true;
	if (!strcasecmp(canonical, "/apps/menu240")) return true;
	if (!strcasecmp(canonical, "/apps/menu240/boot.dol")) return true;
	if (!strcasecmp(canonical, "/menu240/wiilink.key")) return true;
	return false;
}

static size_t json_escape(char *dst, size_t dst_sz, const char *src)
{
	if (!dst_sz) return 0;
	size_t o = 0;
	if (!src) src = "";
	for (; *src && o + 2 < dst_sz; src++) {
		unsigned char c = (unsigned char)*src;
		if (c == '"' || c == '\\') {
			if (o + 2 >= dst_sz) break;
			dst[o++] = '\\';
			dst[o++] = (char)c;
		} else if (c < 0x20 || c >= 0x7f) {
			dst[o++] = '?';
		} else {
			dst[o++] = (char)c;
		}
	}
	dst[o] = 0;
	return o;
}

/* ------------------------------------------------------------------ state */

enum {
	WL_CHUNK_SIZE = 8192,
	WL_TX_CAP     = WL_CHUNK_SIZE + 16,
	WL_RX_CAP     = WL_CHUNK_SIZE + 16,
	WL_AUTH_TIMEOUT_MS = 5000,
	WL_IDLE_TIMEOUT_MS = 30000,
	WL_CONN_TIMEOUT_MS = 30000,
	WL_RETRY_MS        = 5000,
	WL_RETRY_MAX_MS    = 60000,
	WL_REBIND_MS       = 2000,
	WL_HEALTH_MS       = 10000,
	WL_BEACON_MS       = 10000,
	WL_MAX_REBIND_FAILS = 3,
	WL_SCREEN_W        = 320,
	WL_SCREEN_H        = 240,
	WL_SCREEN_BYTES    = WL_SCREEN_W * WL_SCREEN_H * 4,
};

typedef enum {
	OP_IDLE = 0,
	OP_LS,
	OP_GET,
	OP_PUT,
	OP_SHA256,
	OP_SCREENSHOT,
} wl_op_t;

static wiilink_state_t wl_state = WL_STATE_DISABLED;
static bool wl_net_started = false;
static uint8_t wl_key[32];
static bool wl_key_loaded = false;
static char wl_ip_buf[24] = "";
static char wl_label_buf[48] = "WIILINK: OFF";
static char wl_banner_buf[48] = "";
static uint64_t wl_boot_ms = 0;
static uint64_t wl_last_beacon_ms = 0;
static uint64_t wl_last_retry_ms = 0;
static uint64_t wl_last_rebind_ms = 0;
static uint64_t wl_last_health_ms = 0;
static int wl_rebind_fails = 0;
static uint32_t wl_rebind_count = 0;
static unsigned wl_retry_attempts = 0;
static uint32_t wl_watchdog_reconnects = 0;
static bool wl_was_offline = false;
#ifdef HW_RVL
static uint32_t wl_ip_u32 = 0;
static uint64_t wl_conn_start_ms = 0;
#endif

static wl_sock_t wl_udp_fd = WL_INVALID_SOCK;
static wl_sock_t wl_tcp_fd = WL_INVALID_SOCK;
static wl_sock_t wl_cli_fd = WL_INVALID_SOCK;

#ifdef HW_RVL
static const char wl_sd_root[] = "sd:";
static uint16_t wl_cfg_udp_port = WIILINK_UDP_PORT;
static uint16_t wl_cfg_tcp_port = WIILINK_TCP_PORT;
#define wl_auth_timeout_ms ((uint64_t)WL_AUTH_TIMEOUT_MS)
#define wl_idle_timeout_ms ((uint64_t)WL_IDLE_TIMEOUT_MS)
#define wl_retry_ms        ((uint64_t)WL_RETRY_MS)
#define wl_retry_max_ms    ((uint64_t)WL_RETRY_MAX_MS)
#define wl_rebind_ms       ((uint64_t)WL_REBIND_MS)
#define wl_health_ms       ((uint64_t)WL_HEALTH_MS)
#else
static char wl_sd_root[256] = "sd:";
static uint16_t wl_cfg_udp_port = WIILINK_UDP_PORT;
static uint16_t wl_cfg_tcp_port = WIILINK_TCP_PORT;
static uint16_t wl_bound_udp_port = 0;
static uint16_t wl_bound_tcp_port = 0;
static uint64_t wl_auth_timeout_ms = WL_AUTH_TIMEOUT_MS;
static uint64_t wl_idle_timeout_ms = WL_IDLE_TIMEOUT_MS;
static uint64_t wl_retry_ms = WL_RETRY_MS;
static uint64_t wl_retry_max_ms = WL_RETRY_MAX_MS;
static uint64_t wl_rebind_ms = WL_REBIND_MS;
static uint64_t wl_health_ms = WL_HEALTH_MS;
static short wl_inject_tcp_revents = 0;
static int wl_inject_poll_err = 0;
static bool wl_host_link_down = false;
#endif

uint64_t wiilink_reconnect_backoff_ms(unsigned attempts, uint64_t base_ms, uint64_t max_ms)
{
	if (base_ms == 0) base_ms = WL_RETRY_MS;
	if (max_ms < base_ms) max_ms = base_ms;
	uint64_t delay = base_ms;
	for (unsigned i = 0; i < attempts && delay < max_ms; i++) {
		if (delay > max_ms / 2u) {
			delay = max_ms;
			break;
		}
		delay *= 2u;
	}
	return delay > max_ms ? max_ms : delay;
}

/* Active client session state */
static bool cli_authed = false;
static bool cli_close_after_tx = false;
static bool cli_sd_paused = false;
static uint64_t cli_last_act_ms = 0;

/* Non-blocking RX frame reader */
static uint8_t rx_hdr[5];
static size_t rx_hdr_got = 0;
static uint8_t rx_type = 0;
static uint32_t rx_len = 0;
static uint32_t rx_got = 0;
static uint8_t rx_buf[WL_RX_CAP];

/* Non-blocking TX frame writer */
static uint8_t tx_buf[WL_TX_CAP];
static size_t tx_len = 0;
static size_t tx_off = 0;

/* Streaming operation state */
static wl_op_t op_mode = OP_IDLE;
static FILE *op_file = NULL;
static DIR *op_dir = NULL;
static char op_dir_prefix[WIILINK_MAX_PATH + 32];
static char op_path[WIILINK_MAX_PATH + 32];
static char op_tmp_path[WIILINK_MAX_PATH + 48];
static uint64_t op_expected = 0;
static uint64_t op_done = 0;
static uint8_t op_expected_hash[32];
static wiilink_sha256_t op_sha;
static uint32_t op_screen_pos = 0;

/* Pending control action (executed after TX flush) */
static wiilink_action_t pending_action = WL_ACT_NONE;
static wiilink_action_t ready_action = WL_ACT_NONE;
static char pending_action_path[WIILINK_MAX_PATH + 8];
static char ready_action_path[WIILINK_MAX_PATH + 8];

static const wiilink_env_t *cur_env = NULL;

/* ------------------------------------------------------------------ path fs */

static bool make_fs_path(const char *canonical, char *out, size_t out_sz)
{
	if (!canonical || canonical[0] != '/') return false;
	int n = snprintf(out, out_sz, "%s%s", wl_sd_root, canonical);
	return n > 0 && (size_t)n < out_sz;
}

static bool mkdir_p_fs(const char *fs_dir)
{
	char tmp[WIILINK_MAX_PATH + 64];
	size_t len = strlen(fs_dir);
	if (!len || len >= sizeof(tmp)) return false;
	memcpy(tmp, fs_dir, len + 1);
	while (len > 1 && tmp[len - 1] == '/') tmp[--len] = 0;

	size_t start = strlen(wl_sd_root);
	if (start < len && tmp[start] == '/') start++;

	for (size_t i = start; i <= len; i++) {
		if (tmp[i] == '/' || tmp[i] == 0) {
			char saved = tmp[i];
			tmp[i] = 0;
			if (tmp[0]) {
				struct stat st;
				if (stat(tmp, &st) != 0) {
					if (mkdir(tmp, 0775) != 0 && errno != EEXIST)
						return false;
				} else if (!S_ISDIR(st.st_mode)) {
					return false;
				}
			}
			tmp[i] = saved;
		}
	}
	return true;
}

static bool ensure_parent_dirs(const char *fs_path)
{
	const char *slash = strrchr(fs_path, '/');
	if (!slash) return true;
	size_t root_len = strlen(wl_sd_root);
	if ((size_t)(slash - fs_path) <= root_len) return true;
	char parent[WIILINK_MAX_PATH + 64];
	size_t plen = (size_t)(slash - fs_path);
	if (plen >= sizeof(parent)) return false;
	memcpy(parent, fs_path, plen);
	parent[plen] = 0;
	return mkdir_p_fs(parent);
}

static bool load_key_file(void)
{
	char kpath[WIILINK_MAX_PATH + 32];
	if (!make_fs_path("/menu240/wiilink.key", kpath, sizeof(kpath))) return false;
	FILE *f = fopen(kpath, "rb");
	if (!f) return false;
	char buf[128];
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = 0;
	while (n > 0 && (buf[n - 1] == '\r' || buf[n - 1] == '\n' || buf[n - 1] == ' ' || buf[n - 1] == '\t'))
		buf[--n] = 0;
	return wiilink_hex_decode(buf, n, wl_key, sizeof(wl_key));
}

static bool disabled_marker_exists(void)
{
	char dpath[WIILINK_MAX_PATH + 32];
	if (!make_fs_path("/menu240/wiilink.off", dpath, sizeof(dpath))) return false;
	FILE *f = fopen(dpath, "rb");
	if (!f) return false;
	fclose(f);
	return true;
}

/* ------------------------------------------------------------------ TX/RX */

static void set_banner(const char *s)
{
	if (!s) wl_banner_buf[0] = 0;
	else snprintf(wl_banner_buf, sizeof(wl_banner_buf), "%s", s);
}

static void pause_sd_if_needed(void)
{
	if (!cli_sd_paused && cur_env && cur_env->before_sd_io) {
		cur_env->before_sd_io();
		cli_sd_paused = true;
	}
}

static void resume_sd_if_needed(void)
{
	if (cli_sd_paused) {
		cli_sd_paused = false;
		if (cur_env && cur_env->after_sd_io) cur_env->after_sd_io();
	}
}

static void op_cleanup(bool abort_put)
{
	if (op_file) {
		fclose(op_file);
		op_file = NULL;
	}
	if (op_dir) {
		closedir(op_dir);
		op_dir = NULL;
	}
	if (abort_put && op_mode == OP_PUT && op_tmp_path[0]) {
		remove(op_tmp_path);
	}
	op_tmp_path[0] = 0;
	op_path[0] = 0;
	op_mode = OP_IDLE;
	op_expected = 0;
	op_done = 0;
	op_screen_pos = 0;
	set_banner("");
}

static void client_close(void)
{
	op_cleanup(true);
	wl_close(&wl_cli_fd);
	cli_authed = false;
	cli_close_after_tx = false;
	pending_action = WL_ACT_NONE;
	pending_action_path[0] = 0;
	rx_hdr_got = 0;
	rx_len = 0;
	rx_got = 0;
	tx_len = 0;
	tx_off = 0;
	resume_sd_if_needed();
}

static bool tx_queue_frame(uint8_t type, const void *payload, uint32_t len)
{
	if (tx_off < tx_len) return false; /* busy */
	if (len + 5 > sizeof(tx_buf)) return false;
	tx_buf[0] = type;
	tx_buf[1] = (uint8_t)(len >> 24);
	tx_buf[2] = (uint8_t)(len >> 16);
	tx_buf[3] = (uint8_t)(len >> 8);
	tx_buf[4] = (uint8_t)(len);
	if (len && payload) memcpy(tx_buf + 5, payload, len);
	tx_len = 5 + len;
	tx_off = 0;
	return true;
}

static void tx_send_ok(const char *msg)
{
	if (!msg) msg = "";
	tx_queue_frame(WL_MSG_OK, msg, (uint32_t)strlen(msg));
}

static void tx_send_err(const char *code, const char *msg)
{
	char buf[256];
	int n = snprintf(buf, sizeof(buf), "%s %s", code, msg ? msg : "");
	if (n < 0) n = 0;
	if ((size_t)n >= sizeof(buf)) n = (int)sizeof(buf) - 1;
	tx_queue_frame(WL_MSG_ERR, buf, (uint32_t)n);
}

static bool tx_flush(void)
{
	while (tx_off < tx_len) {
#ifdef HW_RVL
		/* libogc's net_sendto() loops internally and discards partial
		 * progress if a subsequent iteration hits -EAGAIN on a
		 * non-blocking socket. Cap each send to <=1024 bytes and return
		 * after one send so wiilink_poll() re-checks POLLOUT first. */
		size_t chunk = tx_len - tx_off;
		if (chunk > 1024) chunk = 1024;
		int r = wl_send(wl_cli_fd, tx_buf + tx_off, chunk);
		if (r > 0) {
			tx_off += (size_t)r;
			cli_last_act_ms = wl_now_ms();
			if (tx_off < tx_len) return true; /* re-check POLLOUT before next chunk */
		} else if (wl_is_wouldblock(r)) {
			return false; /* try again next tick */
		} else {
			client_close();
			return false;
		}
#else
		int r = wl_send(wl_cli_fd, tx_buf + tx_off, tx_len - tx_off);
		if (r > 0) {
			tx_off += (size_t)r;
			cli_last_act_ms = wl_now_ms();
		} else if (wl_is_wouldblock(r)) {
			return false; /* try again next tick */
		} else {
			client_close();
			return false;
		}
#endif
	}
	tx_len = 0;
	tx_off = 0;
	if (pending_action != WL_ACT_NONE) {
		ready_action = pending_action;
		snprintf(ready_action_path, sizeof(ready_action_path), "%s", pending_action_path);
		pending_action = WL_ACT_NONE;
		pending_action_path[0] = 0;
		client_close();
		return false;
	}
	if (cli_close_after_tx) {
		client_close();
		return false;
	}
	return true;
}

/* ------------------------------------------------------------------ UDP discovery */

static int format_discovery_json(char *buf, size_t sz)
{
	const char *ver = (cur_env && cur_env->version) ? cur_env->version : "2.2";
	char vesc[32];
	json_escape(vesc, sizeof(vesc), ver);
#ifdef HW_RVL
	unsigned port = wl_cfg_tcp_port;
#else
	unsigned port = wl_bound_tcp_port ? wl_bound_tcp_port : wl_cfg_tcp_port;
#endif
	return snprintf(buf, sz,
	                "{\"service\":\"vira-wiilink\",\"ip\":\"%s\",\"port\":%u,\"version\":\"%s\",\"ios\":%d,\"auth\":true}",
	                wl_ip_buf, port, vesc, wl_ios_version());
}

static int send_udp_beacon(void)
{
	if (wl_udp_fd < 0 || wl_state != WL_STATE_ONLINE) return 0;
	char msg[256];
	int len = format_discovery_json(msg, sizeof(msg));
	if (len <= 0) return 0;
	struct sockaddr_in dst;
	memset(&dst, 0, sizeof(dst));
	dst.sin_family = AF_INET;
#ifdef HW_RVL
	dst.sin_port = htons(wl_cfg_udp_port);
	dst.sin_addr.s_addr = htonl(0xffffffffu);
#else
	dst.sin_port = htons(wl_bound_udp_port ? wl_bound_udp_port : wl_cfg_udp_port);
	dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
#endif
	return wl_sendto(wl_udp_fd, msg, (size_t)len, &dst);
}

/* Reuse the nonblocking discovery socket. Google Public NTP IPv4 endpoints
 * avoid a blocking IOS DNS lookup in the frame loop. */
static uint64_t synced_ms, sampled_at;
static int sntp_sent, sntp_received;
#ifdef HW_RVL
static uint64_t next_query, sent_at;
static uint8_t cookie[8];
static uint32_t server_ip;
static unsigned attempts;

static void clock_request(uint64_t now)
{
	if (wl_udp_fd < 0 || now < next_query) return;
	struct sockaddr_in dst = {0};
	dst.sin_family = AF_INET;
	dst.sin_port = htons(123);
	server_ip = dst.sin_addr.s_addr = htonl(0xd8ef2300u + (attempts % 4) * 4);
	uint8_t request[48] = {0x23};
	uint64_t ticks = gettime();
	memcpy(cookie, &ticks, sizeof(cookie));
	memcpy(request + 40, cookie, sizeof(cookie));
	sent_at = now;
	next_query = now + (++attempts < 4 ? 5000 : 60000);
	sntp_sent = wl_sendto(wl_udp_fd, request, sizeof(request), &dst);
	if (sntp_sent != sizeof(request))
		server_ip = 0;
}

static void clock_reply(const uint8_t *packet, size_t len, const struct sockaddr_in *from)
{
	uint64_t now = wl_now_ms(), utc;
	if (!server_ip || from->sin_addr.s_addr != server_ip || now - sent_at > 3000 ||
	    !sntp_decode(packet, len, cookie, &utc)) return;
	synced_ms = utc + (now - sent_at) / 2;
	sampled_at = now;
	server_ip = attempts = 0;
	next_query = now + 3600000;
}
#endif

void wiilink_clock(char text[6], time_t rtc)
{
	struct tm local;
	if (synced_ms) {
		time_t utc = (synced_ms + (wl_now_ms() - sampled_at)) / 1000;
		if (!gmtime_r(&utc, &local)) goto invalid;
		utc += eastern_offset(&local) * 3600;
		if (!gmtime_r(&utc, &local)) goto invalid;
	} else if (!localtime_r(&rtc, &local)) goto invalid;
	if (strftime(text, 6, "%H:%M", &local)) return;
invalid:
	strcpy(text, "--:--");
}

static void handle_udp_packet(void)
{
	char req[128];
	struct sockaddr_in from;
	int r = wl_recvfrom(wl_udp_fd, req, sizeof(req) - 1, &from);
	if (r <= 0) return;
#ifdef HW_RVL
	if (from.sin_port == htons(123)) {
		sntp_received = r;
		clock_reply((const uint8_t *)req, r, &from);
		return;
	}
#endif
	req[r] = 0;
	if (strncmp(req, "WIILINK_DISCOVER", 16) != 0) return;
	char resp[256];
	int len = format_discovery_json(resp, sizeof(resp));
	if (len > 0) (void)wl_sendto(wl_udp_fd, resp, (size_t)len, &from);
}

/* ------------------------------------------------------------------ commands */

static void cmd_info(void)
{
	uint64_t sd_total = 0, sd_free = 0;
	char root_fs[WIILINK_MAX_PATH + 32];
	if (cur_env && cur_env->sd_ok && make_fs_path("/", root_fs, sizeof(root_fs))) {
		struct statvfs st;
		if (statvfs(root_fs, &st) == 0) {
			uint64_t bsz = st.f_frsize ? (uint64_t)st.f_frsize : (uint64_t)st.f_bsize;
			sd_total = (uint64_t)st.f_blocks * bsz;
			sd_free = (uint64_t)st.f_bavail * bsz;
		}
	}
	uint64_t uptime = (wl_now_ms() - wl_boot_ms) / 1000u;
	char vesc[32], mesc[64], tesc[32], lesc[64], sesc[192];
	json_escape(vesc, sizeof(vesc), (cur_env && cur_env->version) ? cur_env->version : "2.2");
	json_escape(mesc, sizeof(mesc), (cur_env && cur_env->mode_name) ? cur_env->mode_name : "");
	json_escape(tesc, sizeof(tesc), (cur_env && cur_env->tab_name) ? cur_env->tab_name : "");
	json_escape(lesc, sizeof(lesc), (cur_env && cur_env->library_name) ? cur_env->library_name : "");
	json_escape(sesc, sizeof(sesc), (cur_env && cur_env->selection_name) ? cur_env->selection_name : "");
#ifdef HW_RVL
	unsigned port = wl_cfg_tcp_port;
#else
	unsigned port = wl_bound_tcp_port ? wl_bound_tcp_port : wl_cfg_tcp_port;
#endif
	char display[6], raw[6] = "--:--";
	time_t rtc = time(NULL);
	struct tm local;
	if (localtime_r(&rtc, &local)) strftime(raw, sizeof(raw), "%H:%M", &local);
	wiilink_clock(display, rtc);
	char out[1024];
	snprintf(out, sizeof(out),
	         "{\"ip\":\"%s\",\"port\":%u,\"ios\":%d,\"version\":\"%s\",\"mode\":\"%s\","
	         "\"uptime_sec\":%" PRIu64 ",\"wifi\":\"online\",\"reconnects\":%" PRIu32 ",\"sd_ok\":%s,"
	         "\"sd_total\":%" PRIu64 ",\"sd_free\":%" PRIu64 ","
	         "\"ntp_tx\":%d,\"ntp_rx\":%d,\"clock\":\"%s\",\"rtc\":\"%s\",\"synced\":%s,\"tab\":\"%s\",\"library\":\"%s\",\"selection\":\"%s\"}",
	         wl_ip_buf, port, wl_ios_version(), vesc, mesc, uptime, wl_watchdog_reconnects,
	         (cur_env && cur_env->sd_ok) ? "true" : "false",
	         sd_total, sd_free, sntp_sent, sntp_received, display, raw, synced_ms ? "true" : "false", tesc, lesc, sesc);
	tx_send_ok(out);
}

static void cmd_stat(const char *arg)
{
	char canon[WIILINK_MAX_PATH], fspath[WIILINK_MAX_PATH + 32];
	if (!wiilink_normalize_path(arg, canon, sizeof(canon)) ||
	    !make_fs_path(canon, fspath, sizeof(fspath))) {
		tx_send_err("BAD_PATH", "invalid path");
		return;
	}
	struct stat st;
	if (stat(fspath, &st) != 0) {
		if (!strcmp(canon, "/")) {
			DIR *d = opendir(fspath);
			if (d) {
				closedir(d);
				tx_send_ok("{\"path\":\"/\",\"type\":\"dir\",\"size\":0,\"mtime\":0}");
				return;
			}
		}
		tx_send_err("NOT_FOUND", "no such file or directory");
		return;
	}
	char pesc[WIILINK_MAX_PATH + 64];
	json_escape(pesc, sizeof(pesc), canon);
	char out[WIILINK_MAX_PATH + 192];
	snprintf(out, sizeof(out),
	         "{\"path\":\"%s\",\"type\":\"%s\",\"size\":%" PRIu64 ",\"mtime\":%" PRIu64 "}",
	         pesc, S_ISDIR(st.st_mode) ? "dir" : "file",
	         S_ISDIR(st.st_mode) ? (uint64_t)0 : (uint64_t)st.st_size,
	         (uint64_t)st.st_mtime);
	tx_send_ok(out);
}

static void cmd_ls(const char *arg)
{
	char canon[WIILINK_MAX_PATH], fspath[WIILINK_MAX_PATH + 32];
	if (!wiilink_normalize_path(arg && *arg ? arg : "/", canon, sizeof(canon)) ||
	    !make_fs_path(canon, fspath, sizeof(fspath))) {
		tx_send_err("BAD_PATH", "invalid path");
		return;
	}
	DIR *d = opendir(fspath);
	if (!d) {
		tx_send_err("NOT_FOUND", "cannot open directory");
		return;
	}
	op_dir = d;
	snprintf(op_dir_prefix, sizeof(op_dir_prefix), "%s", fspath);
	op_mode = OP_LS;
	tx_send_ok("{\"streaming\":true}");
}

static void cmd_get(const char *arg)
{
	char canon[WIILINK_MAX_PATH], fspath[WIILINK_MAX_PATH + 32];
	if (!wiilink_normalize_path(arg, canon, sizeof(canon)) ||
	    !strcmp(canon, "/") ||
	    !make_fs_path(canon, fspath, sizeof(fspath))) {
		tx_send_err("BAD_PATH", "invalid path");
		return;
	}
	struct stat st;
	if (stat(fspath, &st) != 0) {
		tx_send_err("NOT_FOUND", "no such file");
		return;
	}
	if (S_ISDIR(st.st_mode)) {
		tx_send_err("IS_DIR", "path is a directory");
		return;
	}
	pause_sd_if_needed();
	FILE *f = fopen(fspath, "rb");
	if (!f) {
		tx_send_err("IO_ERR", "cannot open file");
		return;
	}
	op_file = f;
	op_expected = (uint64_t)st.st_size;
	op_done = 0;
	wiilink_sha256_init(&op_sha);
	op_mode = OP_GET;
	set_banner("WIILINK SYNCING...");
	char out[96];
	snprintf(out, sizeof(out), "{\"size\":%" PRIu64 "}", op_expected);
	tx_send_ok(out);
}

static bool parse_u64_strict(const char *s, uint64_t *out)
{
	if (!s || !*s) return false;
	uint64_t v = 0;
	for (; *s; s++) {
		if (*s < '0' || *s > '9') return false;
		uint64_t d = (uint64_t)(*s - '0');
		if (v > (UINT64_MAX - d) / 10u) return false;
		v = v * 10u + d;
	}
	*out = v;
	return true;
}

static void cmd_put(const char *arg)
{
	/* Parse from right: "<path> <size> <sha256>" so <path> may contain spaces. */
	if (!arg || !*arg) { tx_send_err("BAD_ARG", "usage: PUT <path> <size> <sha256>"); return; }
	const char *sp2 = strrchr(arg, ' ');
	if (!sp2 || sp2 == arg) { tx_send_err("BAD_ARG", "missing sha256"); return; }
	const char *hash_str = sp2 + 1;
	uint8_t want_hash[32];
	if (!wiilink_hex_decode(hash_str, strlen(hash_str), want_hash, sizeof(want_hash))) {
		tx_send_err("BAD_ARG", "invalid sha256");
		return;
	}
	const char *sp1 = sp2 - 1;
	while (sp1 > arg && *sp1 != ' ') sp1--;
	if (sp1 == arg || *sp1 != ' ') { tx_send_err("BAD_ARG", "missing size"); return; }

	char size_str[32];
	size_t slen = (size_t)(sp2 - (sp1 + 1));
	if (!slen || slen >= sizeof(size_str)) { tx_send_err("BAD_ARG", "invalid size"); return; }
	memcpy(size_str, sp1 + 1, slen);
	size_str[slen] = 0;
	uint64_t expected_size = 0;
	if (!parse_u64_strict(size_str, &expected_size)) {
		tx_send_err("BAD_ARG", "invalid size");
		return;
	}

	char raw_path[WIILINK_MAX_PATH];
	size_t plen = (size_t)(sp1 - arg);
	if (!plen || plen >= sizeof(raw_path)) { tx_send_err("BAD_PATH", "invalid path"); return; }
	memcpy(raw_path, arg, plen);
	raw_path[plen] = 0;

	char canon[WIILINK_MAX_PATH], fspath[WIILINK_MAX_PATH + 32];
	if (!wiilink_normalize_path(raw_path, canon, sizeof(canon)) ||
	    !strcmp(canon, "/") ||
	    !make_fs_path(canon, fspath, sizeof(fspath))) {
		tx_send_err("BAD_PATH", "invalid path");
		return;
	}

	struct stat st;
	if (stat(fspath, &st) == 0 && S_ISDIR(st.st_mode)) {
		tx_send_err("IS_DIR", "target is a directory");
		return;
	}

	char tmppath[WIILINK_MAX_PATH + 48];
	int tn = snprintf(tmppath, sizeof(tmppath), "%s.wiilink.tmp", fspath);
	if (tn <= 0 || (size_t)tn >= sizeof(tmppath)) {
		tx_send_err("BAD_PATH", "path too long");
		return;
	}

	pause_sd_if_needed();
	if (!ensure_parent_dirs(fspath)) {
		tx_send_err("IO_ERR", "cannot create parent directories");
		return;
	}
	FILE *f = fopen(tmppath, "wb");
	if (!f) {
		tx_send_err("IO_ERR", "cannot open temp file");
		return;
	}

	op_file = f;
	snprintf(op_path, sizeof(op_path), "%s", fspath);
	snprintf(op_tmp_path, sizeof(op_tmp_path), "%s", tmppath);
	op_expected = expected_size;
	op_done = 0;
	memcpy(op_expected_hash, want_hash, 32);
	wiilink_sha256_init(&op_sha);
	op_mode = OP_PUT;
	set_banner("WIILINK SYNCING...");
	tx_send_ok("{\"ready\":true}");
}

static void cmd_sha256(const char *arg)
{
	char canon[WIILINK_MAX_PATH], fspath[WIILINK_MAX_PATH + 32];
	if (!wiilink_normalize_path(arg, canon, sizeof(canon)) ||
	    !strcmp(canon, "/") ||
	    !make_fs_path(canon, fspath, sizeof(fspath))) {
		tx_send_err("BAD_PATH", "invalid path");
		return;
	}
	struct stat st;
	if (stat(fspath, &st) != 0) {
		tx_send_err("NOT_FOUND", "no such file");
		return;
	}
	if (S_ISDIR(st.st_mode)) {
		tx_send_err("IS_DIR", "path is a directory");
		return;
	}
	pause_sd_if_needed();
	FILE *f = fopen(fspath, "rb");
	if (!f) {
		tx_send_err("IO_ERR", "cannot open file");
		return;
	}
	op_file = f;
	op_expected = (uint64_t)st.st_size;
	op_done = 0;
	wiilink_sha256_init(&op_sha);
	op_mode = OP_SHA256;
	set_banner("WIILINK HASHING...");
}

static void cmd_mkdir(const char *arg)
{
	char canon[WIILINK_MAX_PATH], fspath[WIILINK_MAX_PATH + 32];
	if (!wiilink_normalize_path(arg, canon, sizeof(canon)) ||
	    !make_fs_path(canon, fspath, sizeof(fspath))) {
		tx_send_err("BAD_PATH", "invalid path");
		return;
	}
	pause_sd_if_needed();
	if (!mkdir_p_fs(fspath)) {
		tx_send_err("IO_ERR", "mkdir failed");
		return;
	}
	tx_send_ok("{\"ok\":true}");
}

static void cmd_rm(const char *arg)
{
	char canon[WIILINK_MAX_PATH], fspath[WIILINK_MAX_PATH + 32];
	if (!wiilink_normalize_path(arg, canon, sizeof(canon)) ||
	    !make_fs_path(canon, fspath, sizeof(fspath))) {
		tx_send_err("BAD_PATH", "invalid path");
		return;
	}
	if (wiilink_is_protected_rm(canon)) {
		tx_send_err("PROTECTED", "cannot delete protected path");
		return;
	}
	struct stat st;
	if (stat(fspath, &st) != 0) {
		tx_send_err("NOT_FOUND", "no such file or directory");
		return;
	}
	pause_sd_if_needed();
	int r = S_ISDIR(st.st_mode) ? rmdir(fspath) : remove(fspath);
	if (r != 0) {
		tx_send_err("IO_ERR", "delete failed");
		return;
	}
	tx_send_ok("{\"ok\":true}");
}

static void cmd_reload(void)
{
	pending_action = WL_ACT_RELOAD;
	pending_action_path[0] = 0;
	tx_send_ok("{\"reloading\":true}");
}

static void cmd_reboot(const char *arg)
{
	const char *mode = "restart";
	if (arg && *arg) {
		if (!strcasecmp(arg, "MENU") || !strcasecmp(arg, "SYSMENU")) {
			mode = "menu";
		} else if (!strcasecmp(arg, "RESTART") || !strcasecmp(arg, "HOT")) {
			mode = "restart";
		} else {
			tx_send_err("BAD_ARG", "usage: REBOOT [RESTART|MENU]");
			return;
		}
	}
	pending_action = WL_ACT_REBOOT;
	snprintf(pending_action_path, sizeof(pending_action_path), "%s", mode);
	char out[64];
	snprintf(out, sizeof(out), "{\"rebooting\":true,\"mode\":\"%s\"}", mode);
	tx_send_ok(out);
}

static void cmd_launch(const char *arg)
{
	char canon[WIILINK_MAX_PATH], fspath[WIILINK_MAX_PATH + 32];
	if (!wiilink_normalize_path(arg, canon, sizeof(canon)) ||
	    !strcmp(canon, "/") ||
	    !make_fs_path(canon, fspath, sizeof(fspath))) {
		tx_send_err("BAD_PATH", "invalid path");
		return;
	}
	struct stat st;
	if (stat(fspath, &st) != 0 || S_ISDIR(st.st_mode)) {
		tx_send_err("NOT_FOUND", "launch target missing");
		return;
	}
	pending_action = WL_ACT_LAUNCH;
	snprintf(pending_action_path, sizeof(pending_action_path), "sd:%s", canon);
	char pesc[WIILINK_MAX_PATH + 64], out[WIILINK_MAX_PATH + 128];
	json_escape(pesc, sizeof(pesc), pending_action_path);
	snprintf(out, sizeof(out), "{\"launching\":\"%s\"}", pesc);
	tx_send_ok(out);
}

static void cmd_screenshot(void)
{
	if (!cur_env || !cur_env->front_fb) {
		tx_send_err("UNAVAILABLE", "framebuffer unavailable");
		return;
	}
	op_screen_pos = 0;
	op_mode = OP_SCREENSHOT;
	char out[128];
	snprintf(out, sizeof(out), "{\"width\":%d,\"height\":%d,\"format\":\"yuy2\",\"size\":%d}",
	         WL_SCREEN_W, WL_SCREEN_H, WL_SCREEN_BYTES);
	tx_send_ok(out);
}

static void cmd_usbdiag(void)
{
#ifdef HW_RVL
	char *buf = malloc(WL_CHUNK_SIZE);
	if (!buf) {
		tx_send_err("IO_ERR", "oom");
		return;
	}
	usbpad_diag(buf, WL_CHUNK_SIZE);
	tx_send_ok(buf);
	free(buf);
#else
	tx_send_ok("{\"ios\":58,\"host_stub\":true,\"devices\":[],\"pads\":[]}");
#endif
}

static void handle_command(char *line)
{
	if (op_mode != OP_IDLE) {
		tx_send_err("BUSY", "transfer in progress");
		return;
	}
	if (!strcmp(line, "INFO")) { cmd_info(); return; }
	if (!strcmp(line, "USBDIAG")) { cmd_usbdiag(); return; }
	if (!strcmp(line, "RELOAD")) { cmd_reload(); return; }
	if (!strcmp(line, "REBOOT")) { cmd_reboot(NULL); return; }
	if (!strncmp(line, "REBOOT ", 7)) { cmd_reboot(line + 7); return; }
	if (!strcmp(line, "SCREENSHOT")) { cmd_screenshot(); return; }
	if (!strcmp(line, "LS")) { cmd_ls("/"); return; }
	if (!strncmp(line, "LS ", 3)) { cmd_ls(line + 3); return; }
	if (!strncmp(line, "STAT ", 5)) { cmd_stat(line + 5); return; }
	if (!strncmp(line, "GET ", 4)) { cmd_get(line + 4); return; }
	if (!strncmp(line, "PUT ", 4)) { cmd_put(line + 4); return; }
	if (!strncmp(line, "SHA256 ", 7)) { cmd_sha256(line + 7); return; }
	if (!strncmp(line, "MKDIR ", 6)) { cmd_mkdir(line + 6); return; }
	if (!strncmp(line, "RM ", 3)) { cmd_rm(line + 3); return; }
	if (!strncmp(line, "LAUNCH ", 7)) { cmd_launch(line + 7); return; }
	tx_send_err("BAD_CMD", "unknown command");
}

static void handle_put_data(const uint8_t *data, uint32_t len)
{
	if (op_mode != OP_PUT || !op_file) {
		tx_send_err("BAD_STATE", "not in PUT");
		return;
	}
	if (op_done + len > op_expected) {
		op_cleanup(true);
		cli_close_after_tx = true;
		tx_send_err("SIZE_MISMATCH", "received more bytes than declared");
		return;
	}
	if (len > 0) {
		if (fwrite(data, 1, len, op_file) != len) {
			op_cleanup(true);
			cli_close_after_tx = true;
			tx_send_err("IO_ERR", "sd write failed");
			return;
		}
		wiilink_sha256_update(&op_sha, data, len);
		op_done += len;
	}
	if (op_expected > 0) {
		unsigned pct = (unsigned)((op_done * 100u) / op_expected);
		char b[48];
		snprintf(b, sizeof(b), "WIILINK SYNCING... %u%%", pct);
		set_banner(b);
	}
}

static void handle_put_end(void)
{
	if (op_mode != OP_PUT || !op_file) {
		tx_send_err("BAD_STATE", "not in PUT");
		return;
	}
	int close_rc = fclose(op_file);
	op_file = NULL;
	if (close_rc != 0) {
		remove(op_tmp_path);
		op_cleanup(false);
		tx_send_err("IO_ERR", "sd flush failed");
		return;
	}
	if (op_done != op_expected) {
		remove(op_tmp_path);
		op_cleanup(false);
		tx_send_err("SIZE_MISMATCH", "truncated transfer");
		return;
	}
	uint8_t actual_hash[32];
	wiilink_sha256_final(&op_sha, actual_hash);
	if (!wiilink_ct_eq(actual_hash, op_expected_hash, 32)) {
		char got_hex[65];
		wiilink_hex_encode(actual_hash, 32, got_hex);
		remove(op_tmp_path);
		op_cleanup(false);
		char msg[128];
		snprintf(msg, sizeof(msg), "sha256 mismatch got=%s", got_hex);
		tx_send_err("HASH_MISMATCH", msg);
		return;
	}
	/* Atomic replace (handle libfat EEXIST on existing destination). */
	if (rename(op_tmp_path, op_path) != 0) {
		(void)remove(op_path);
		if (rename(op_tmp_path, op_path) != 0) {
			remove(op_tmp_path);
			op_cleanup(false);
			tx_send_err("IO_ERR", "atomic rename failed");
			return;
		}
	}
	char hex[65], out[160];
	wiilink_hex_encode(actual_hash, 32, hex);
	uint64_t sz = op_done;
	op_tmp_path[0] = 0;
	op_cleanup(false);
	snprintf(out, sizeof(out), "{\"size\":%" PRIu64 ",\"sha256\":\"%s\"}", sz, hex);
	tx_send_ok(out);
}

static void handle_frame(uint8_t type, uint8_t *payload, uint32_t len)
{
	if (!cli_authed) {
		uint8_t tok[32];
		if (type == WL_MSG_AUTH && wl_key_loaded &&
		    wiilink_hex_decode((const char *)payload, len, tok, 32) &&
		    wiilink_ct_eq(tok, wl_key, 32)) {
			cli_authed = true;
			const char *ver = (cur_env && cur_env->version) ? cur_env->version : "2.2";
			char vesc[32], out[96];
			json_escape(vesc, sizeof(vesc), ver);
			snprintf(out, sizeof(out), "{\"ok\":true,\"version\":\"%s\"}", vesc);
			tx_send_ok(out);
		} else {
			cli_close_after_tx = true;
			tx_send_err("AUTH", "unauthorized");
		}
		return;
	}

	switch (type) {
	case WL_MSG_CMD:
		if (len >= sizeof(rx_buf)) {
			tx_send_err("BAD_CMD", "command too long");
			return;
		}
		payload[len] = 0;
		handle_command((char *)payload);
		break;
	case WL_MSG_DATA:
		handle_put_data(payload, len);
		break;
	case WL_MSG_END:
		handle_put_end();
		break;
	default:
		tx_send_err("BAD_CMD", "unexpected frame type");
		break;
	}
}

/* ------------------------------------------------------------------ streaming step */

static bool step_streaming_op(void)
{
	if (tx_off < tx_len) return false;
	switch (op_mode) {
	case OP_LS: {
		char chunk[WL_CHUNK_SIZE];
		size_t used = 0;
		for (int batch = 0; batch < 32; batch++) {
			struct dirent *de = readdir(op_dir);
			if (!de) {
				if (used > 0) {
					tx_queue_frame(WL_MSG_SDATA, chunk, (uint32_t)used);
					return true;
				}
				op_cleanup(false);
				tx_queue_frame(WL_MSG_SEND, "", 0);
				return true;
			}
			if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
			char kind = 'F';
			uint64_t sz = 0, mt = 0;
#ifdef _DIRENT_HAVE_D_STAT
			if (S_ISDIR(de->d_stat.st_mode)) kind = 'D';
			else sz = (uint64_t)de->d_stat.st_size;
			mt = (uint64_t)de->d_stat.st_mtime;
#else
			char child[WIILINK_MAX_PATH + 300];
			size_t plen = strlen(op_dir_prefix);
			const char *sep = (plen > 0 && op_dir_prefix[plen - 1] == '/') ? "" : "/";
			int cn = snprintf(child, sizeof(child), "%s%s%s", op_dir_prefix, sep, de->d_name);
			if (cn <= 0 || (size_t)cn >= sizeof(child)) continue;
			struct stat st;
			if (stat(child, &st) == 0) {
				if (S_ISDIR(st.st_mode)) kind = 'D';
				else sz = (uint64_t)st.st_size;
				mt = (uint64_t)st.st_mtime;
			}
#endif
			char line[320];
			int ln = snprintf(line, sizeof(line), "%c\t%" PRIu64 "\t%" PRIu64 "\t%s\n",
			                  kind, sz, mt, de->d_name);
			if (ln <= 0 || (size_t)ln >= sizeof(line)) continue;
			memcpy(chunk + used, line, (size_t)ln);
			used += (size_t)ln;
			if (sizeof(chunk) - used < sizeof(line)) break;
		}
		if (used > 0) {
			tx_queue_frame(WL_MSG_SDATA, chunk, (uint32_t)used);
			return true;
		}
		return false;
	}
	case OP_GET: {
		uint8_t buf[WL_CHUNK_SIZE];
		size_t n = fread(buf, 1, sizeof(buf), op_file);
		if (n > 0) {
			wiilink_sha256_update(&op_sha, buf, n);
			op_done += n;
			if (op_expected > 0) {
				unsigned pct = (unsigned)((op_done * 100u) / op_expected);
				char b[48];
				snprintf(b, sizeof(b), "WIILINK SYNCING... %u%%", pct);
				set_banner(b);
			}
			tx_queue_frame(WL_MSG_SDATA, buf, (uint32_t)n);
			return true;
		}
		if (ferror(op_file)) {
			op_cleanup(false);
			tx_send_err("IO_ERR", "sd read failed");
			return true;
		}
		uint8_t hash[32];
		char hex[65], out[160];
		wiilink_sha256_final(&op_sha, hash);
		wiilink_hex_encode(hash, 32, hex);
		uint64_t sz = op_done;
		op_cleanup(false);
		snprintf(out, sizeof(out), "{\"size\":%" PRIu64 ",\"sha256\":\"%s\"}", sz, hex);
		tx_queue_frame(WL_MSG_SEND, out, (uint32_t)strlen(out));
		return true;
	}
	case OP_SHA256: {
		uint8_t buf[WL_CHUNK_SIZE];
		size_t n = fread(buf, 1, sizeof(buf), op_file);
		if (n > 0) {
			wiilink_sha256_update(&op_sha, buf, n);
			op_done += n;
			cli_last_act_ms = wl_now_ms();
			if (op_expected > 0) {
				unsigned pct = (unsigned)((op_done * 100u) / op_expected);
				char b[48];
				snprintf(b, sizeof(b), "WIILINK HASHING... %u%%", pct);
				set_banner(b);
			}
			return true;
		}
		if (ferror(op_file)) {
			op_cleanup(false);
			tx_send_err("IO_ERR", "sd read failed");
			return true;
		}
		uint8_t hash[32];
		char hex[65], out[160];
		wiilink_sha256_final(&op_sha, hash);
		wiilink_hex_encode(hash, 32, hex);
		uint64_t sz = op_done;
		op_cleanup(false);
		snprintf(out, sizeof(out), "{\"size\":%" PRIu64 ",\"sha256\":\"%s\"}", sz, hex);
		tx_send_ok(out);
		return true;
	}
	case OP_SCREENSHOT: {
		if (!cur_env || !cur_env->front_fb) {
			op_cleanup(false);
			tx_send_err("UNAVAILABLE", "framebuffer lost");
			return true;
		}
		if (op_screen_pos >= WL_SCREEN_BYTES) {
			op_cleanup(false);
			tx_queue_frame(WL_MSG_SEND, "", 0);
			return true;
		}
		uint32_t rem = WL_SCREEN_BYTES - op_screen_pos;
		uint32_t chunk = rem < WL_CHUNK_SIZE ? rem : WL_CHUNK_SIZE;
		uint8_t buf[WL_CHUNK_SIZE];
		const uint32_t *words = cur_env->front_fb + (op_screen_pos / 4u);
		uint32_t nwords = chunk / 4u;
		for (uint32_t i = 0; i < nwords; i++) {
			uint32_t w = words[i];
			buf[i * 4]     = (uint8_t)(w >> 24);
			buf[i * 4 + 1] = (uint8_t)(w >> 16);
			buf[i * 4 + 2] = (uint8_t)(w >> 8);
			buf[i * 4 + 3] = (uint8_t)(w);
		}
		op_screen_pos += chunk;
		tx_queue_frame(WL_MSG_SDATA, buf, chunk);
		return true;
	}
	default:
		return false;
	}
}

static bool step_client_rx(void)
{
	if (tx_off < tx_len) return false;
	if (op_mode != OP_IDLE && op_mode != OP_PUT) return false;

	bool did = false;
	if (rx_hdr_got < 5) {
		int r = wl_recv(wl_cli_fd, rx_hdr + rx_hdr_got, 5 - rx_hdr_got);
		if (r > 0) {
			rx_hdr_got += (size_t)r;
			cli_last_act_ms = wl_now_ms();
			did = true;
			if (rx_hdr_got < 5) return true;
			rx_type = rx_hdr[0];
			rx_len = ((uint32_t)rx_hdr[1] << 24) |
			         ((uint32_t)rx_hdr[2] << 16) |
			         ((uint32_t)rx_hdr[3] << 8) |
			         ((uint32_t)rx_hdr[4]);
			rx_got = 0;
			if (rx_len > WL_CHUNK_SIZE) {
				cli_close_after_tx = true;
				tx_send_err("BAD_FRAME", "frame exceeds 8192 bytes");
				return true;
			}
			if (rx_len == 0) {
				rx_hdr_got = 0;
				handle_frame(rx_type, rx_buf, 0);
				return true;
			}
		} else if (r == 0) {
			client_close();
			return false;
		} else if (wl_is_wouldblock(r)) {
			return false;
		} else {
			client_close();
			return false;
		}
	}

	if (rx_got < rx_len) {
		int r = wl_recv(wl_cli_fd, rx_buf + rx_got, rx_len - rx_got);
		if (r > 0) {
			rx_got += (uint32_t)r;
			cli_last_act_ms = wl_now_ms();
			if (rx_got == rx_len) {
				uint8_t t = rx_type;
				uint32_t l = rx_len;
				rx_hdr_got = 0;
				rx_len = 0;
				rx_got = 0;
				handle_frame(t, rx_buf, l);
			}
			return true;
		} else if (r == 0) {
			client_close();
			return false;
		} else if (wl_is_wouldblock(r)) {
			return did;
		} else {
			client_close();
			return false;
		}
	}
	return did;
}

/* ------------------------------------------------------------------ sockets setup */

static bool open_udp_socket(void)
{
	int one = 1;
	wl_close(&wl_udp_fd);
	wl_udp_fd = wl_socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
	if (wl_udp_fd < 0) return false;
	(void)wl_setsockopt(wl_udp_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	(void)wl_setsockopt(wl_udp_fd, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));
	if (wl_set_nonblock(wl_udp_fd) < 0) {
		wl_close(&wl_udp_fd);
		return false;
	}
	struct sockaddr_in sa;
	memset(&sa, 0, sizeof(sa));
	sa.sin_family = AF_INET;
#ifdef HW_RVL
	sa.sin_port = htons(wl_cfg_udp_port);
	sa.sin_addr.s_addr = INADDR_ANY;
#else
	sa.sin_port = htons(wl_cfg_udp_port ? wl_cfg_udp_port : wl_bound_udp_port);
	sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
#endif
	if (wl_bind(wl_udp_fd, &sa) < 0) {
#ifndef HW_RVL
		if (wl_cfg_udp_port == 0 && wl_bound_udp_port != 0) {
			sa.sin_port = 0;
			if (wl_bind(wl_udp_fd, &sa) == 0) {
				socklen_t sl = sizeof(sa);
				if (getsockname(wl_udp_fd, (struct sockaddr *)&sa, &sl) == 0)
					wl_bound_udp_port = ntohs(sa.sin_port);
				return true;
			}
		}
#endif
		wl_close(&wl_udp_fd);
		return false;
	}
#ifndef HW_RVL
	socklen_t sl = sizeof(sa);
	if (getsockname(wl_udp_fd, (struct sockaddr *)&sa, &sl) == 0)
		wl_bound_udp_port = ntohs(sa.sin_port);
#endif
	return true;
}

static bool open_tcp_listener(void)
{
	int one = 1;
	wl_close(&wl_tcp_fd);
	wl_tcp_fd = wl_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
	if (wl_tcp_fd < 0) return false;
	(void)wl_setsockopt(wl_tcp_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (wl_set_nonblock(wl_tcp_fd) < 0) {
		wl_close(&wl_tcp_fd);
		return false;
	}
	struct sockaddr_in tsa;
	memset(&tsa, 0, sizeof(tsa));
	tsa.sin_family = AF_INET;
#ifdef HW_RVL
	tsa.sin_port = htons(wl_cfg_tcp_port);
	tsa.sin_addr.s_addr = INADDR_ANY;
#else
	uint16_t want_port = wl_cfg_tcp_port ? wl_cfg_tcp_port : wl_bound_tcp_port;
	tsa.sin_port = htons(want_port);
	tsa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
#endif
	if (wl_bind(wl_tcp_fd, &tsa) < 0 || wl_listen(wl_tcp_fd, 4) < 0) {
		wl_close(&wl_tcp_fd);
		return false;
	}
#ifndef HW_RVL
	socklen_t tsl = sizeof(tsa);
	if (getsockname(wl_tcp_fd, (struct sockaddr *)&tsa, &tsl) == 0)
		wl_bound_tcp_port = ntohs(tsa.sin_port);
#endif
	return true;
}

static bool listener_healthy(void)
{
	if (wl_tcp_fd < 0) return false;
	struct sockaddr_in sa;
	if (wl_getsockname(wl_tcp_fd, &sa) < 0) return false;
#ifdef HW_RVL
	uint16_t want = wl_cfg_tcp_port;
#else
	uint16_t want = wl_bound_tcp_port ? wl_bound_tcp_port : wl_cfg_tcp_port;
#endif
	if (want != 0 && ntohs(sa.sin_port) != want) return false;
	return true;
}

static void update_status_label(void)
{
	switch (wl_state) {
	case WL_STATE_ONLINE:
#ifdef HW_RVL
		snprintf(wl_label_buf, sizeof(wl_label_buf), "WIILINK: %s:%u", wl_ip_buf, wl_cfg_tcp_port);
#else
		snprintf(wl_label_buf, sizeof(wl_label_buf), "WIILINK: %s:%u", wl_ip_buf,
		         wl_bound_tcp_port ? wl_bound_tcp_port : wl_cfg_tcp_port);
#endif
		break;
	case WL_STATE_CONNECTING:
		snprintf(wl_label_buf, sizeof(wl_label_buf), "WIILINK: CONNECTING...");
		break;
	case WL_STATE_OFFLINE:
		snprintf(wl_label_buf, sizeof(wl_label_buf), "WIILINK: OFFLINE");
		break;
	case WL_STATE_NO_KEY:
		snprintf(wl_label_buf, sizeof(wl_label_buf), "WIILINK: NO KEY");
		break;
	default:
		snprintf(wl_label_buf, sizeof(wl_label_buf), "WIILINK: OFF");
		break;
	}
}

#ifdef HW_RVL
static void format_ip_u32(uint32_t ip)
{
	snprintf(wl_ip_buf, sizeof(wl_ip_buf), "%u.%u.%u.%u",
	         (unsigned)((ip >> 24) & 0xff), (unsigned)((ip >> 16) & 0xff),
	         (unsigned)((ip >> 8) & 0xff), (unsigned)(ip & 0xff));
}
#endif

static void wl_reset_network(void)
{
	client_close();
	wl_close(&wl_tcp_fd);
	wl_close(&wl_udp_fd);
#ifdef HW_RVL
	net_deinit();
	wl_ip_u32 = 0;
#endif
	wl_net_started = false;
	wl_ip_buf[0] = 0;
	wl_rebind_fails = 0;
	wl_was_offline = true;
	if (wl_retry_attempts < 30u) wl_retry_attempts++;
	wl_state = WL_STATE_OFFLINE;
	wl_last_retry_ms = wl_now_ms();
	update_status_label();
}

static void wl_start_net_init(void)
{
	wl_rebind_fails = 0;
	wl_last_rebind_ms = 0;
#ifdef HW_RVL
	net_deinit();
	s32 r = net_init_async(NULL, NULL);
	if (r < 0 && r != -EBUSY) {
		wl_net_started = false;
		wl_was_offline = true;
		if (wl_retry_attempts < 30u) wl_retry_attempts++;
		wl_state = WL_STATE_OFFLINE;
		wl_last_retry_ms = wl_now_ms();
	} else {
		wl_net_started = true;
		wl_state = WL_STATE_CONNECTING;
		wl_conn_start_ms = wl_now_ms();
	}
#else
	if (wl_host_link_down) {
		wl_close(&wl_tcp_fd);
		wl_close(&wl_udp_fd);
		wl_net_started = false;
		wl_ip_buf[0] = 0;
		wl_was_offline = true;
		if (wl_retry_attempts < 30u) wl_retry_attempts++;
		wl_state = WL_STATE_OFFLINE;
		wl_last_retry_ms = wl_now_ms();
		update_status_label();
		return;
	}
	snprintf(wl_ip_buf, sizeof(wl_ip_buf), "127.0.0.1");
	(void)open_udp_socket();
	if (open_tcp_listener()) {
		wl_net_started = true;
		wl_state = WL_STATE_ONLINE;
		if (wl_was_offline) {
			wl_watchdog_reconnects++;
			wl_was_offline = false;
		}
		wl_retry_attempts = 0;
		wl_last_beacon_ms = wl_last_health_ms = wl_now_ms();
	} else {
		wl_close(&wl_udp_fd);
		wl_net_started = false;
		wl_was_offline = true;
		if (wl_retry_attempts < 30u) wl_retry_attempts++;
		wl_state = WL_STATE_OFFLINE;
		wl_last_retry_ms = wl_now_ms();
	}
#endif
	update_status_label();
}

static void wl_recover_listener(void)
{
	wl_close(&wl_tcp_fd);
	wl_close(&wl_udp_fd);
#ifdef HW_RVL
	u32 ip = net_gethostip();
	if (ip == 0) {
		wl_reset_network();
		return;
	}
	if (ip != wl_ip_u32) {
		wl_ip_u32 = ip;
		format_ip_u32(ip);
		update_status_label();
	}
#endif
	(void)open_udp_socket();
	if (open_tcp_listener()) {
		wl_rebind_fails = 0;
		wl_rebind_count++;
		wl_last_beacon_ms = wl_last_health_ms = wl_now_ms();
		(void)send_udp_beacon();
		return;
	}
	wl_rebind_fails++;
	wl_last_rebind_ms = wl_now_ms();
	if (wl_rebind_fails >= WL_MAX_REBIND_FAILS) {
		wl_reset_network();
	}
}

/* ------------------------------------------------------------------ public API */

void wiilink_init(void)
{
	wl_boot_ms = wl_now_ms();
#ifdef HW_RVL
	next_query = server_ip = attempts = 0;
#endif
	wl_ip_buf[0] = 0;
	set_banner("");
	pending_action = WL_ACT_NONE;
	ready_action = WL_ACT_NONE;
	wl_rebind_fails = 0;
	wl_rebind_count = 0;
	wl_retry_attempts = 0;
	wl_watchdog_reconnects = 0;
	wl_was_offline = false;
#ifdef HW_RVL
	wl_ip_u32 = 0;
#endif

	wl_key_loaded = load_key_file();
	if (!wl_key_loaded) {
		wl_state = WL_STATE_NO_KEY;
		update_status_label();
		return;
	}
	if (disabled_marker_exists()) {
		wl_state = WL_STATE_DISABLED;
		update_status_label();
		return;
	}

	wl_start_net_init();
}

void wiilink_shutdown(void)
{
	client_close();
	wl_close(&wl_tcp_fd);
	wl_close(&wl_udp_fd);
#ifdef HW_RVL
	if (wl_net_started) {
		net_deinit();
		wl_net_started = false;
	}
	wl_ip_u32 = 0;
#else
	wl_net_started = false;
	wl_bound_tcp_port = 0;
	wl_bound_udp_port = 0;
	wl_inject_tcp_revents = 0;
	wl_inject_poll_err = 0;
#endif
	wl_ip_buf[0] = 0;
	set_banner("");
	if (wl_state == WL_STATE_ONLINE || wl_state == WL_STATE_CONNECTING)
		wl_state = WL_STATE_DISABLED;
	update_status_label();
}

void wiilink_toggle_or_retry(void)
{
	char dpath[WIILINK_MAX_PATH + 32];
	make_fs_path("/menu240/wiilink.off", dpath, sizeof(dpath));

	if (wl_state == WL_STATE_ONLINE || wl_state == WL_STATE_CONNECTING) {
		wiilink_shutdown();
		FILE *f = fopen(dpath, "wb");
		if (f) fclose(f);
		wl_state = WL_STATE_DISABLED;
		update_status_label();
	} else {
		(void)remove(dpath);
		wiilink_shutdown();
		wiilink_init();
	}
}

void wiilink_poll(const wiilink_env_t *env)
{
	cur_env = env;

	if (wl_state == WL_STATE_OFFLINE) {
		/* Idle-only non-blocking Wi-Fi reconnect watchdog with bounded exponential backoff. */
		if (wl_cli_fd >= 0 || op_mode != OP_IDLE || cli_sd_paused) return;
		uint64_t now_retry = wl_now_ms();
		unsigned step = wl_retry_attempts > 0 ? wl_retry_attempts - 1u : 0u;
		uint64_t wait_ms = wiilink_reconnect_backoff_ms(step, wl_retry_ms, wl_retry_max_ms);
		if (now_retry >= wl_last_retry_ms && now_retry - wl_last_retry_ms >= wait_ms) {
			wl_start_net_init();
		}
		return;
	}

#ifdef HW_RVL
	if (wl_state == WL_STATE_CONNECTING) {
		s32 st = net_get_status();
		if (st == -EBUSY) {
			uint64_t now_c = wl_now_ms();
			if (now_c >= wl_conn_start_ms && now_c - wl_conn_start_ms >= WL_CONN_TIMEOUT_MS) {
				wl_reset_network();
			}
			return;
		}
		if (st != 0) {
			wl_reset_network();
			return;
		}
		/* Throttle repeated bind retries (e.g. transient EADDRINUSE after reload). */
		uint64_t now_c = wl_now_ms();
		if (wl_rebind_fails > 0 && now_c >= wl_last_rebind_ms && now_c - wl_last_rebind_ms < wl_rebind_ms) {
			return;
		}
		u32 ip = net_gethostip();
		if (ip == 0) {
			wl_reset_network();
			return;
		}
		wl_ip_u32 = ip;
		format_ip_u32(ip);
		(void)open_udp_socket();
		if (open_tcp_listener()) {
			wl_rebind_fails = 0;
			wl_state = WL_STATE_ONLINE;
			if (wl_was_offline) {
				wl_watchdog_reconnects++;
				wl_was_offline = false;
			}
			wl_retry_attempts = 0;
			update_status_label();
			wl_last_beacon_ms = wl_last_health_ms = now_c;
			(void)send_udp_beacon();
		} else {
			wl_rebind_fails++;
			wl_last_rebind_ms = now_c;
			if (wl_rebind_fails >= WL_MAX_REBIND_FAILS) {
				wl_reset_network();
			}
		}
		return;
	}
#endif

	if (wl_state != WL_STATE_ONLINE) return;

	uint64_t now = wl_now_ms();
	if (wl_tcp_fd < 0) {
		if (wl_cli_fd < 0 && op_mode == OP_IDLE && !cli_sd_paused &&
		    now >= wl_last_rebind_ms && now - wl_last_rebind_ms >= wl_rebind_ms) {
			wl_recover_listener();
		}
		if (wl_tcp_fd < 0) return;
	}

	if (wl_cli_fd < 0 && op_mode == OP_IDLE && !cli_sd_paused &&
	    now >= wl_last_health_ms && now - wl_last_health_ms >= wl_health_ms) {
		wl_last_health_ms = now;
		bool need_rebind = !listener_healthy();
#ifdef HW_RVL
		s32 nst = net_get_status();
		if (nst < 0 && nst != -EBUSY) {
			wl_reset_network();
			return;
		}
		u32 ip = net_gethostip();
		if (ip == 0) {
			wl_reset_network();
			return;
		}
		if (ip != wl_ip_u32) {
			wl_ip_u32 = ip;
			format_ip_u32(ip);
			update_status_label();
			need_rebind = true;
		}
#else
		if (wl_host_link_down) {
			wl_reset_network();
			return;
		}
#endif
		if (need_rebind) {
			wl_recover_listener();
			if (wl_state != WL_STATE_ONLINE || wl_tcp_fd < 0) return;
		} else if (wl_udp_fd < 0) {
			(void)open_udp_socket();
		}
	}

	if (wl_cli_fd < 0 && now >= wl_last_beacon_ms && now - wl_last_beacon_ms >= WL_BEACON_MS) {
		wl_last_beacon_ms = now;
		int br = send_udp_beacon();
		if (br < 0 && !wl_is_wouldblock(br)) {
			if (wl_is_net_fatal(br)) {
				wl_reset_network();
				return;
			}
			wl_close(&wl_udp_fd);
			(void)open_udp_socket();
			if (!listener_healthy()) {
				wl_recover_listener();
				if (wl_state != WL_STATE_ONLINE || wl_tcp_fd < 0) return;
			}
		}
	}

#ifdef HW_RVL
	clock_request(now);
#endif
	/* Bounded loop per frame so bulk transfers stay fast without stalling UI. */
	for (int iter = 0; iter < 8; iter++) {
		wl_sock_t fds[3];
		short ev[3], rev[3];
		int nfds = 0;
		int idx_udp = -1, idx_tcp = -1, idx_cli = -1;

		if (wl_udp_fd >= 0 && iter == 0) {
			idx_udp = nfds;
			fds[nfds] = wl_udp_fd;
			ev[nfds] = POLLIN;
			nfds++;
		}
		if (wl_tcp_fd >= 0 && wl_cli_fd < 0 && iter == 0) {
			idx_tcp = nfds;
			fds[nfds] = wl_tcp_fd;
			ev[nfds] = POLLIN;
			nfds++;
		}
		if (wl_cli_fd >= 0) {
			idx_cli = nfds;
			fds[nfds] = wl_cli_fd;
			ev[nfds] = (tx_off < tx_len) ? (POLLIN | POLLOUT) : POLLIN;
			nfds++;
		}
		if (nfds == 0) break;

		int pr = wl_poll_fds(fds, ev, rev, nfds);
#ifndef HW_RVL
		if (wl_inject_poll_err != 0) {
			pr = wl_inject_poll_err;
			wl_inject_poll_err = 0;
		} else if (idx_tcp >= 0 && wl_inject_tcp_revents != 0) {
			rev[idx_tcp] = wl_inject_tcp_revents;
			wl_inject_tcp_revents = 0;
			if (pr <= 0) pr = 1;
		}
#endif
		bool progress = false;

		if (pr < 0) {
			if (wl_is_net_fatal(pr)) {
				wl_reset_network();
			} else if (wl_cli_fd >= 0) {
				client_close();
			} else {
				wl_recover_listener();
			}
			break;
		}

		if (pr > 0) {
			if (idx_udp >= 0) {
				if (rev[idx_udp] & (POLLERR | POLLHUP | POLLNVAL)) {
					wl_close(&wl_udp_fd);
					(void)open_udp_socket();
				} else if (rev[idx_udp] & POLLIN) {
					handle_udp_packet();
				}
			}
			if (idx_tcp >= 0 && wl_cli_fd < 0) {
				if (rev[idx_tcp] & (POLLERR | POLLHUP | POLLNVAL)) {
					wl_recover_listener();
					break;
				}
				if (rev[idx_tcp] & POLLIN) {
					struct sockaddr_in ca;
					wl_sock_t c = wl_accept(wl_tcp_fd, &ca);
					if (c >= 0) {
						if (wl_set_nonblock(c) < 0) {
							wl_close(&c);
						} else {
							wl_cli_fd = c;
							cli_authed = false;
							cli_close_after_tx = false;
							cli_last_act_ms = wl_now_ms();
							rx_hdr_got = 0;
							rx_len = 0;
							rx_got = 0;
							tx_len = 0;
							tx_off = 0;
							progress = true;
						}
					} else if (!wl_is_wouldblock(c) && !wl_is_accept_transient(c)) {
						wl_recover_listener();
						break;
					}
				}
			}
			if (idx_cli >= 0 && wl_cli_fd >= 0) {
				if (rev[idx_cli] & (POLLERR | POLLNVAL)) {
					client_close();
					break;
				}
				if (tx_off < tx_len && (rev[idx_cli] & POLLOUT)) {
					if (tx_flush()) progress = true;
				}
				if (wl_cli_fd >= 0 && (rev[idx_cli] & (POLLIN | POLLHUP))) {
					if (step_client_rx()) progress = true;
				}
				if (wl_cli_fd >= 0 && (rev[idx_cli] & POLLHUP) && !(rev[idx_cli] & POLLIN)) {
					client_close();
					break;
				}
			}
		}

		if (wl_cli_fd >= 0) {
#ifndef HW_RVL
			if (tx_off < tx_len) {
				if (tx_flush()) progress = true;
			}
#endif
			if (wl_cli_fd >= 0 && tx_off == tx_len && op_mode != OP_IDLE && op_mode != OP_PUT) {
				if (step_streaming_op()) {
					progress = true;
#ifdef HW_RVL
					/* Pace OP_LS to one 32-entry chunk per VSync (~1920 entries/s) so fast
					 * directory scans never fill IOS's TCP send buffer and hit libogc's
					 * net_sendto() partial-send -EAGAIN bug. */
					if (op_mode == OP_LS) break;
#else
					if (wl_cli_fd >= 0 && tx_off < tx_len) (void)tx_flush();
#endif
				}
			}
			if (wl_cli_fd >= 0) {
				uint64_t tnow = wl_now_ms();
				uint64_t limit = cli_authed ? wl_idle_timeout_ms : wl_auth_timeout_ms;
				if (tnow >= cli_last_act_ms && (tnow - cli_last_act_ms) >= limit) {
					client_close();
					break;
				}
			}
		}

		if (!progress) break;
	}
}

wiilink_state_t wiilink_state(void) { return wl_state; }
const char *wiilink_ip_str(void) { return wl_ip_buf; }
const char *wiilink_status_label(void) { return wl_label_buf; }

const char *wiilink_status_detail(void)
{
	switch (wl_state) {
	case WL_STATE_ONLINE:     return "WIRELESS SD ACCESS  A TO DISABLE";
	case WL_STATE_CONNECTING: return "CONNECTING TO WII WI-FI...";
	case WL_STATE_OFFLINE:    return "WI-FI OFFLINE  A TO RETRY";
	case WL_STATE_NO_KEY:     return "MISSING SD:/MENU240/WIILINK.KEY";
	default:                  return "DISABLED  A TO ENABLE";
	}
}

bool wiilink_busy(void)
{
	return op_mode != OP_IDLE;
}

bool wiilink_client_active(void)
{
	return wl_cli_fd >= 0 || op_mode != OP_IDLE;
}

const char *wiilink_banner(void)
{
	return wl_banner_buf;
}

wiilink_action_t wiilink_take_action(char *path_out, size_t path_out_size)
{
	wiilink_action_t act = ready_action;
	if (act != WL_ACT_NONE) {
		if (path_out && path_out_size)
			snprintf(path_out, path_out_size, "%s", ready_action_path);
		ready_action = WL_ACT_NONE;
		ready_action_path[0] = 0;
	} else if (path_out && path_out_size) {
		path_out[0] = 0;
	}
	return act;
}

unsigned wiilink_retry_attempts(void) { return wl_retry_attempts; }
uint32_t wiilink_reconnect_count(void) { return wl_watchdog_reconnects; }

#ifndef HW_RVL
void wiilink_host_configure(const char *sd_root, uint16_t udp_port, uint16_t tcp_port)
{
	snprintf(wl_sd_root, sizeof(wl_sd_root), "%s", sd_root ? sd_root : "sd:");
	wl_cfg_udp_port = udp_port;
	wl_cfg_tcp_port = tcp_port;
}

void wiilink_host_set_timeouts(uint64_t auth_ms, uint64_t idle_ms, uint64_t retry_ms,
                               uint64_t rebind_ms, uint64_t health_ms)
{
	wl_auth_timeout_ms = auth_ms ? auth_ms : WL_AUTH_TIMEOUT_MS;
	wl_idle_timeout_ms = idle_ms ? idle_ms : WL_IDLE_TIMEOUT_MS;
	wl_retry_ms = retry_ms ? retry_ms : WL_RETRY_MS;
	wl_rebind_ms = rebind_ms ? rebind_ms : WL_REBIND_MS;
	wl_health_ms = health_ms ? health_ms : WL_HEALTH_MS;
}

void wiilink_host_set_max_retry_ms(uint64_t max_ms)
{
	wl_retry_max_ms = max_ms ? max_ms : WL_RETRY_MAX_MS;
}

void wiilink_host_set_link_down(bool down)
{
	wl_host_link_down = down;
}

void wiilink_host_inject_listener_fault(short revents, int poll_err)
{
	wl_inject_tcp_revents = revents;
	wl_inject_poll_err = poll_err;
}

void wiilink_host_close_listener_fd(void)
{
	if (wl_tcp_fd >= 0) close(wl_tcp_fd);
}

uint32_t wiilink_host_rebind_count(void) { return wl_rebind_count; }
int wiilink_host_listener_fd(void) { return wl_tcp_fd; }
int wiilink_host_client_fd(void) { return wl_cli_fd; }
uint16_t wiilink_host_tcp_port(void) { return wl_bound_tcp_port; }
uint16_t wiilink_host_udp_port(void) { return wl_bound_udp_port; }
#endif

#endif /* !FORWARDER && !GECKO_BOOT */
