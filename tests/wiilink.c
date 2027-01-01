#include "../source/wiilink.h"
#include <arpa/inet.h>
#include <assert.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static const char TEST_KEY_HEX[] =
	"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

static int sd_pause_calls = 0;
static int sd_resume_calls = 0;
static void before_sd(void) { sd_pause_calls++; }
static void after_sd(void)  { sd_resume_calls++; }

static wiilink_env_t make_env(void)
{
	wiilink_env_t e;
	memset(&e, 0, sizeof(e));
	e.version = "2.4.7";
	e.mode_name = "240p";
	e.tab_name = "GAMES";
	e.library_name = "NES";
	e.selection_name = "SCANLINE ONLINE";
	e.sd_ok = true;
	e.before_sd_io = before_sd;
	e.after_sd_io = after_sd;
	return e;
}

static void pump(const wiilink_env_t *env, int iters, int sleep_us)
{
	for (int i = 0; i < iters; i++) {
		wiilink_poll(env);
		if (sleep_us > 0) usleep((useconds_t)sleep_us);
	}
}

static int connect_loopback(uint16_t port)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	assert(fd >= 0);
	struct sockaddr_in sa;
	memset(&sa, 0, sizeof(sa));
	sa.sin_family = AF_INET;
	sa.sin_port = htons(port);
	sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	assert(connect(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0);
	return fd;
}

static void send_frame(int fd, uint8_t type, const void *payload, uint32_t len)
{
	uint8_t hdr[5];
	hdr[0] = type;
	hdr[1] = (uint8_t)(len >> 24);
	hdr[2] = (uint8_t)(len >> 16);
	hdr[3] = (uint8_t)(len >> 8);
	hdr[4] = (uint8_t)(len);
	assert(send(fd, hdr, 5, 0) == 5);
	if (len > 0) assert(send(fd, payload, len, 0) == (ssize_t)len);
}

static void recv_frame_pumping(int fd, const wiilink_env_t *env,
                               uint8_t *type_out, char *buf, size_t cap, uint32_t *len_out)
{
	uint8_t hdr[5];
	size_t got = 0;
	for (int tries = 0; tries < 400 && got < 5; tries++) {
		wiilink_poll(env);
		ssize_t r = recv(fd, hdr + got, 5 - got, MSG_DONTWAIT);
		if (r > 0) got += (size_t)r;
		else usleep(1000);
	}
	assert(got == 5);
	*type_out = hdr[0];
	uint32_t len = ((uint32_t)hdr[1] << 24) | ((uint32_t)hdr[2] << 16) |
	               ((uint32_t)hdr[3] << 8) | ((uint32_t)hdr[4]);
	assert(len < cap);
	uint32_t bgot = 0;
	for (int tries = 0; tries < 400 && bgot < len; tries++) {
		wiilink_poll(env);
		ssize_t r = recv(fd, buf + bgot, len - bgot, MSG_DONTWAIT);
		if (r > 0) bgot += (uint32_t)r;
		else usleep(1000);
	}
	assert(bgot == len);
	buf[len] = 0;
	if (len_out) *len_out = len;
}

static int connect_and_auth(const wiilink_env_t *env)
{
	uint16_t port = wiilink_host_tcp_port();
	assert(port > 0);
	int fd = connect_loopback(port);
	send_frame(fd, WL_MSG_AUTH, TEST_KEY_HEX, (uint32_t)strlen(TEST_KEY_HEX));
	uint8_t rtype = 0;
	char rbuf[512];
	recv_frame_pumping(fd, env, &rtype, rbuf, sizeof(rbuf), NULL);
	assert(rtype == WL_MSG_OK);
	assert(strstr(rbuf, "\"ok\":true") != NULL);
	return fd;
}

int main(void)
{
	/* 1. Bounded exponential backoff unit tests (including overflow guard). */
	assert(wiilink_reconnect_backoff_ms(0, 5000, 60000) == 5000);
	assert(wiilink_reconnect_backoff_ms(1, 5000, 60000) == 10000);
	assert(wiilink_reconnect_backoff_ms(2, 5000, 60000) == 20000);
	assert(wiilink_reconnect_backoff_ms(3, 5000, 60000) == 40000);
	assert(wiilink_reconnect_backoff_ms(4, 5000, 60000) == 60000);
	assert(wiilink_reconnect_backoff_ms(5, 5000, 60000) == 60000);
	assert(wiilink_reconnect_backoff_ms(1000, 5000, 60000) == 60000);
	assert(wiilink_reconnect_backoff_ms(0, 100, 250) == 100);
	assert(wiilink_reconnect_backoff_ms(1, 100, 250) == 200);
	assert(wiilink_reconnect_backoff_ms(2, 100, 250) == 250);

	/* Prepare temporary SD root with wiilink.key */
	assert(mkdir("wl_sd", 0755) == 0);
	assert(mkdir("wl_sd/menu240", 0755) == 0);
	FILE *kf = fopen("wl_sd/menu240/wiilink.key", "wb");
	assert(kf != NULL);
	assert(fwrite(TEST_KEY_HEX, 1, strlen(TEST_KEY_HEX), kf) == strlen(TEST_KEY_HEX));
	fclose(kf);

	wiilink_host_configure("wl_sd", 0, 0);
	wiilink_host_set_timeouts(1000, 5000, 20, 20, 25);
	wiilink_host_set_max_retry_ms(60);
	wiilink_host_set_link_down(false);
	wiilink_init();
	assert(wiilink_state() == WL_STATE_ONLINE);
	assert(wiilink_reconnect_count() == 0);
	wiilink_env_t env = make_env();

	/* 2. Background idle Wi-Fi drop & bounded-backoff watchdog auto-reconnect. */
	wiilink_host_set_link_down(true);
	pump(&env, 40, 2000); /* > health_ms (25ms): watchdog detects link drop */
	assert(wiilink_state() == WL_STATE_OFFLINE);
	unsigned attempts_before = wiilink_retry_attempts();
	assert(attempts_before >= 1);
	pump(&env, 50, 2500); /* non-blocking retries advance backoff without blocking */
	assert(wiilink_state() == WL_STATE_OFFLINE);
	assert(wiilink_retry_attempts() > attempts_before);

	/* Restore Wi-Fi link -> watchdog recovers automatically without user input. */
	wiilink_host_set_link_down(false);
	pump(&env, 60, 2500);
	assert(wiilink_state() == WL_STATE_ONLINE);
	assert(wiilink_reconnect_count() == 1);
	assert(wiilink_retry_attempts() == 0);

	/* Verify INFO reports reconnects=1 and accepts commands cleanly post-recovery. */
	{
		int fd = connect_and_auth(&env);
		send_frame(fd, WL_MSG_CMD, "INFO", 4);
		uint8_t rtype = 0;
		char rbuf[1024];
		recv_frame_pumping(fd, &env, &rtype, rbuf, sizeof(rbuf), NULL);
		assert(rtype == WL_MSG_OK);
		assert(strstr(rbuf, "\"reconnects\":1") != NULL);
		assert(strstr(rbuf, "\"version\":\"2.4.7\"") != NULL);
		close(fd);
		pump(&env, 10, 1000);
	}

	/* 3. Watchdog must NEVER interrupt an active client / SD I/O transfer. */
	{
		const char *payload = "wiilink-sd-safety";
		wiilink_sha256_t sha;
		uint8_t dig[32];
		char hex[65];
		wiilink_sha256_init(&sha);
		wiilink_sha256_update(&sha, (const uint8_t *)payload, strlen(payload));
		wiilink_sha256_final(&sha, dig);
		wiilink_hex_encode(dig, 32, hex);

		int fd = connect_and_auth(&env);
		char cmd[256];
		snprintf(cmd, sizeof(cmd), "PUT /menu240/test.txt %zu %s", strlen(payload), hex);
		send_frame(fd, WL_MSG_CMD, cmd, (uint32_t)strlen(cmd));
		uint8_t rtype = 0;
		char rbuf[512];
		recv_frame_pumping(fd, &env, &rtype, rbuf, sizeof(rbuf), NULL);
		assert(rtype == WL_MSG_OK);
		assert(wiilink_busy());

		/* Simulate link-down flag mid-PUT; watchdog must stay quiescent while client/SD is busy! */
		wiilink_host_set_link_down(true);
		pump(&env, 25, 2000);
		assert(wiilink_state() == WL_STATE_ONLINE);
		assert(wiilink_busy());

		send_frame(fd, WL_MSG_DATA, payload, (uint32_t)strlen(payload));
		send_frame(fd, WL_MSG_END, "", 0);
		recv_frame_pumping(fd, &env, &rtype, rbuf, sizeof(rbuf), NULL);
		assert(rtype == WL_MSG_OK);
		assert(!wiilink_busy());
		close(fd);
		wiilink_host_set_link_down(false);
		pump(&env, 10, 1000);
	}

	/* 4. Remote REBOOT command protocol tests (unauth reject, bad arg reject, RESTART, MENU). */
	{
		/* 4a. Unauthenticated REBOOT must fail and never arm reboot. */
		int fd = connect_loopback(wiilink_host_tcp_port());
		send_frame(fd, WL_MSG_CMD, "REBOOT", 6);
		uint8_t rtype = 0;
		char rbuf[256];
		recv_frame_pumping(fd, &env, &rtype, rbuf, sizeof(rbuf), NULL);
		assert(rtype == WL_MSG_ERR);
		assert(strstr(rbuf, "AUTH") != NULL);
		close(fd);
		pump(&env, 10, 1000);
		char act_arg[64];
		assert(wiilink_take_action(act_arg, sizeof(act_arg)) == WL_ACT_NONE);
	}
	{
		/* 4b. Invalid REBOOT argument returns BAD_ARG and never arms reboot. */
		int fd = connect_and_auth(&env);
		send_frame(fd, WL_MSG_CMD, "REBOOT BOGUS", 12);
		uint8_t rtype = 0;
		char rbuf[256];
		recv_frame_pumping(fd, &env, &rtype, rbuf, sizeof(rbuf), NULL);
		assert(rtype == WL_MSG_ERR);
		assert(strstr(rbuf, "BAD_ARG") != NULL);
		close(fd);
		pump(&env, 10, 1000);
		char act_arg[64];
		assert(wiilink_take_action(act_arg, sizeof(act_arg)) == WL_ACT_NONE);
	}
	{
		/* 4c. Authenticated REBOOT (default restart) flushes OK then queues WL_ACT_REBOOT "restart". */
		int fd = connect_and_auth(&env);
		send_frame(fd, WL_MSG_CMD, "REBOOT", 6);
		uint8_t rtype = 0;
		char rbuf[256];
		recv_frame_pumping(fd, &env, &rtype, rbuf, sizeof(rbuf), NULL);
		assert(rtype == WL_MSG_OK);
		assert(strstr(rbuf, "\"rebooting\":true") != NULL);
		assert(strstr(rbuf, "\"mode\":\"restart\"") != NULL);
		pump(&env, 10, 1000);
		assert(wiilink_host_client_fd() < 0);
		close(fd);
		char act_arg[64];
		assert(wiilink_take_action(act_arg, sizeof(act_arg)) == WL_ACT_REBOOT);
		assert(strcmp(act_arg, "restart") == 0);
		assert(wiilink_take_action(act_arg, sizeof(act_arg)) == WL_ACT_NONE);
	}
	{
		/* 4d. Authenticated REBOOT MENU flushes OK then queues WL_ACT_REBOOT "menu". */
		int fd = connect_and_auth(&env);
		send_frame(fd, WL_MSG_CMD, "REBOOT MENU", 11);
		uint8_t rtype = 0;
		char rbuf[256];
		recv_frame_pumping(fd, &env, &rtype, rbuf, sizeof(rbuf), NULL);
		assert(rtype == WL_MSG_OK);
		assert(strstr(rbuf, "\"rebooting\":true") != NULL);
		assert(strstr(rbuf, "\"mode\":\"menu\"") != NULL);
		pump(&env, 10, 1000);
		assert(wiilink_host_client_fd() < 0);
		close(fd);
		char act_arg[64];
		assert(wiilink_take_action(act_arg, sizeof(act_arg)) == WL_ACT_REBOOT);
		assert(strcmp(act_arg, "menu") == 0);
	}

	wiilink_shutdown();
	assert(sd_pause_calls >= 1 && sd_resume_calls == sd_pause_calls);
	puts("WiiLink reconnect watchdog (bounded backoff, idle/SD-safe) and remote REBOOT passed");
	return 0;
}
