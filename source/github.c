#include "anchors.h"
#include "art.h"
#include "engines.h"
#include "update.h"
#ifndef ENGINE_RELEASE_TAG
#define ENGINE_RELEASE_TAG "v" VERSION
#endif
#include <bearssl.h>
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

static char repo[144], url[4096], location[4096], line[16384], request[4400];
static br_ssl_client_context client;
static br_x509_minimal_context verifier;
static unsigned char io[BR_SSL_BUFSIZE_BIDI];
static uint64_t deadline;
static int sock;
static uint64_t now(void) { return ticks_to_millisecs(gettime()); }
int github_config(void) {
  FILE *f = fopen(HOME_DIR "github.txt", "rb");
  if (!f) {
    if (errno != ENOENT)
      return 0;
    strcpy(repo, "joeltco/scanline");
    return 1;
  }
  size_t n = fread(repo, 1, sizeof repo, f);
  int ok = feof(f) && !ferror(f);
  fclose(f);
  if (!ok || n >= sizeof repo || memchr(repo, 0, n))
    return 0;
  while (n && (repo[n - 1] == '\n' || repo[n - 1] == '\r'))
    n--;
  repo[n] = 0;
  char *slash = strchr(repo, '/');
  return slash && slash != repo && slash - repo <= 39 && slash[1] &&
         !strchr(slash + 1, '/') && !strstr(repo, "..") && repo[0] != '.' &&
         slash[1] != '.' &&
         strspn(repo, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123"
                      "456789./_-") == n;
}
static int artwork;
static Sink sink;
static Progress cancel;
static int stopped(void) { return cancel && cancel(0); }
static int ready(int ev) {
  while (now() < deadline && !(artwork && art.stop) && !stopped()) {
    struct pollsd p = {sock, ev, 0};
    int n = net_poll(&p, 1, 250);
    if (n < 0)
      return 0;
    if (n)
      return !!(p.revents & ev);
  }
  return 0;
}
static int transfer(void *b, size_t n, int send) {
  while (ready(send ? POLLOUT : POLLIN)) {
    int r = send ? net_send(sock, b, n, 0) : net_recv(sock, b, n, 0);
    if (r == -EAGAIN || r == -EINTR)
      continue;
    return r > 0 ? r : -1;
  }
  return -1;
}
static int receive(void *ctx, unsigned char *b, size_t n) {
  return transfer(b, n, 0);
}
static int transmit(void *ctx, const unsigned char *b, size_t n) {
  return transfer((void *)b, n, 1);
}
static int header(br_sslio_context *tls) {
  for (size_t i = 0; i < sizeof line - 1; i++) {
    if (br_sslio_read_all(tls, line + i, 1) < 0 || !line[i])
      return 0;
    if (line[i] == '\n') {
      if (!i || line[i - 1] != '\r')
        return 0;
      line[i - 1] = 0;
      return 1;
    }
  }
  return 0;
}
static int request_asset(void *data, size_t len) {
  if (strncmp(url, "https://", 8) || strpbrk(url, "\r\n\t "))
    return 0;
  char *host = url + 8, *path = strchr(host, '/');
  if (!path)
    return 0;
  *path++ = 0;
  if (artwork ? strcmp(host, "thumbnails.libretro.com")
              : strcmp(host, "github.com") &&
                    strcmp(host, "release-assets.githubusercontent.com") &&
                    strcmp(host, "objects.githubusercontent.com"))
    return 0;
  struct hostent *h = net_gethostbyname(host);
  if (!h || h->h_length != 4 || !h->h_addr_list[0])
    return 0;
  struct sockaddr_in a = {

#ifdef HW_RVL
      .sin_len = sizeof a,
#endif
      .sin_family = AF_INET,
      .sin_port = htons(443)};
  memcpy(&a.sin_addr, h->h_addr_list[0], 4);
  sock = net_socket(AF_INET, SOCK_STREAM, 0);
  int one = 1;
  if (sock < 0 || net_ioctl(sock, FIONBIO, &one) < 0)
    return 0;
  int rc = net_connect(sock, (struct sockaddr *)&a, sizeof a);
  if (rc < 0 && rc != -EINPROGRESS && rc != -EALREADY && rc != -EAGAIN)
    return 0;
  if (!ready(POLLOUT))
    return 0;
  br_ssl_client_init_full(&client, &verifier, roots,
                          sizeof roots / sizeof *roots);
  time_t t = time(NULL);
  if (t < 1704067200)
    return 0;
  br_x509_minimal_set_time(&verifier, 719528 + t / 86400, t % 86400);
  br_ssl_engine_set_versions(&client.eng, BR_TLS12, BR_TLS12);
  br_ssl_engine_set_buffer(&client.eng, io, sizeof io, 1);
  // Sample interrupt and scheduling jitter. Only public assets cross this
  // connection.
  for (int i = 0; i < 128; i++) {
    usleep(1000);
    uint64_t tick = gettime();
    br_ssl_engine_inject_entropy(&client.eng, &tick, sizeof tick);
  }
  if (!br_ssl_client_reset(&client, host, 0))
    return 0;
  br_sslio_context tls;
  br_sslio_init(&tls, &client.eng, receive, NULL, transmit, NULL);
  int n =
      snprintf(request, sizeof request,
               "GET /%s HTTP/1.1\r\nHost: %s\r\nUser-Agent: Scanline/" VERSION
               "\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
               path, host);
  if (n <= 0 || n >= sizeof request ||
      br_sslio_write_all(&tls, request, n) < 0 || br_sslio_flush(&tls) < 0 ||
      !header(&tls))
    return 0;
  if (strncmp(line, "HTTP/1.1 ", 9))
    return 0;
  if ((artwork || sink) && !strncmp(line + 9, "404 ", 4))
    return -1;
  int redirect = !strncmp(line + 9, "302 ", 4) ||
                 !strncmp(line + 9, "301 ", 4) || !strncmp(line + 9, "307 ", 4);
  if (!redirect && strncmp(line + 9, "200 ", 4))
    return 0;
  if (artwork && redirect)
    return 0;
  location[0] = 0;
  int sized = 0;
  for (int i = 0; i < 96; i++) {
    if (!header(&tls))
      return 0;
    if (!*line) {
      if (redirect && location[0]) {
        strcpy(url, location);
        return 2;
      }
      if (redirect || !sized)
        return 0;
      if (sink) {
        static unsigned char block[16384];
        while (len) {
          size_t take = len > sizeof block ? sizeof block : len;
          if (stopped() || br_sslio_read_all(&tls, block, take) ||
              !sink(block, take))
            return 0;
          len -= take;
        }
        return 1;
      }
      if (br_sslio_read_all(&tls, data, len))
        return 0;
      return artwork ? (int)len : 1;
    }
    if (!strncasecmp(line, "Location: ", 10) && redirect) {
      if (*location || strlen(line + 10) >= sizeof location)
        return 0;
      strcpy(location, line + 10);
    }
    if (!redirect && !strncasecmp(line, "Transfer-Encoding:", 18))
      return 0;
    if (!strncasecmp(line, "Content-Length:", 15) && !redirect) {
      if (artwork) {
        char *end;
        unsigned long size = strtoul(line + 15, &end, 10);
        if (*end || !size || size > len)
          return 0;
        len = size;
      }
      char expected[48];
      snprintf(expected, sizeof expected, "Content-Length: %u", (unsigned)len);
      if (sized || strcasecmp(line, expected))
        return 0;
      sized = 1;
    }
  }
  return 0;
}
static int exchange(void *data, size_t len, unsigned timeout_ms) {
  deadline = now() + 15000;
  int rc = net_init_async(NULL, NULL);
  if (rc < 0 && rc != -EBUSY)
    return 0;
  while (net_get_status() == -EBUSY && now() < deadline && !stopped())
    usleep(50000);
  int result = 0;
  if (!stopped() && !net_get_status() && net_gethostip()) {
    deadline = now() + timeout_ms;
    for (int i = 0; i < 5; i++) {
      sock = -1;
      result = request_asset(data, len);
      if (sock >= 0)
        net_close(sock);
      if (result != 2)
        break;
    }
  }
  net_deinit();
  return result;
}
int github_fetch(const char *asset, void *data, size_t len) {
  if (!github_config())
    return 0;
  if (snprintf(url, sizeof url, "https://github.com/%s/releases/%s", repo,
               asset) >= (int)sizeof url)
    return 0;
  return exchange(data, len, 75000) == 1;
}

int engine_fetch(const char *asset, unsigned size, Sink write_chunk,
                 Progress poll) {
  if (artwork || !asset || !*asset || !github_config())
    return ENGINE_FETCH_FAIL;
  if (snprintf(url, sizeof url,
               "https://github.com/%s/releases/download/" ENGINE_RELEASE_TAG
               "/%s",
               repo, asset) >= (int)sizeof url)
    return ENGINE_FETCH_FAIL;
  sink = write_chunk;
  cancel = poll;
  int rc = exchange(NULL, size, 180000);
  sink = NULL;
  cancel = NULL;
  return rc == 1 ? ENGINE_FETCH_OK
         : rc == -1 ? ENGINE_FETCH_NOT_FOUND
                    : ENGINE_FETCH_FAIL;
}

// Same validated TLS transport as the updater. No redirects, plain HTTP,
// credentials or arbitrary host names. Only one worker owns the network.
static int started;
void art_disconnect(void) {
  if (started)
    net_deinit();
  started = artwork = 0;
}
int art_fetch(const char *path, void *data, size_t cap) {
  if (!started) {
    int rc = net_init_async(NULL, NULL);
    if (rc < 0 && rc != -EBUSY)
      return 0;
    started = 1;
    deadline = now() + 12000;
    while (!art.stop && net_get_status() == -EBUSY && now() < deadline)
      usleep(50000);
    if (art.stop || net_get_status() || !net_gethostip())
      return 0;
  }
  if (snprintf(url, sizeof url, "https://thumbnails.libretro.com/%s", path) >=
      sizeof url)
    return 0;
  artwork = 1;
  sock = -1;
  deadline = now() + 18000;
  int result = request_asset(data, cap);
  if (sock >= 0)
    net_close(sock);
  return result;
}
