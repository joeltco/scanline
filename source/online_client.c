#include "online_client.h"
#include "ed25519.h"
#include <ctype.h>
#include <errno.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#ifdef ONLINE_CLIENT_STANDALONE
#include "anchors.h"
const br_x509_trust_anchor *scanline_trust_anchors(size_t *count_out)
{
    if (count_out) *count_out = sizeof roots / sizeof *roots;
    return roots;
}
#endif

#define ONLINE_REQ_MAX   2048
#define ONLINE_RESP_MAX  16384
#define ONLINE_LINE_MAX  1024

static br_ssl_client_context g_tls_client;
static br_x509_minimal_context g_tls_x509;
static unsigned char g_tls_io[BR_SSL_BUFSIZE_BIDI];
static char g_req_buf[ONLINE_REQ_MAX];
static char g_resp_buf[ONLINE_RESP_MAX];
static char g_hdr_line[ONLINE_LINE_MAX];

typedef struct {
    int sock;
    uint64_t deadline_ms;
} net_io_ctx_t;

static uint64_t now_ms(void)
{
    return (uint64_t)ticks_to_millisecs(gettime());
}

static int sock_wait(net_io_ctx_t *io, short ev)
{
    for (;;) {
        uint64_t t = now_ms();
        if (t >= io->deadline_ms) return 0;
        int rem = (int)(io->deadline_ms - t);
        if (rem > 250) rem = 250;
        struct pollsd p = { io->sock, ev, 0 };
        int n = net_poll(&p, 1, rem);
        if (n < 0) return 0;
        if (n > 0) {
            if (p.revents & (POLLERR | POLLNVAL)) return 0;
            if (ev == POLLOUT) return (p.revents & POLLOUT) && !(p.revents & POLLHUP);
            return (p.revents & (ev | POLLHUP)) != 0;
        }
    }
}

/* Returns 1 if connected, 0 on timeout, -1 on socket/refusal error. */
static int sock_wait_connect(net_io_ctx_t *io)
{
    for (;;) {
        uint64_t t = now_ms();
        if (t >= io->deadline_ms) return 0;
        int rem = (int)(io->deadline_ms - t);
        if (rem > 250) rem = 250;
        struct pollsd p = { io->sock, POLLOUT, 0 };
        int n = net_poll(&p, 1, rem);
        if (n < 0) return -1;
        if (n > 0) {
            if (p.revents & (POLLERR | POLLHUP | POLLNVAL)) return -1;
            if (p.revents & POLLOUT) return 1;
        }
    }
}

static int sock_xfer(net_io_ctx_t *io, void *buf, size_t len, bool is_send)
{
    while (sock_wait(io, is_send ? POLLOUT : POLLIN)) {
        int r = is_send ? net_send(io->sock, buf, len, 0)
                        : net_recv(io->sock, buf, len, 0);
        if (r == -EAGAIN || r == -EINTR) continue;
#ifndef HW_RVL
        if (r < 0 && (errno == EAGAIN || errno == EINTR || errno == EWOULDBLOCK)) continue;
#endif
        return r > 0 ? r : -1;
    }
    return -1;
}

static int tls_read_cb(void *ctx, unsigned char *buf, size_t len)
{
    return sock_xfer((net_io_ctx_t *)ctx, buf, len, false);
}

static int tls_write_cb(void *ctx, const unsigned char *buf, size_t len)
{
    return sock_xfer((net_io_ctx_t *)ctx, (void *)buf, len, true);
}

static bool write_all_raw(net_io_ctx_t *io, const void *buf, size_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t sent = 0;
    while (sent < len) {
        int r = sock_xfer(io, (void *)(p + sent), len - sent, true);
        if (r <= 0) return false;
        sent += (size_t)r;
    }
    return true;
}

static bool read_all_raw(net_io_ctx_t *io, void *buf, size_t len)
{
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < len) {
        int r = sock_xfer(io, p + got, len - got, false);
        if (r <= 0) return false;
        got += (size_t)r;
    }
    return true;
}

static bool read_line_raw(net_io_ctx_t *io, char *out, size_t cap)
{
    for (size_t i = 0; i + 1 < cap; i++) {
        uint8_t ch = 0;
        if (!read_all_raw(io, &ch, 1) || ch == 0) return false;
        out[i] = (char)ch;
        if (ch == '\n') {
            if (i == 0 || out[i - 1] != '\r') return false;
            out[i - 1] = 0;
            return true;
        }
    }
    return false;
}

static bool read_line_tls(br_sslio_context *tls, char *out, size_t cap)
{
    for (size_t i = 0; i + 1 < cap; i++) {
        unsigned char ch = 0;
        if (br_sslio_read_all(tls, &ch, 1) < 0 || ch == 0) return false;
        out[i] = (char)ch;
        if (ch == '\n') {
            if (i == 0 || out[i - 1] != '\r') return false;
            out[i - 1] = 0;
            return true;
        }
    }
    return false;
}

static bool parse_ipv4_literal(const char *s, uint8_t ip[4])
{
    if (!s || !*s) return false;
    unsigned oct[4];
    int idx = 0;
    const char *p = s;
    while (idx < 4) {
        if (!isdigit((unsigned char)*p)) return false;
        unsigned v = 0;
        int digits = 0;
        while (isdigit((unsigned char)*p)) {
            v = v * 10u + (unsigned)(*p++ - '0');
            if (++digits > 3 || v > 255u) return false;
        }
        oct[idx++] = v;
        if (idx < 4) {
            if (*p++ != '.') return false;
        } else if (*p != 0) {
            return false;
        }
    }
    for (int i = 0; i < 4; i++) ip[i] = (uint8_t)oct[i];
    return true;
}

bool online_client_resolve_ipv4(const char *host, char *out, size_t out_cap)
{
    if (!host || !*host || !out || out_cap < 16) return false;
    uint8_t ip[4];
    if (parse_ipv4_literal(host, ip)) {
        snprintf(out, out_cap, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
        return true;
    }
    if (!strcmp(host, "localhost")) {
        snprintf(out, out_cap, "127.0.0.1");
        return true;
    }
    struct hostent *h = net_gethostbyname(host);
    if (!h || h->h_length != 4 || !h->h_addr_list || !h->h_addr_list[0])
        return false;
    const uint8_t *b = (const uint8_t *)h->h_addr_list[0];
    snprintf(out, out_cap, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
    return true;
}

bool online_client_init(online_client_t *c, const char *server_url)
{
    if (!c || !server_url) return false;
    memset(c, 0, sizeof *c);
    c->timeout_ms = ONLINE_DEFAULT_TIMEOUT_MS;

    const char *p = NULL;
    if (!strncmp(server_url, "https://", 8)) {
        c->use_tls = true;
        c->port = 443;
        p = server_url + 8;
    } else if (!strncmp(server_url, "http://", 7)) {
        c->use_tls = false;
        c->port = 80;
        p = server_url + 7;
    } else {
        return false;
    }
    if (!*p || strpbrk(p, " \t\r\n")) return false;

    const char *slash = strchr(p, '/');
    const char *host_end = slash ? slash : p + strlen(p);
    const char *colon = NULL;
    for (const char *q = p; q < host_end; q++) {
        if (*q == ':') { colon = q; break; }
    }
    size_t hlen = (size_t)((colon ? colon : host_end) - p);
    if (hlen == 0 || hlen >= sizeof c->host) return false;
    memcpy(c->host, p, hlen);
    c->host[hlen] = 0;

    if (colon) {
        unsigned long port = strtoul(colon + 1, NULL, 10);
        if (port == 0 || port > 65535) return false;
        c->port = (uint16_t)port;
    }

    if (slash) {
        size_t blen = strlen(slash);
        while (blen > 0 && slash[blen - 1] == '/') blen--;
        if (blen >= sizeof c->base_path) return false;
        memcpy(c->base_path, slash, blen);
        c->base_path[blen] = 0;
    }
    return true;
}

bool online_client_net_up(online_client_t *c, int timeout_ms)
{
    if (!c) return false;
    if (c->net_started) return true;
    int rc = net_init_async(NULL, NULL);
    if (rc < 0 && rc != -EBUSY) {
        snprintf(c->last_error_code, sizeof c->last_error_code, "net_init");
        snprintf(c->last_error_msg, sizeof c->last_error_msg, "NETWORK INIT FAILED");
        return false;
    }
    uint64_t end = now_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 8000);
    while (net_get_status() == -EBUSY && now_ms() < end) {
        usleep(50000);
    }
    if (net_get_status() != 0 || !net_gethostip()) {
        snprintf(c->last_error_code, sizeof c->last_error_code, "no_network");
        snprintf(c->last_error_msg, sizeof c->last_error_msg, "NO WI-FI OR ETHERNET");
        net_deinit();
        return false;
    }
    c->net_started = true;
    return true;
}

void online_client_net_down(online_client_t *c)
{
    if (!c) return;
    if (c->net_started) {
        net_deinit();
        c->net_started = false;
    }
}

/* --------------------- Compact JSON parsing & escaping --------------------- */

static void json_escape_append(char *dst, size_t cap, size_t *pos, const char *s)
{
    if (!s) return;
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\') {
            if (*pos + 2 >= cap) return;
            dst[(*pos)++] = '\\';
            dst[(*pos)++] = (char)ch;
        } else if (ch >= 0x20 && ch < 0x7f) {
            if (*pos + 1 >= cap) return;
            dst[(*pos)++] = (char)ch;
        }
    }
    dst[*pos] = 0;
}

static const char *skip_ws(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    return p;
}

/* Skip any single JSON value starting at p, returning pointer right after it. */
static const char *json_skip_value(const char *p, const char *end)
{
    p = skip_ws(p, end);
    if (p >= end) return end;
    if (*p == '"') {
        p++;
        while (p < end) {
            if (*p == '\\' && p + 1 < end) p += 2;
            else if (*p == '"') return p + 1;
            else p++;
        }
        return end;
    }
    if (*p == '{' || *p == '[') {
        char open = *p, close = (open == '{') ? '}' : ']';
        int depth = 0;
        bool in_str = false;
        while (p < end) {
            if (in_str) {
                if (*p == '\\' && p + 1 < end) { p += 2; continue; }
                if (*p == '"') in_str = false;
            } else {
                if (*p == '"') in_str = true;
                else if (*p == open) depth++;
                else if (*p == close) {
                    if (--depth == 0) return p + 1;
                }
            }
            p++;
        }
        return end;
    }
    while (p < end && *p != ',' && *p != '}' && *p != ']' &&
           *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
    return p;
}

/* Find top-level key inside a JSON object slice [obj, obj_end). */
static bool json_find_key(const char *obj, const char *obj_end, const char *key,
                          const char **val_start, const char **val_end)
{
    const char *p = skip_ws(obj, obj_end);
    if (p >= obj_end || *p != '{') return false;
    p++;
    size_t klen = strlen(key);
    while (p < obj_end) {
        p = skip_ws(p, obj_end);
        if (p >= obj_end || *p == '}') return false;
        if (*p == ',') { p++; continue; }
        if (*p != '"') return false;
        const char *ks = p + 1;
        const char *ke = ks;
        while (ke < obj_end && *ke != '"') {
            if (*ke == '\\' && ke + 1 < obj_end) ke += 2;
            else ke++;
        }
        if (ke >= obj_end) return false;
        p = skip_ws(ke + 1, obj_end);
        if (p >= obj_end || *p != ':') return false;
        p = skip_ws(p + 1, obj_end);
        const char *ve = json_skip_value(p, obj_end);
        if ((size_t)(ke - ks) == klen && !memcmp(ks, key, klen)) {
            *val_start = p;
            *val_end = ve;
            return true;
        }
        p = ve;
    }
    return false;
}

static bool json_decode_string(const char *vs, const char *ve, char *out, size_t cap)
{
    if (!out || cap == 0) return false;
    out[0] = 0;
    if (vs >= ve || *vs != '"') return false;
    const char *p = vs + 1;
    size_t n = 0;
    while (p < ve && *p != '"') {
        char ch = *p++;
        if (ch == '\\' && p < ve) {
            char esc = *p++;
            if (esc == '"' || esc == '\\' || esc == '/') ch = esc;
            else if (esc == 'n') ch = '\n';
            else if (esc == 't') ch = '\t';
            else if (esc == 'u' && p + 4 <= ve) {
                /* Skip BMP escape cleanly */
                p += 4;
                ch = '?';
            } else ch = esc;
        }
        if (n + 1 < cap) out[n++] = ch;
    }
    out[n] = 0;
    return true;
}

static bool json_get_str(const char *obj, const char *end, const char *key,
                         char *out, size_t cap)
{
    const char *vs, *ve;
    if (!json_find_key(obj, end, key, &vs, &ve)) return false;
    return json_decode_string(vs, ve, out, cap);
}

static bool json_get_u32(const char *obj, const char *end, const char *key, uint32_t *out)
{
    const char *vs, *ve;
    if (!json_find_key(obj, end, key, &vs, &ve)) return false;
    if (vs >= ve || !isdigit((unsigned char)*vs)) return false;
    uint32_t v = 0;
    for (const char *p = vs; p < ve && isdigit((unsigned char)*p); p++)
        v = v * 10u + (uint32_t)(*p - '0');
    *out = v;
    return true;
}

static bool json_get_int(const char *obj, const char *end, const char *key, int *out)
{
    const char *vs, *ve;
    if (!json_find_key(obj, end, key, &vs, &ve)) return false;
    if (vs >= ve) return false;
    int sign = 1;
    const char *p = vs;
    if (*p == '-') { sign = -1; p++; }
    if (p >= ve || !isdigit((unsigned char)*p)) return false;
    int v = 0;
    while (p < ve && isdigit((unsigned char)*p)) v = v * 10 + (*p++ - '0');
    *out = v * sign;
    return true;
}

static bool json_get_bool(const char *obj, const char *end, const char *key, bool *out)
{
    const char *vs, *ve;
    if (!json_find_key(obj, end, key, &vs, &ve)) return false;
    if (ve - vs >= 4 && !memcmp(vs, "true", 4)) { *out = true; return true; }
    if (ve - vs >= 5 && !memcmp(vs, "false", 5)) { *out = false; return true; }
    return false;
}

/* --------------------- Core HTTP / HTTPS Request Runner -------------------- */

static const char *g_bearer_override = NULL;

static bool do_http_ex(online_client_t *c, const char *method, const char *path,
                       const void *req_body, size_t req_body_len,
                       const char *content_type, const char *accept_hdr,
                       bool send_auth,
                       uint8_t *resp_buf, size_t resp_cap, size_t *body_len_out)
{
    c->last_status = 0;
    c->last_error_code[0] = 0;
    c->last_error_msg[0] = 0;
    if (body_len_out) *body_len_out = 0;

    if (!c->net_started && !online_client_net_up(c, c->timeout_ms))
        return false;

    uint8_t ip[4];
    if (!parse_ipv4_literal(c->host, ip)) {
        if (!strcmp(c->host, "localhost")) {
            ip[0] = 127; ip[1] = 0; ip[2] = 0; ip[3] = 1;
        } else {
            struct hostent *h = net_gethostbyname(c->host);
            if (!h || h->h_length != 4 || !h->h_addr_list || !h->h_addr_list[0]) {
                snprintf(c->last_error_code, sizeof c->last_error_code, "dns_failed");
                snprintf(c->last_error_msg, sizeof c->last_error_msg, "DNS LOOKUP FAILED");
                return false;
            }
            memcpy(ip, h->h_addr_list[0], 4);
        }
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
#ifdef HW_RVL
    addr.sin_len = sizeof addr;
#endif
    addr.sin_family = AF_INET;
    addr.sin_port = htons(c->port);
    memcpy(&addr.sin_addr, ip, 4);

    uint64_t t_start = now_ms();
    net_io_ctx_t io = {
        .sock = net_socket(AF_INET, SOCK_STREAM, 0),
        .deadline_ms = t_start + (uint64_t)(c->timeout_ms > 0 ? c->timeout_ms : ONLINE_DEFAULT_TIMEOUT_MS),
    };
    if (io.sock < 0) {
        snprintf(c->last_error_code, sizeof c->last_error_code, "sock_failed");
        snprintf(c->last_error_msg, sizeof c->last_error_msg, "SOCKET OPEN FAILED");
        return false;
    }

    int one = 1;
    if (net_ioctl(io.sock, FIONBIO, &one) < 0) {
        net_close(io.sock);
        snprintf(c->last_error_code, sizeof c->last_error_code, "ioctl_failed");
        snprintf(c->last_error_msg, sizeof c->last_error_msg, "SOCKET CONFIG FAILED");
        return false;
    }

    int rc = net_connect(io.sock, (struct sockaddr *)&addr, sizeof addr);
#ifndef HW_RVL
    if (rc < 0 && rc != -EINPROGRESS && rc != -EALREADY && rc != -EAGAIN && rc != -EISCONN &&
        errno != EINPROGRESS && errno != EALREADY && errno != EAGAIN && errno != EISCONN) {
#else
    if (rc < 0 && rc != -EINPROGRESS && rc != -EALREADY && rc != -EAGAIN && rc != -EISCONN) {
#endif
        net_close(io.sock);
        snprintf(c->last_error_code, sizeof c->last_error_code, "connect_failed");
        snprintf(c->last_error_msg, sizeof c->last_error_msg, "SERVER UNREACHABLE");
        return false;
    }
    if (rc < 0 && rc != -EISCONN) {
        int cw = sock_wait_connect(&io);
        if (cw <= 0) {
            net_close(io.sock);
            snprintf(c->last_error_code, sizeof c->last_error_code,
                     cw < 0 ? "connect_refused" : "timeout");
            snprintf(c->last_error_msg, sizeof c->last_error_msg,
                     cw < 0 ? "CONNECTION REFUSED" : "CONNECTION TIMED OUT");
            return false;
        }
    }

    char host_hdr[112];
    if ((c->use_tls && c->port == 443) || (!c->use_tls && c->port == 80))
        snprintf(host_hdr, sizeof host_hdr, "%s", c->host);
    else
        snprintf(host_hdr, sizeof host_hdr, "%s:%u", c->host, (unsigned)c->port);

    int hdr_len;
    const char *tok = g_bearer_override ? g_bearer_override : (send_auth && c->access_token[0] ? c->access_token : NULL);
    if (tok && tok[0]) {
        hdr_len = snprintf(g_req_buf, sizeof g_req_buf,
            "%s %s%s HTTP/1.1\r\n"
            "Host: %s\r\n"
            "User-Agent: ScanlineOnline/0.1\r\n"
            "Authorization: Bearer %s\r\n"
            "Accept: %s\r\n"
            "Content-Type: %s\r\n"
            "Content-Length: %u\r\n"
            "Connection: close\r\n\r\n",
            method, c->base_path, path, host_hdr, tok,
            accept_hdr, content_type, (unsigned)req_body_len);
    } else {
        hdr_len = snprintf(g_req_buf, sizeof g_req_buf,
            "%s %s%s HTTP/1.1\r\n"
            "Host: %s\r\n"
            "User-Agent: ScanlineOnline/0.1\r\n"
            "Accept: %s\r\n"
            "Content-Type: %s\r\n"
            "Content-Length: %u\r\n"
            "Connection: close\r\n\r\n",
            method, c->base_path, path, host_hdr,
            accept_hdr, content_type, (unsigned)req_body_len);
    }
    if (hdr_len <= 0 || (size_t)hdr_len >= sizeof g_req_buf) {
        net_close(io.sock);
        snprintf(c->last_error_code, sizeof c->last_error_code, "req_too_large");
        snprintf(c->last_error_msg, sizeof c->last_error_msg, "REQUEST TOO LARGE");
        return false;
    }

    bool ok = false;
    size_t content_len = 0;
    bool has_cl = false;

    if (c->use_tls) {
        const br_x509_trust_anchor *ta = c->trust_anchors;
        size_t ta_cnt = c->trust_anchor_count;
        if (!ta || ta_cnt == 0) ta = scanline_trust_anchors(&ta_cnt);

        br_ssl_client_init_full(&g_tls_client, &g_tls_x509, ta, ta_cnt);
        time_t t = time(NULL);
        if (t >= 1704067200) {
            br_x509_minimal_set_time(&g_tls_x509, (uint32_t)(719528 + t / 86400),
                                     (uint32_t)(t % 86400));
        }
        br_ssl_engine_set_versions(&g_tls_client.eng, BR_TLS12, BR_TLS12);
        br_ssl_engine_set_buffer(&g_tls_client.eng, g_tls_io, sizeof g_tls_io, 1);
        for (int i = 0; i < 16; i++) {
            uint64_t tick = gettime();
            br_ssl_engine_inject_entropy(&g_tls_client.eng, &tick, sizeof tick);
        }
        if (br_ssl_client_reset(&g_tls_client, c->host, 0)) {
            br_sslio_context tls;
            br_sslio_init(&tls, &g_tls_client.eng, tls_read_cb, &io, tls_write_cb, &io);
            bool sent_ok = (br_sslio_write_all(&tls, g_req_buf, (size_t)hdr_len) == 0);
            if (sent_ok && req_body_len > 0 && req_body)
                sent_ok = (br_sslio_write_all(&tls, req_body, req_body_len) == 0);
            if (sent_ok &&
                br_sslio_flush(&tls) == 0 &&
                read_line_tls(&tls, g_hdr_line, sizeof g_hdr_line) &&
                !strncmp(g_hdr_line, "HTTP/1.", 7)) {
                c->last_status = atoi(g_hdr_line + 9);
                bool hdr_ok = true;
                for (int i = 0; i < 64; i++) {
                    if (!read_line_tls(&tls, g_hdr_line, sizeof g_hdr_line)) {
                        hdr_ok = false; break;
                    }
                    if (!g_hdr_line[0]) break;
                    if (!strncasecmp(g_hdr_line, "Transfer-Encoding:", 18)) {
                        hdr_ok = false; break;
                    }
                    if (!strncasecmp(g_hdr_line, "Content-Length:", 15)) {
                        unsigned long cl = strtoul(g_hdr_line + 15, NULL, 10);
                        if (cl > resp_cap) {
                            snprintf(c->last_error_code, sizeof c->last_error_code, "resp_too_large");
                            snprintf(c->last_error_msg, sizeof c->last_error_msg, "PAYLOAD TOO LARGE");
                            hdr_ok = false; break;
                        }
                        content_len = (size_t)cl;
                        has_cl = true;
                    }
                }
                if (hdr_ok && has_cl) {
                    if (content_len == 0 || br_sslio_read_all(&tls, resp_buf, content_len) == 0) {
                        ok = true;
                    }
                }
            }
        }
    } else {
        bool sent_ok = write_all_raw(&io, g_req_buf, (size_t)hdr_len);
        if (sent_ok && req_body_len > 0 && req_body)
            sent_ok = write_all_raw(&io, req_body, req_body_len);
        if (sent_ok &&
            read_line_raw(&io, g_hdr_line, sizeof g_hdr_line) &&
            !strncmp(g_hdr_line, "HTTP/1.", 7)) {
            c->last_status = atoi(g_hdr_line + 9);
            bool hdr_ok = true;
            for (int i = 0; i < 64; i++) {
                if (!read_line_raw(&io, g_hdr_line, sizeof g_hdr_line)) {
                    hdr_ok = false; break;
                }
                if (!g_hdr_line[0]) break;
                if (!strncasecmp(g_hdr_line, "Transfer-Encoding:", 18)) {
                    hdr_ok = false; break;
                }
                if (!strncasecmp(g_hdr_line, "Content-Length:", 15)) {
                    unsigned long cl = strtoul(g_hdr_line + 15, NULL, 10);
                    if (cl > resp_cap) {
                        snprintf(c->last_error_code, sizeof c->last_error_code, "resp_too_large");
                        snprintf(c->last_error_msg, sizeof c->last_error_msg, "PAYLOAD TOO LARGE");
                        hdr_ok = false; break;
                    }
                    content_len = (size_t)cl;
                    has_cl = true;
                }
            }
            if (hdr_ok && has_cl) {
                if (content_len == 0 || read_all_raw(&io, resp_buf, content_len)) {
                    ok = true;
                }
            }
        }
    }

    net_close(io.sock);
    uint64_t t_end = now_ms();
    c->last_rtt_ms = (int)(t_end >= t_start ? (t_end - t_start) : 0);

    if (!ok) {
        if (!c->last_error_code[0]) {
            snprintf(c->last_error_code, sizeof c->last_error_code, "http_io");
            snprintf(c->last_error_msg, sizeof c->last_error_msg, "NETWORK I/O ERROR");
        }
        return false;
    }

    if (body_len_out) *body_len_out = content_len;
    if (c->last_status < 200 || c->last_status >= 300) {
        const char *rb = (const char *)resp_buf;
        json_get_str(rb, rb + content_len, "error",
                     c->last_error_code, sizeof c->last_error_code);
        json_get_str(rb, rb + content_len, "message",
                     c->last_error_msg, sizeof c->last_error_msg);
        if (!c->last_error_msg[0])
            snprintf(c->last_error_msg, sizeof c->last_error_msg, "HTTP %d", c->last_status);
        return false;
    }
    return true;
}

static bool do_http(online_client_t *c, const char *method, const char *path,
                    const char *json_body, bool send_auth, size_t *body_len_out)
{
    size_t blen = json_body ? strlen(json_body) : 0;
    size_t got = 0;
    bool ok = do_http_ex(c, method, path, json_body, blen,
                         "application/json", "application/json",
                         send_auth, (uint8_t *)g_resp_buf, sizeof g_resp_buf - 1, &got);
    g_resp_buf[got < sizeof g_resp_buf ? got : sizeof g_resp_buf - 1] = 0;
    if (body_len_out) *body_len_out = got;
    return ok;
}

/* --------------------- Protocol Object Decoders ---------------------------- */

static void parse_profile_obj(const char *obj, const char *end, online_profile_t *p)
{
    char tmp[32];
    if (json_get_str(obj, end, "player_id", tmp, sizeof tmp))
        snprintf(p->player_id, sizeof p->player_id, "%.19s", tmp);
    if (json_get_str(obj, end, "tag", tmp, sizeof tmp))
        snprintf(p->tag, sizeof p->tag, "%.15s", tmp);
    if (json_get_str(obj, end, "discriminator", tmp, sizeof tmp))
        snprintf(p->discriminator, sizeof p->discriminator, "%.7s", tmp);
    if (json_get_str(obj, end, "color", tmp, sizeof tmp))
        p->color = online_color_from_name(tmp);
    if (json_get_str(obj, end, "icon", tmp, sizeof tmp))
        p->icon = online_icon_from_name(tmp);
    if (json_get_str(obj, end, "region", tmp, sizeof tmp))
        p->region = online_region_from_code(tmp);
    bool ps = false;
    if (json_get_bool(obj, end, "profile_set", &ps))
        p->profile_set = ps;
    online_profile_rebuild_handle(p);
}

static void parse_patch_meta_obj(const char *parent, const char *parent_end,
                                 online_patch_meta_t *out)
{
    memset(out, 0, sizeof *out);
    const char *ps, *pe;
    if (!json_find_key(parent, parent_end, "patch", &ps, &pe) || ps >= pe || *ps != '{')
        return;
    out->present = true;
    json_get_str(ps, pe, "name", out->name, sizeof out->name);
    json_get_str(ps, pe, "format", out->format, sizeof out->format);
    json_get_u32(ps, pe, "size", &out->size);
    json_get_str(ps, pe, "sha256", out->sha256, sizeof out->sha256);
    json_get_bool(ps, pe, "available", &out->available);
}

static void parse_room_detail_obj(const char *obj, const char *end, online_room_detail_t *out)
{
    memset(out, 0, sizeof *out);
    json_get_str(obj, end, "id", out->id, sizeof out->id);
    json_get_str(obj, end, "code", out->code, sizeof out->code);
    json_get_str(obj, end, "visibility", out->visibility, sizeof out->visibility);
    json_get_str(obj, end, "system", out->system, sizeof out->system);
    json_get_str(obj, end, "engine", out->engine, sizeof out->engine);
    json_get_str(obj, end, "orientation", out->orientation, sizeof out->orientation);
    if (!out->orientation[0])
        snprintf(out->orientation, sizeof out->orientation, "%s",
                 !strcasecmp(out->system, "tate") ? "tate" : "horizontal");
    json_get_str(obj, end, "bios_name", out->bios_name, sizeof out->bios_name);
    json_get_str(obj, end, "bios_sha256", out->bios_sha256, sizeof out->bios_sha256);
    json_get_int(obj, end, "input_bytes", &out->input_bytes);
    json_get_str(obj, end, "title", out->title, sizeof out->title);
    json_get_str(obj, end, "rom_sha256", out->rom_sha256, sizeof out->rom_sha256);
    json_get_str(obj, end, "base_rom_sha256", out->base_rom_sha256, sizeof out->base_rom_sha256);
    json_get_bool(obj, end, "is_modded", &out->is_modded);
    parse_patch_meta_obj(obj, end, &out->patch);
    json_get_str(obj, end, "region", out->region, sizeof out->region);
    json_get_str(obj, end, "video_timing", out->video_timing, sizeof out->video_timing);
    json_get_str(obj, end, "mode", out->mode, sizeof out->mode);
    json_get_int(obj, end, "delay", &out->delay);
    json_get_str(obj, end, "seed", out->seed, sizeof out->seed);
    json_get_str(obj, end, "state", out->state, sizeof out->state);
    json_get_int(obj, end, "max_players", &out->max_players);

    const char *ps, *pe;
    if (json_find_key(obj, end, "players", &ps, &pe) && ps < pe && *ps == '[') {
        const char *q = ps + 1;
        while (q < pe && out->player_count < ONLINE_MAX_PLAYERS) {
            q = skip_ws(q, pe);
            if (q >= pe || *q == ']') break;
            if (*q == ',') { q++; continue; }
            const char *qe = json_skip_value(q, pe);
            if (*q == '{') {
                online_room_player_t *pl = &out->players[out->player_count++];
                memset(pl, 0, sizeof *pl);
                char tmp[24];
                json_get_int(q, qe, "slot", &pl->slot);
                json_get_str(q, qe, "seat", pl->seat, sizeof pl->seat);
                json_get_str(q, qe, "player_id", pl->player_id, sizeof pl->player_id);
                json_get_str(q, qe, "handle", pl->handle, sizeof pl->handle);
                json_get_str(q, qe, "tag", pl->tag, sizeof pl->tag);
                json_get_str(q, qe, "discriminator", pl->discriminator, sizeof pl->discriminator);
                if (json_get_str(q, qe, "color", tmp, sizeof tmp))
                    pl->color = online_color_from_name(tmp);
                if (json_get_str(q, qe, "icon", tmp, sizeof tmp))
                    pl->icon = online_icon_from_name(tmp);
                if (json_get_str(q, qe, "region", tmp, sizeof tmp))
                    pl->region = online_region_from_code(tmp);
                json_get_bool(q, qe, "ready", &pl->ready);
                json_get_bool(q, qe, "is_host", &pl->is_host);
                pl->base_rom_verified = true;
                pl->patch_synced = true;
                json_get_bool(q, qe, "base_rom_verified", &pl->base_rom_verified);
                json_get_bool(q, qe, "patch_synced", &pl->patch_synced);
            }
            q = qe;
        }
    }

    const char *ls, *le;
    if (json_find_key(obj, end, "launch", &ls, &le) && ls < le && *ls == '{') {
        out->has_launch = true;
        online_launch_t *ln = &out->launch;
        memset(ln, 0, sizeof *ln);
        uint32_t port = 0;
        json_get_u32(ls, le, "session_id", &ln->session_id);
        json_get_str(ls, le, "udp_token", ln->udp_token, sizeof ln->udp_token);
        json_get_int(ls, le, "slot", &ln->slot);
        json_get_str(ls, le, "role", ln->role, sizeof ln->role);
        json_get_str(ls, le, "seed", ln->seed, sizeof ln->seed);
        json_get_str(ls, le, "rom_sha256", ln->rom_sha256, sizeof ln->rom_sha256);
        json_get_str(ls, le, "base_rom_sha256", ln->base_rom_sha256, sizeof ln->base_rom_sha256);
        json_get_bool(ls, le, "is_modded", &ln->is_modded);
        if (out->patch.present) {
            snprintf(ln->patch_name, sizeof ln->patch_name, "%s", out->patch.name);
            snprintf(ln->patch_format, sizeof ln->patch_format, "%s", out->patch.format);
            snprintf(ln->patch_sha256, sizeof ln->patch_sha256, "%s", out->patch.sha256);
        }
        json_get_str(ls, le, "system", ln->system, sizeof ln->system);
        json_get_str(ls, le, "engine", ln->engine, sizeof ln->engine);
        json_get_str(ls, le, "orientation", ln->orientation, sizeof ln->orientation);
        if (!ln->orientation[0])
            snprintf(ln->orientation, sizeof ln->orientation, "%s",
                     !strcasecmp(ln->system, "tate") ? "tate" : "horizontal");
        json_get_str(ls, le, "bios_name", ln->bios_name, sizeof ln->bios_name);
        json_get_str(ls, le, "bios_sha256", ln->bios_sha256, sizeof ln->bios_sha256);
        json_get_int(ls, le, "input_bytes", &ln->input_bytes);
        if (ln->input_bytes <= 0)
            ln->input_bytes = (!strcasecmp(ln->system, "snes") ||
                               !strcasecmp(ln->system, "genesis") ||
                               !strcasecmp(ln->system, "arcade") ||
                               !strcasecmp(ln->system, "tate")) ? 2 : 1;
        json_get_str(ls, le, "video_timing", ln->video_timing, sizeof ln->video_timing);
        json_get_int(ls, le, "delay", &ln->delay);
        json_get_str(ls, le, "mode", ln->mode, sizeof ln->mode);
        json_get_str(ls, le, "relay_host", ln->relay_host, sizeof ln->relay_host);
        if (json_get_u32(ls, le, "relay_udp_port", &port))
            ln->relay_udp_port = (uint16_t)port;
        snprintf(ln->room_code, sizeof ln->room_code, "%s", out->code);
        snprintf(ln->title, sizeof ln->title, "%s", out->title);
        for (int i = 0; i < out->player_count; i++) {
            if (out->players[i].slot != ln->slot) {
                snprintf(ln->peer_handle, sizeof ln->peer_handle, "%s", out->players[i].handle);
                break;
            }
        }
    }
}

/* ------------------------- Public Protocol Methods ------------------------- */

bool online_client_health(online_client_t *c, online_health_t *out)
{
    if (!c || !out) return false;
    memset(out, 0, sizeof *out);
    size_t blen = 0;
    if (!do_http(c, "GET", "/v1/health", NULL, false, &blen)) return false;
    const char *end = g_resp_buf + blen;
    json_get_bool(g_resp_buf, end, "ok", &out->ok);
    json_get_str(g_resp_buf, end, "relay_host", out->relay_host, sizeof out->relay_host);
    uint32_t port = 0;
    if (json_get_u32(g_resp_buf, end, "relay_udp_port", &port))
        out->relay_udp_port = (uint16_t)port;
    json_get_int(g_resp_buf, end, "active_rooms", &out->active_rooms);
    json_get_int(g_resp_buf, end, "active_sessions", &out->active_sessions);
    out->rtt_ms = c->last_rtt_ms;
    return out->ok;
}

bool online_client_auth(online_client_t *c, const online_identity_t *id,
                        online_profile_t *profile_inout)
{
    if (!c || !id || !id->key_loaded) return false;
    char body[512];
    snprintf(body, sizeof body, "{\"pubkey\":\"%s\"}", id->pub_hex);
    size_t blen = 0;
    if (!do_http(c, "POST", "/v1/auth/challenge", body, false, &blen)) return false;

    char challenge[128] = {0}, prefix[48] = "SCANLINE-AUTH-V1:";
    const char *end = g_resp_buf + blen;
    if (!json_get_str(g_resp_buf, end, "challenge", challenge, sizeof challenge) || !challenge[0])
        return false;
    json_get_str(g_resp_buf, end, "prefix", prefix, sizeof prefix);

    char msg[192];
    int mlen = snprintf(msg, sizeof msg, "%s%s", prefix, challenge);
    if (mlen <= 0 || (size_t)mlen >= sizeof msg) return false;

    uint8_t sig[64];
    char sig_hex[129];
    ed25519_sign(sig, (const uint8_t *)msg, (size_t)mlen, id->seed, id->pub);
    online_hex_encode(sig, 64, sig_hex);

    snprintf(body, sizeof body,
             "{\"pubkey\":\"%s\",\"challenge\":\"%s\",\"signature\":\"%s\"}",
             id->pub_hex, challenge, sig_hex);
    blen = 0;
    if (!do_http(c, "POST", "/v1/auth/verify", body, false, &blen)) return false;
    end = g_resp_buf + blen;

    if (!json_get_str(g_resp_buf, end, "access_token", c->access_token, sizeof c->access_token) ||
        !c->access_token[0])
        return false;

    if (profile_inout) {
        const char *ps, *pe;
        if (json_find_key(g_resp_buf, end, "profile", &ps, &pe) && *ps == '{')
            parse_profile_obj(ps, pe, profile_inout);
    }
    return true;
}

bool online_client_get_profile(online_client_t *c, online_profile_t *profile_out)
{
    if (!c || !profile_out) return false;
    size_t blen = 0;
    if (!do_http(c, "GET", "/v1/profile", NULL, true, &blen)) return false;
    const char *ps, *pe;
    if (!json_find_key(g_resp_buf, g_resp_buf + blen, "profile", &ps, &pe) || *ps != '{')
        return false;
    parse_profile_obj(ps, pe, profile_out);
    return true;
}

bool online_client_put_profile(online_client_t *c, online_profile_t *profile_inout)
{
    if (!c || !profile_inout) return false;
    char body[256];
    size_t pos = 0;
    pos += (size_t)snprintf(body, sizeof body, "{\"tag\":\"");
    json_escape_append(body, sizeof body, &pos, profile_inout->tag);
    pos += (size_t)snprintf(body + pos, sizeof body - pos,
                            "\",\"color\":\"%s\",\"icon\":\"%s\",\"region\":\"%s\"}",
                            online_color_name(profile_inout->color),
                            online_icon_name(profile_inout->icon),
                            online_region_code(profile_inout->region));
    size_t blen = 0;
    if (!do_http(c, "PUT", "/v1/profile", body, true, &blen)) return false;
    const char *ps, *pe;
    if (json_find_key(g_resp_buf, g_resp_buf + blen, "profile", &ps, &pe) && *ps == '{')
        parse_profile_obj(ps, pe, profile_inout);
    return true;
}

bool online_client_heartbeat(online_client_t *c)
{
    if (!c) return false;
    size_t blen = 0;
    return do_http(c, "POST", "/v1/presence/heartbeat", "{}", true, &blen);
}

bool online_client_list_rooms_ex(online_client_t *c, const char *system,
                                 const char *filter,
                                 online_room_summary_t *out,
                                 int max_rooms, int *count_out)
{
    if (!c || !out || !count_out || max_rooms <= 0) return false;
    *count_out = 0;
    const char *sys = (system && (!strcmp(system, "nes") || !strcmp(system, "snes") ||
                                  !strcmp(system, "genesis") || !strcmp(system, "fds") ||
                                  !strcmp(system, "arcade") || !strcmp(system, "tate")))
                      ? system : "all";
    const char *flt = (filter && (!strcmp(filter, "classic") || !strcmp(filter, "modded")))
                      ? filter : "all";
    char path[96];
    snprintf(path, sizeof path, "/v1/rooms?system=%s&filter=%s&limit=20", sys, flt);
    size_t blen = 0;
    if (!do_http(c, "GET", path, NULL, true, &blen))
        return false;
    const char *as, *ae;
    if (!json_find_key(g_resp_buf, g_resp_buf + blen, "rooms", &as, &ae) || *as != '[')
        return false;

    const char *q = as + 1;
    while (q < ae && *count_out < max_rooms) {
        q = skip_ws(q, ae);
        if (q >= ae || *q == ']') break;
        if (*q == ',') { q++; continue; }
        const char *qe = json_skip_value(q, ae);
        if (*q == '{') {
            online_room_summary_t *r = &out[(*count_out)++];
            memset(r, 0, sizeof *r);
            json_get_str(q, qe, "id", r->id, sizeof r->id);
            json_get_str(q, qe, "code", r->code, sizeof r->code);
            json_get_str(q, qe, "visibility", r->visibility, sizeof r->visibility);
            json_get_str(q, qe, "system", r->system, sizeof r->system);
            json_get_str(q, qe, "engine", r->engine, sizeof r->engine);
            json_get_str(q, qe, "orientation", r->orientation, sizeof r->orientation);
            if (!r->orientation[0])
                snprintf(r->orientation, sizeof r->orientation, "%s",
                         !strcasecmp(r->system, "tate") ? "tate" : "horizontal");
            json_get_str(q, qe, "bios_name", r->bios_name, sizeof r->bios_name);
            json_get_str(q, qe, "bios_sha256", r->bios_sha256, sizeof r->bios_sha256);
            json_get_int(q, qe, "input_bytes", &r->input_bytes);
            if (r->input_bytes <= 0)
                r->input_bytes = (!strcasecmp(r->system, "snes") ||
                                  !strcasecmp(r->system, "genesis") ||
                                  !strcasecmp(r->system, "arcade") ||
                                  !strcasecmp(r->system, "tate")) ? 2 : 1;
            json_get_str(q, qe, "title", r->title, sizeof r->title);
            json_get_str(q, qe, "rom_sha256", r->rom_sha256, sizeof r->rom_sha256);
            json_get_str(q, qe, "base_rom_sha256", r->base_rom_sha256, sizeof r->base_rom_sha256);
            json_get_bool(q, qe, "is_modded", &r->is_modded);
            parse_patch_meta_obj(q, qe, &r->patch);
            json_get_str(q, qe, "region", r->region, sizeof r->region);
            json_get_str(q, qe, "video_timing", r->video_timing, sizeof r->video_timing);
            json_get_str(q, qe, "mode", r->mode, sizeof r->mode);
            json_get_int(q, qe, "delay", &r->delay);
            json_get_str(q, qe, "state", r->state, sizeof r->state);
            json_get_int(q, qe, "players", &r->players);
            json_get_int(q, qe, "max_players", &r->max_players);
            r->ping_ms = c->last_rtt_ms > 0 ? c->last_rtt_ms : 1;

            const char *hs, *he;
            if (json_find_key(q, qe, "host", &hs, &he) && *hs == '{') {
                char tmp[24];
                json_get_str(hs, he, "player_id", r->host_id, sizeof r->host_id);
                json_get_str(hs, he, "handle", r->host_handle, sizeof r->host_handle);
                const char *hash = strchr(r->host_handle, '#');
                if (hash && (size_t)(hash - r->host_handle) < sizeof r->host_tag) {
                    memcpy(r->host_tag, r->host_handle, (size_t)(hash - r->host_handle));
                    r->host_tag[hash - r->host_handle] = 0;
                } else {
                    snprintf(r->host_tag, sizeof r->host_tag, "%.15s", r->host_handle);
                }
                if (json_get_str(hs, he, "color", tmp, sizeof tmp))
                    r->host_color = online_color_from_name(tmp);
                if (json_get_str(hs, he, "icon", tmp, sizeof tmp))
                    r->host_icon = online_icon_from_name(tmp);
                if (json_get_str(hs, he, "region", tmp, sizeof tmp))
                    r->host_region = online_region_from_code(tmp);
            }
        }
        q = qe;
    }
    return true;
}

bool online_client_list_rooms_filtered(online_client_t *c, const char *filter,
                                       online_room_summary_t *out,
                                       int max_rooms, int *count_out)
{
    return online_client_list_rooms_ex(c, "all", filter, out, max_rooms, count_out);
}

bool online_client_list_rooms(online_client_t *c, online_room_summary_t *out,
                              int max_rooms, int *count_out)
{
    return online_client_list_rooms_ex(c, "all", "all", out, max_rooms, count_out);
}

bool online_client_create_room(online_client_t *c, const online_create_room_req_t *req,
                               online_room_detail_t *out)
{
    if (!c || !req || !out) return false;
    const char *sys = req->system[0] ? req->system : "nes";
    const char *eng = req->engine[0] ? req->engine
                      : (!strcasecmp(sys, "snes") ? "snes9xgx"
                        : (!strcasecmp(sys, "genesis") ? "genplus-gx"
                          : ((!strcasecmp(sys, "arcade") || !strcasecmp(sys, "tate"))
                             ? "fbalpha2012" : "fceugx")));
    const char *orient = req->orientation[0] ? req->orientation
                         : (!strcasecmp(sys, "tate") ? "tate" : "horizontal");
    char body[1024];
    size_t pos = 0;
    pos += (size_t)snprintf(body, sizeof body,
        "{\"visibility\":\"%s\",\"system\":\"%s\",\"engine\":\"%s\",\"orientation\":\"%s\",\"title\":\"",
        req->visibility[0] ? req->visibility : "public", sys, eng, orient);
    json_escape_append(body, sizeof body, &pos, req->title);
    pos += (size_t)snprintf(body + pos, sizeof body - pos,
        "\",\"rom_sha256\":\"%s\",\"region\":\"%s\",\"video_timing\":\"%s\","
        "\"mode\":\"%s\",\"delay\":%d",
        req->rom_sha256,
        req->region[0] ? req->region : "US-E",
        req->video_timing[0] ? req->video_timing : "ntsc",
        req->mode[0] ? req->mode : "lockstep",
        req->delay);
    if (req->bios_name[0]) {
        pos += (size_t)snprintf(body + pos, sizeof body - pos, ",\"bios_name\":\"");
        json_escape_append(body, sizeof body, &pos, req->bios_name);
        pos += (size_t)snprintf(body + pos, sizeof body - pos, "\"");
    }
    if (req->bios_sha256[0]) {
        pos += (size_t)snprintf(body + pos, sizeof body - pos, ",\"bios_sha256\":\"%s\"",
                                req->bios_sha256);
    }
    if (req->is_modded && req->patch.present) {
        pos += (size_t)snprintf(body + pos, sizeof body - pos,
            ",\"is_modded\":true,\"base_rom_sha256\":\"%s\",\"patch\":{\"name\":\"",
            req->base_rom_sha256);
        json_escape_append(body, sizeof body, &pos, req->patch.name);
        pos += (size_t)snprintf(body + pos, sizeof body - pos,
            "\",\"format\":\"%s\",\"size\":%u,\"sha256\":\"%s\"}",
            req->patch.format, (unsigned)req->patch.size, req->patch.sha256);
    }
    snprintf(body + pos, sizeof body - pos, "}");

    size_t blen = 0;
    if (!do_http(c, "POST", "/v1/rooms", body, true, &blen)) return false;
    const char *rs, *re;
    if (!json_find_key(g_resp_buf, g_resp_buf + blen, "room", &rs, &re) || *rs != '{')
        return false;
    parse_room_detail_obj(rs, re, out);
    return true;
}

bool online_client_join_room_ex(online_client_t *c, const char *room_id_or_code,
                                bool by_code, const char *rom_sha256,
                                const char *base_rom_sha256,
                                online_room_detail_t *out,
                                online_join_mismatch_t *mismatch_out)
{
    if (!c || !room_id_or_code || (!rom_sha256 && !base_rom_sha256) || !out) return false;
    if (mismatch_out) memset(mismatch_out, 0, sizeof *mismatch_out);

    char body[512];
    if (rom_sha256 && *rom_sha256 && base_rom_sha256 && *base_rom_sha256) {
        snprintf(body, sizeof body,
                 "{\"%s\":\"%s\",\"rom_sha256\":\"%s\",\"base_rom_sha256\":\"%s\"}",
                 by_code ? "code" : "room_id", room_id_or_code, rom_sha256, base_rom_sha256);
    } else if (rom_sha256 && *rom_sha256) {
        snprintf(body, sizeof body,
                 "{\"%s\":\"%s\",\"rom_sha256\":\"%s\"}",
                 by_code ? "code" : "room_id", room_id_or_code, rom_sha256);
    } else {
        snprintf(body, sizeof body,
                 "{\"%s\":\"%s\",\"base_rom_sha256\":\"%s\"}",
                 by_code ? "code" : "room_id", room_id_or_code, base_rom_sha256);
    }

    size_t blen = 0;
    if (!do_http(c, "POST", "/v1/rooms/join", body, true, &blen)) {
        if (mismatch_out && c->last_status == 409 && !strcmp(c->last_error_code, "rom_mismatch")) {
            const char *end = g_resp_buf + blen;
            mismatch_out->is_mismatch = true;
            json_get_str(g_resp_buf, end, "expected_rom_sha256",
                         mismatch_out->expected_rom_sha256,
                         sizeof mismatch_out->expected_rom_sha256);
            json_get_str(g_resp_buf, end, "expected_base_rom_sha256",
                         mismatch_out->expected_base_rom_sha256,
                         sizeof mismatch_out->expected_base_rom_sha256);
            json_get_bool(g_resp_buf, end, "is_modded", &mismatch_out->is_modded);
            parse_patch_meta_obj(g_resp_buf, end, &mismatch_out->patch);
            json_get_str(g_resp_buf, end, "title", mismatch_out->title, sizeof mismatch_out->title);
            json_get_str(g_resp_buf, end, "system", mismatch_out->system, sizeof mismatch_out->system);
            json_get_str(g_resp_buf, end, "engine", mismatch_out->engine, sizeof mismatch_out->engine);
            json_get_str(g_resp_buf, end, "orientation", mismatch_out->orientation, sizeof mismatch_out->orientation);
            json_get_str(g_resp_buf, end, "bios_name", mismatch_out->bios_name, sizeof mismatch_out->bios_name);
            json_get_str(g_resp_buf, end, "bios_sha256", mismatch_out->bios_sha256, sizeof mismatch_out->bios_sha256);
        }
        return false;
    }

    const char *rs, *re;
    if (!json_find_key(g_resp_buf, g_resp_buf + blen, "room", &rs, &re) || *rs != '{')
        return false;
    parse_room_detail_obj(rs, re, out);
    return true;
}

bool online_client_join_room(online_client_t *c, const char *room_id_or_code,
                             bool by_code, const char *rom_sha256,
                             online_room_detail_t *out,
                             online_join_mismatch_t *mismatch_out)
{
    return online_client_join_room_ex(c, room_id_or_code, by_code, rom_sha256,
                                      NULL, out, mismatch_out);
}

bool online_client_upload_room_patch(online_client_t *c, const char *room_id_or_code,
                                     const uint8_t *patch_data, size_t patch_len,
                                     online_room_detail_t *out)
{
    if (!c || !room_id_or_code || !patch_data || patch_len == 0 || patch_len > (256u * 1024u))
        return false;
    char path[96];
    snprintf(path, sizeof path, "/v1/rooms/%s/patch", room_id_or_code);
    size_t blen = 0;
    if (!do_http_ex(c, "PUT", path, patch_data, patch_len,
                    "application/octet-stream", "application/json",
                    true, (uint8_t *)g_resp_buf, sizeof g_resp_buf - 1, &blen))
        return false;
    g_resp_buf[blen < sizeof g_resp_buf ? blen : sizeof g_resp_buf - 1] = 0;
    if (out) {
        const char *rs, *re;
        if (json_find_key(g_resp_buf, g_resp_buf + blen, "room", &rs, &re) && *rs == '{')
            parse_room_detail_obj(rs, re, out);
    }
    return true;
}

bool online_client_download_room_patch(online_client_t *c, const char *room_id_or_code,
                                       uint8_t *out_buf, size_t max_cap,
                                       size_t *out_len)
{
    if (!c || !room_id_or_code || !out_buf || !out_len || max_cap == 0)
        return false;
    size_t cap = max_cap > (256u * 1024u) ? (256u * 1024u) : max_cap;
    char path[96];
    snprintf(path, sizeof path, "/v1/rooms/%s/patch", room_id_or_code);
    return do_http_ex(c, "GET", path, NULL, 0,
                      "application/octet-stream", "application/octet-stream",
                      true, out_buf, cap, out_len);
}

bool online_client_confirm_room_patch(online_client_t *c, const char *room_id_or_code,
                                      const char *patched_rom_sha256,
                                      online_room_detail_t *out)
{
    if (!c || !room_id_or_code || !patched_rom_sha256) return false;
    char path[112], body[128];
    snprintf(path, sizeof path, "/v1/rooms/%s/patch/confirm", room_id_or_code);
    snprintf(body, sizeof body, "{\"rom_sha256\":\"%s\"}", patched_rom_sha256);
    size_t blen = 0;
    if (!do_http(c, "POST", path, body, true, &blen)) return false;
    if (out) {
        const char *rs, *re;
        if (json_find_key(g_resp_buf, g_resp_buf + blen, "room", &rs, &re) && *rs == '{')
            parse_room_detail_obj(rs, re, out);
    }
    return true;
}

bool online_client_get_room(online_client_t *c, const char *room_id_or_code,
                            online_room_detail_t *out)
{
    if (!c || !room_id_or_code || !out) return false;
    char path[96];
    snprintf(path, sizeof path, "/v1/rooms/%s", room_id_or_code);
    size_t blen = 0;
    if (!do_http(c, "GET", path, NULL, true, &blen)) return false;
    const char *rs, *re;
    if (!json_find_key(g_resp_buf, g_resp_buf + blen, "room", &rs, &re) || *rs != '{')
        return false;
    parse_room_detail_obj(rs, re, out);
    return true;
}

bool online_client_set_ready(online_client_t *c, const char *room_id_or_code,
                             bool ready, online_room_detail_t *out)
{
    if (!c || !room_id_or_code || !out) return false;
    char path[96];
    snprintf(path, sizeof path, "/v1/rooms/%s/ready", room_id_or_code);
    const char *body = ready ? "{\"ready\":true}" : "{\"ready\":false}";
    size_t blen = 0;
    if (!do_http(c, "POST", path, body, true, &blen)) return false;
    const char *rs, *re;
    if (!json_find_key(g_resp_buf, g_resp_buf + blen, "room", &rs, &re) || *rs != '{')
        return false;
    parse_room_detail_obj(rs, re, out);
    return true;
}

bool online_client_kick(online_client_t *c, const char *room_id_or_code,
                        int slot, online_room_detail_t *out)
{
    if (!c || !room_id_or_code || !out) return false;
    char path[96], body[48];
    snprintf(path, sizeof path, "/v1/rooms/%s/kick", room_id_or_code);
    snprintf(body, sizeof body, "{\"slot\":%d}", slot);
    size_t blen = 0;
    if (!do_http(c, "POST", path, body, true, &blen)) return false;
    const char *rs, *re;
    if (!json_find_key(g_resp_buf, g_resp_buf + blen, "room", &rs, &re) || *rs != '{')
        return false;
    parse_room_detail_obj(rs, re, out);
    return true;
}

bool online_client_leave(online_client_t *c, const char *room_id_or_code)
{
    if (!c || !room_id_or_code) return false;
    char path[96];
    snprintf(path, sizeof path, "/v1/rooms/%s/leave", room_id_or_code);
    size_t blen = 0;
    return do_http(c, "POST", path, "{}", true, &blen);
}

bool online_client_list_friends(online_client_t *c, online_friend_t *out,
                                int max_friends, int *count_out)
{
    if (!c || !out || !count_out || max_friends <= 0) return false;
    *count_out = 0;
    size_t blen = 0;
    if (!do_http(c, "GET", "/v1/friends", NULL, true, &blen)) return false;
    const char *as, *ae;
    if (!json_find_key(g_resp_buf, g_resp_buf + blen, "friends", &as, &ae) || *as != '[')
        return false;

    const char *q = as + 1;
    while (q < ae && *count_out < max_friends) {
        q = skip_ws(q, ae);
        if (q >= ae || *q == ']') break;
        if (*q == ',') { q++; continue; }
        const char *qe = json_skip_value(q, ae);
        if (*q == '{') {
            online_friend_t *fr = &out[(*count_out)++];
            memset(fr, 0, sizeof *fr);
            char tmp[24];
            json_get_str(q, qe, "player_id", fr->player_id, sizeof fr->player_id);
            json_get_str(q, qe, "handle", fr->handle, sizeof fr->handle);
            json_get_str(q, qe, "tag", fr->tag, sizeof fr->tag);
            json_get_str(q, qe, "discriminator", fr->discriminator, sizeof fr->discriminator);
            if (json_get_str(q, qe, "color", tmp, sizeof tmp))
                fr->color = online_color_from_name(tmp);
            if (json_get_str(q, qe, "icon", tmp, sizeof tmp))
                fr->icon = online_icon_from_name(tmp);
            if (json_get_str(q, qe, "region", tmp, sizeof tmp))
                fr->region = online_region_from_code(tmp);
            json_get_str(q, qe, "status", fr->status, sizeof fr->status);
            json_get_str(q, qe, "room_id", fr->room_id, sizeof fr->room_id);
            json_get_str(q, qe, "room_code", fr->room_code, sizeof fr->room_code);
            json_get_str(q, qe, "title", fr->title, sizeof fr->title);
        }
        q = qe;
    }
    return true;
}

bool online_client_add_friend(online_client_t *c, const char *handle)
{
    if (!c || !handle || !*handle) return false;
    char body[128];
    size_t pos = (size_t)snprintf(body, sizeof body, "{\"handle\":\"");
    json_escape_append(body, sizeof body, &pos, handle);
    snprintf(body + pos, sizeof body - pos, "\"}");
    size_t blen = 0;
    return do_http(c, "POST", "/v1/friends", body, true, &blen);
}

bool online_client_remove_friend(online_client_t *c, const char *player_id)
{
    if (!c || !player_id || !*player_id) return false;
    char path[64];
    snprintf(path, sizeof path, "/v1/friends/%s", player_id);
    size_t blen = 0;
    return do_http(c, "DELETE", path, NULL, true, &blen);
}

bool online_client_list_blocks(online_client_t *c, online_block_t *out,
                               int max_blocks, int *count_out)
{
    if (!c || !out || !count_out || max_blocks <= 0) return false;
    *count_out = 0;
    size_t blen = 0;
    if (!do_http(c, "GET", "/v1/blocks", NULL, true, &blen)) return false;
    const char *as, *ae;
    if (!json_find_key(g_resp_buf, g_resp_buf + blen, "blocks", &as, &ae) || *as != '[')
        return false;

    const char *q = as + 1;
    while (q < ae && *count_out < max_blocks) {
        q = skip_ws(q, ae);
        if (q >= ae || *q == ']') break;
        if (*q == ',') { q++; continue; }
        const char *qe = json_skip_value(q, ae);
        if (*q == '{') {
            online_block_t *bl = &out[(*count_out)++];
            memset(bl, 0, sizeof *bl);
            json_get_str(q, qe, "player_id", bl->player_id, sizeof bl->player_id);
            json_get_str(q, qe, "handle", bl->handle, sizeof bl->handle);
            json_get_str(q, qe, "tag", bl->tag, sizeof bl->tag);
            json_get_str(q, qe, "discriminator", bl->discriminator, sizeof bl->discriminator);
        }
        q = qe;
    }
    return true;
}

bool online_client_add_block(online_client_t *c, const char *handle)
{
    if (!c || !handle || !*handle) return false;
    char body[128];
    size_t pos = (size_t)snprintf(body, sizeof body, "{\"handle\":\"");
    json_escape_append(body, sizeof body, &pos, handle);
    snprintf(body + pos, sizeof body - pos, "\"}");
    size_t blen = 0;
    return do_http(c, "POST", "/v1/blocks", body, true, &blen);
}

bool online_client_remove_block(online_client_t *c, const char *player_id)
{
    if (!c || !player_id || !*player_id) return false;
    char path[64];
    snprintf(path, sizeof path, "/v1/blocks/%s", player_id);
    size_t blen = 0;
    return do_http(c, "DELETE", path, NULL, true, &blen);
}

/* --------------------- Scanline Lounge v1 Helpers & API -------------------- */

lounge_msg_kind_t online_lounge_kind_from_str(const char *s)
{
    if (!s || !*s) return LOUNGE_MSG_CHAT;
    if (!strcasecmp(s, "news"))   return LOUNGE_MSG_NEWS;
    if (!strcasecmp(s, "room"))   return LOUNGE_MSG_ROOM;
    if (!strcasecmp(s, "invite")) return LOUNGE_MSG_INVITE;
    if (!strcasecmp(s, "action")) return LOUNGE_MSG_ACTION;
    if (!strcasecmp(s, "sys"))    return LOUNGE_MSG_SYS;
    return LOUNGE_MSG_CHAT;
}

static void parse_lounge_msg_obj(const char *obj, const char *end, lounge_msg_t *m)
{
    memset(m, 0, sizeof *m);
    char kstr[16] = {0};
    json_get_u32(obj, end, "id", &m->id);
    json_get_u32(obj, end, "ts", &m->ts);
    if (json_get_str(obj, end, "kind", kstr, sizeof kstr))
        m->kind = online_lounge_kind_from_str(kstr);
    json_get_str(obj, end, "nick", m->nick, sizeof m->nick);
    json_get_str(obj, end, "text", m->text, sizeof m->text);
    json_get_str(obj, end, "room_id", m->room_id, sizeof m->room_id);
    json_get_str(obj, end, "system", m->system, sizeof m->system);
    json_get_str(obj, end, "title", m->title, sizeof m->title);
}

bool online_lounge_parse_poll_json(const char *json, size_t len, lounge_poll_resp_t *out)
{
    if (!json || !len || !out) return false;
    memset(out, 0, sizeof *out);
    const char *end = json + len;

    bool ok_val = false;
    if (!json_get_bool(json, end, "ok", &ok_val) || !ok_val)
        return false;
    out->ok = true;

    json_get_str(json, end, "channel", out->channel, sizeof out->channel);
    json_get_str(json, end, "announcement", out->announcement, sizeof out->announcement);
    json_get_u32(json, end, "next_id", &out->next_id);

    const char *ms, *me;
    if (json_find_key(json, end, "messages", &ms, &me) && ms < me && *ms == '[') {
        const char *q = ms + 1;
        while (q < me && out->message_count < ONLINE_LOUNGE_MAX_MSGS) {
            q = skip_ws(q, me);
            if (q >= me || *q == ']') break;
            if (*q == ',') { q++; continue; }
            const char *qe = json_skip_value(q, me);
            if (*q == '{') {
                parse_lounge_msg_obj(q, qe, &out->messages[out->message_count++]);
            }
            q = qe;
        }
    }

    const char *os, *oe;
    if (json_find_key(json, end, "online", &os, &oe) && os < oe && *os == '[') {
        const char *q = os + 1;
        while (q < oe && out->online_count < ONLINE_LOUNGE_MAX_ONLINE) {
            q = skip_ws(q, oe);
            if (q >= oe || *q == ']') break;
            if (*q == ',') { q++; continue; }
            const char *qe = json_skip_value(q, oe);
            if (*q == '{') {
                lounge_player_t *pl = &out->online[out->online_count++];
                memset(pl, 0, sizeof *pl);
                json_get_str(q, qe, "nick", pl->nick, sizeof pl->nick);
                json_get_str(q, qe, "status", pl->status, sizeof pl->status);
                json_get_str(q, qe, "game", pl->game, sizeof pl->game);
                json_get_str(q, qe, "room_id", pl->room_id, sizeof pl->room_id);
                json_get_str(q, qe, "region", pl->region, sizeof pl->region);
            }
            q = qe;
        }
    }
    return true;
}

void online_lounge_ring_init(lounge_ring_t *ring, const char *channel)
{
    if (!ring) return;
    memset(ring, 0, sizeof *ring);
    snprintf(ring->channel, sizeof ring->channel, "%s", (channel && *channel) ? channel : "lobby");
}

int online_lounge_ring_append(lounge_ring_t *ring, const lounge_msg_t *msg)
{
    if (!ring || !msg) return 0;
    if (msg->id != 0) {
        for (int i = 0; i < ring->count; i++) {
            if (ring->msgs[i].id == msg->id) return 0;
        }
        if (msg->id > ring->next_id) ring->next_id = msg->id;
    }
    if (ring->count >= ONLINE_LOUNGE_MAX_MSGS) {
        memmove(&ring->msgs[0], &ring->msgs[1],
                (size_t)(ONLINE_LOUNGE_MAX_MSGS - 1) * sizeof(lounge_msg_t));
        ring->count = ONLINE_LOUNGE_MAX_MSGS - 1;
    }
    ring->msgs[ring->count++] = *msg;
    return 1;
}

int online_lounge_ring_merge(lounge_ring_t *ring, const lounge_msg_t *msgs,
                             int count, uint32_t next_id)
{
    if (!ring) return 0;
    int added = 0;
    if (msgs && count > 0) {
        for (int i = 0; i < count; i++) {
            if (msgs[i].id != 0 && msgs[i].id <= ring->next_id) {
                /* Skip stale/already-seen cursor IDs */
                bool exists = false;
                for (int j = 0; j < ring->count; j++) {
                    if (ring->msgs[j].id == msgs[i].id) { exists = true; break; }
                }
                if (exists) continue;
                /* Even if evicted earlier, don't re-add older IDs once cursor advanced past them */
                continue;
            }
            added += online_lounge_ring_append(ring, &msgs[i]);
        }
    }
    if (next_id > ring->next_id) ring->next_id = next_id;
    return added;
}

bool online_lounge_mute_add(lounge_mute_list_t *m, const char *nick)
{
    if (!m || !nick || !*nick) return false;
    if (online_lounge_is_muted(m, nick)) return true;
    if (m->count >= ONLINE_LOUNGE_MAX_MUTES) return false;
    snprintf(m->nicks[m->count++], sizeof m->nicks[0], "%.19s", nick);
    return true;
}

bool online_lounge_mute_remove(lounge_mute_list_t *m, const char *nick)
{
    if (!m || !nick || !*nick) return false;
    for (int i = 0; i < m->count; i++) {
        if (!strcasecmp(m->nicks[i], nick)) {
            if (i + 1 < m->count) {
                memmove(&m->nicks[i], &m->nicks[i + 1],
                        (size_t)(m->count - i - 1) * sizeof m->nicks[0]);
            }
            m->count--;
            return true;
        }
    }
    return false;
}

bool online_lounge_mute_toggle(lounge_mute_list_t *m, const char *nick)
{
    if (!m || !nick || !*nick) return false;
    if (online_lounge_is_muted(m, nick)) {
        online_lounge_mute_remove(m, nick);
        return false;
    }
    online_lounge_mute_add(m, nick);
    return true;
}

bool online_lounge_is_muted(const lounge_mute_list_t *m, const char *nick)
{
    if (!m || !nick || !*nick) return false;
    for (int i = 0; i < m->count; i++) {
        if (!strcasecmp(m->nicks[i], nick)) return true;
    }
    return false;
}

bool online_lounge_msg_visible(const lounge_mute_list_t *m, const lounge_msg_t *msg)
{
    if (!msg) return false;
    if (!m || m->count == 0) return true;
    if (msg->kind == LOUNGE_MSG_NEWS || msg->kind == LOUNGE_MSG_SYS) return true;
    return !online_lounge_is_muted(m, msg->nick);
}

bool online_lounge_parse_command(const char *input, lounge_parsed_cmd_t *out)
{
    if (!input || !out) return false;
    memset(out, 0, sizeof *out);
    while (*input && isspace((unsigned char)*input)) input++;
    if (!*input) return false;

    size_t len = strlen(input);
    while (len > 0 && isspace((unsigned char)input[len - 1])) len--;
    if (len == 0) return false;

    char trimmed[ONLINE_LOUNGE_TEXT_MAX];
    if (len >= sizeof trimmed) len = sizeof trimmed - 1;
    memcpy(trimmed, input, len);
    trimmed[len] = 0;

    if (trimmed[0] != '/') {
        out->kind = LOUNGE_CMD_CHAT;
        snprintf(out->arg, sizeof out->arg, "%s", trimmed);
        return true;
    }

    const char *sp = trimmed + 1;
    while (*sp && !isspace((unsigned char)*sp)) sp++;
    size_t cmd_len = (size_t)(sp - (trimmed + 1));
    char cmd[24];
    if (cmd_len >= sizeof cmd) cmd_len = sizeof cmd - 1;
    memcpy(cmd, trimmed + 1, cmd_len);
    cmd[cmd_len] = 0;

    const char *arg = sp;
    while (*arg && isspace((unsigned char)*arg)) arg++;
    snprintf(out->arg, sizeof out->arg, "%s", arg);

    if (!strcasecmp(cmd, "nick"))          out->kind = LOUNGE_CMD_NICK;
    else if (!strcasecmp(cmd, "me"))       out->kind = LOUNGE_CMD_ME;
    else if (!strcasecmp(cmd, "invite"))   out->kind = LOUNGE_CMD_INVITE;
    else if (!strcasecmp(cmd, "who"))      out->kind = LOUNGE_CMD_WHO;
    else if (!strcasecmp(cmd, "mute"))     out->kind = LOUNGE_CMD_MUTE;
    else if (!strcasecmp(cmd, "unmute"))   out->kind = LOUNGE_CMD_UNMUTE;
    else if (!strcasecmp(cmd, "announce")) out->kind = LOUNGE_CMD_ANNOUNCE;
    else                                   out->kind = LOUNGE_CMD_UNKNOWN;
    return true;
}

bool online_lounge_load_admin_key(const char *path, char *out, size_t cap)
{
    if (!path || !*path || !out || cap < 8) return false;
    out[0] = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    size_t n = fread(out, 1, cap - 1, f);
    fclose(f);
    out[n] = 0;
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' ||
                     out[n - 1] == ' '  || out[n - 1] == '\t')) {
        out[--n] = 0;
    }
    return n > 0;
}

static void url_encode_append(char *dst, size_t cap, size_t *pos, const char *s)
{
    static const char hx[] = "0123456789ABCDEF";
    if (!s) return;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            if (*pos + 1 >= cap) return;
            dst[(*pos)++] = (char)c;
        } else {
            if (*pos + 3 >= cap) return;
            dst[(*pos)++] = '%';
            dst[(*pos)++] = hx[c >> 4];
            dst[(*pos)++] = hx[c & 0x0f];
        }
    }
    dst[*pos] = 0;
}

static void query_add_str(char *dst, size_t cap, size_t *pos, const char *key, const char *val)
{
    if (!val || !*val) return;
    if (*pos + strlen(key) + 3 >= cap) return;
    char sep = (*pos > 0 && strchr(dst, '?')) ? '&' : '?';
    dst[(*pos)++] = sep;
    size_t kl = strlen(key);
    memcpy(dst + *pos, key, kl);
    *pos += kl;
    dst[(*pos)++] = '=';
    dst[*pos] = 0;
    url_encode_append(dst, cap, pos, val);
}

bool online_client_lounge_poll(online_client_t *c, const lounge_poll_req_t *req,
                               lounge_poll_resp_t *out)
{
    if (!c || !out) return false;
    char path[512];
    size_t pos = (size_t)snprintf(path, sizeof path, "/v1/lounge?channel=");
    url_encode_append(path, sizeof path, &pos,
                      (req && req->channel && req->channel[0]) ? req->channel : "lobby");
    if (req) {
        if (req->since > 0) {
            pos += (size_t)snprintf(path + pos, sizeof path - pos, "&since=%u", (unsigned)req->since);
        }
        query_add_str(path, sizeof path, &pos, "nick", req->nick);
        query_add_str(path, sizeof path, &pos, "status", req->status);
        query_add_str(path, sizeof path, &pos, "game", req->game);
        query_add_str(path, sizeof path, &pos, "room_id", req->room_id);
        query_add_str(path, sizeof path, &pos, "region", req->region);
        query_add_str(path, sizeof path, &pos, "client_id", req->client_id);
    }

    size_t blen = 0;
    if (!do_http(c, "GET", path, NULL, true, &blen)) return false;
    return online_lounge_parse_poll_json(g_resp_buf, blen, out);
}

bool online_client_lounge_heartbeat(online_client_t *c, const char *nick,
                                    const char *status, const char *game,
                                    const char *room_id, const char *region,
                                    const char *client_id, int *online_count_out)
{
    if (!c) return false;
    char body[512];
    size_t pos = 0;
    pos += (size_t)snprintf(body, sizeof body, "{\"nick\":\"");
    json_escape_append(body, sizeof body, &pos, nick ? nick : "");
    pos += (size_t)snprintf(body + pos, sizeof body - pos, "\",\"status\":\"");
    json_escape_append(body, sizeof body, &pos, (status && *status) ? status : "lobby");
    pos += (size_t)snprintf(body + pos, sizeof body - pos, "\",\"game\":\"");
    json_escape_append(body, sizeof body, &pos, game ? game : "");
    pos += (size_t)snprintf(body + pos, sizeof body - pos, "\",\"room_id\":\"");
    json_escape_append(body, sizeof body, &pos, room_id ? room_id : "");
    pos += (size_t)snprintf(body + pos, sizeof body - pos, "\",\"region\":\"");
    json_escape_append(body, sizeof body, &pos, (region && *region) ? region : "US-E");
    pos += (size_t)snprintf(body + pos, sizeof body - pos, "\",\"client_id\":\"");
    json_escape_append(body, sizeof body, &pos, client_id ? client_id : "");
    snprintf(body + pos, sizeof body - pos, "\"}");

    size_t blen = 0;
    if (!do_http(c, "POST", "/v1/lounge/heartbeat", body, true, &blen)) return false;
    if (online_count_out) {
        int oc = 0;
        if (json_get_int(g_resp_buf, g_resp_buf + blen, "online_count", &oc))
            *online_count_out = oc;
    }
    return true;
}

bool online_client_lounge_chat(online_client_t *c, const char *channel,
                               const char *nick, const char *kind,
                               const char *text, const char *room_id,
                               const char *client_id, lounge_msg_t *msg_out,
                               uint32_t *next_id_out, char *renamed_nick_out,
                               size_t renamed_nick_cap)
{
    if (!c || !text || !*text) return false;
    char body[640];
    size_t pos = 0;
    pos += (size_t)snprintf(body, sizeof body, "{\"channel\":\"");
    json_escape_append(body, sizeof body, &pos, (channel && *channel) ? channel : "lobby");
    pos += (size_t)snprintf(body + pos, sizeof body - pos, "\",\"nick\":\"");
    json_escape_append(body, sizeof body, &pos, nick ? nick : "");
    pos += (size_t)snprintf(body + pos, sizeof body - pos, "\",\"kind\":\"");
    json_escape_append(body, sizeof body, &pos, (kind && *kind) ? kind : "chat");
    pos += (size_t)snprintf(body + pos, sizeof body - pos, "\",\"text\":\"");
    json_escape_append(body, sizeof body, &pos, text);
    pos += (size_t)snprintf(body + pos, sizeof body - pos, "\",\"room_id\":\"");
    json_escape_append(body, sizeof body, &pos, room_id ? room_id : "");
    pos += (size_t)snprintf(body + pos, sizeof body - pos, "\",\"client_id\":\"");
    json_escape_append(body, sizeof body, &pos, client_id ? client_id : "");
    snprintf(body + pos, sizeof body - pos, "\"}");

    size_t blen = 0;
    if (!do_http(c, "POST", "/v1/chat", body, true, &blen)) return false;
    const char *end = g_resp_buf + blen;
    if (next_id_out) json_get_u32(g_resp_buf, end, "next_id", next_id_out);
    if (renamed_nick_out && renamed_nick_cap > 0) {
        renamed_nick_out[0] = 0;
        json_get_str(g_resp_buf, end, "nick", renamed_nick_out, renamed_nick_cap);
    }
    if (msg_out) {
        const char *ms, *me;
        if (json_find_key(g_resp_buf, end, "message", &ms, &me) && ms < me && *ms == '{')
            parse_lounge_msg_obj(ms, me, msg_out);
    }
    return true;
}

bool online_client_lounge_admin_announce(online_client_t *c, const char *admin_key,
                                         const char *text, bool replace)
{
    if (!c || !admin_key || !*admin_key || !text || !*text) return false;
    char body[384];
    size_t pos = 0;
    pos += (size_t)snprintf(body, sizeof body, "{\"action\":\"announce\",\"replace\":%s,\"text\":\"",
                            replace ? "true" : "false");
    json_escape_append(body, sizeof body, &pos, text);
    snprintf(body + pos, sizeof body - pos, "\"}");

    size_t blen = 0;
    g_bearer_override = admin_key;
    bool ok = do_http(c, "POST", "/v1/admin/lounge", body, false, &blen);
    g_bearer_override = NULL;
    return ok;
}
