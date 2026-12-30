#ifndef MENU240_WIILINK_H
#define MENU240_WIILINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define WIILINK_UDP_PORT 24024
#define WIILINK_TCP_PORT 24025
#define WIILINK_MAX_PATH 512

typedef enum {
	WL_STATE_DISABLED = 0,
	WL_STATE_NO_KEY,
	WL_STATE_CONNECTING,
	WL_STATE_ONLINE,
	WL_STATE_OFFLINE,
} wiilink_state_t;

typedef enum {
	WL_ACT_NONE = 0,
	WL_ACT_RELOAD,
	WL_ACT_REBOOT,
	WL_ACT_LAUNCH,
} wiilink_action_t;

typedef struct {
	const char *version;
	const char *mode_name;
	const char *tab_name;
	const char *library_name;
	const char *selection_name;
	bool sd_ok;
	const uint32_t *front_fb; /* 320x240 YUY2 words, NULL if unavailable */
	void (*before_sd_io)(void);
	void (*after_sd_io)(void);
} wiilink_env_t;

/* Framing message types */
enum {
	WL_MSG_AUTH = 0x01,
	WL_MSG_CMD  = 0x02,
	WL_MSG_DATA = 0x03,
	WL_MSG_END  = 0x04,

	WL_MSG_OK   = 0x80,
	WL_MSG_ERR  = 0x81,
	WL_MSG_SDATA = 0x82,
	WL_MSG_SEND  = 0x83,
};

#if defined(FORWARDER) || defined(GECKO_BOOT)
static inline void wiilink_clock(char text[6], time_t rtc) {
	struct tm local;
	if (localtime_r(&rtc, &local)) strftime(text, 6, "%H:%M", &local);
}
static inline void wiilink_init(void) {}
static inline void wiilink_poll(const wiilink_env_t *env) { (void)env; }
static inline void wiilink_shutdown(void) {}
static inline void wiilink_toggle_or_retry(void) {}
static inline wiilink_state_t wiilink_state(void) { return WL_STATE_DISABLED; }
static inline const char *wiilink_ip_str(void) { return ""; }
static inline const char *wiilink_status_label(void) { return "WIILINK: DISABLED"; }
static inline const char *wiilink_status_detail(void) { return "UNAVAILABLE IN LOADER"; }
static inline bool wiilink_busy(void) { return false; }
static inline bool wiilink_client_active(void) { return false; }
static inline const char *wiilink_banner(void) { return ""; }
static inline wiilink_action_t wiilink_take_action(char *p, size_t n) {
	if (p && n) p[0] = 0;
	return WL_ACT_NONE;
}
static inline unsigned wiilink_retry_attempts(void) { return 0; }
static inline uint32_t wiilink_reconnect_count(void) { return 0; }
#else
void wiilink_clock(char text[6], time_t rtc);
void wiilink_init(void);
void wiilink_poll(const wiilink_env_t *env);
void wiilink_shutdown(void);
void wiilink_toggle_or_retry(void);

wiilink_state_t wiilink_state(void);
const char *wiilink_ip_str(void);
const char *wiilink_status_label(void);
const char *wiilink_status_detail(void);
bool wiilink_busy(void);
bool wiilink_client_active(void);
const char *wiilink_banner(void);
wiilink_action_t wiilink_take_action(char *path_out, size_t path_out_size);
unsigned wiilink_retry_attempts(void);
uint32_t wiilink_reconnect_count(void);
#endif

/* Pure helpers exposed for unit testing */
typedef struct {
	uint32_t state[8];
	uint64_t bitlen;
	uint8_t data[64];
	size_t datalen;
} wiilink_sha256_t;

void wiilink_sha256_init(wiilink_sha256_t *ctx);
void wiilink_sha256_update(wiilink_sha256_t *ctx, const uint8_t *data, size_t len);
void wiilink_sha256_final(wiilink_sha256_t *ctx, uint8_t hash[32]);
void wiilink_hex_encode(const uint8_t *in, size_t len, char *out);
bool wiilink_hex_decode(const char *hex, size_t hex_len, uint8_t *out, size_t out_len);
bool wiilink_ct_eq(const uint8_t *a, const uint8_t *b, size_t len);
bool wiilink_normalize_path(const char *raw, char *canonical, size_t canonical_sz);
bool wiilink_is_protected_rm(const char *canonical);
uint64_t wiilink_reconnect_backoff_ms(unsigned attempts, uint64_t base_ms, uint64_t max_ms);

#ifndef HW_RVL
void wiilink_host_configure(const char *sd_root, uint16_t udp_port, uint16_t tcp_port);
void wiilink_host_set_timeouts(uint64_t auth_ms, uint64_t idle_ms, uint64_t retry_ms,
                               uint64_t rebind_ms, uint64_t health_ms);
void wiilink_host_set_max_retry_ms(uint64_t max_ms);
void wiilink_host_set_link_down(bool down);
void wiilink_host_inject_listener_fault(short revents, int poll_err);
void wiilink_host_close_listener_fd(void);
uint32_t wiilink_host_rebind_count(void);
int wiilink_host_listener_fd(void);
int wiilink_host_client_fd(void);
uint16_t wiilink_host_tcp_port(void);
uint16_t wiilink_host_udp_port(void);
#endif

#endif
