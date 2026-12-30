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

enum { MODE_GITHUB = 0, MODE_ARTWORK = 1, MODE_BUILDBOT = 2 };

static const char *const buildbot_allowlist[] = {
    "stella2014_libretro_wii.dol",
    "bluemsx_libretro_wii.dol",
    "genesis_plus_gx_libretro_wii.dol",
};

static int allowed_buildbot_core(const char *core_dol) {
  if (!core_dol || !*core_dol)
    return 0;
  for (size_t i = 0; i < sizeof buildbot_allowlist / sizeof *buildbot_allowlist;
       i++)
    if (!strcmp(core_dol, buildbot_allowlist[i]))
      return 1;
  return 0;
}

static int allowed_buildbot_path(const char *path) {
  static const char prefix[] = "nightly/nintendo/wii/latest/";
  size_t plen = sizeof prefix - 1;
  if (strncmp(path, prefix, plen))
    return 0;
  const char *name = path + plen;
  size_t nlen = strlen(name);
  if (nlen <= 4 || strcmp(name + nlen - 4, ".zip"))
    return 0;
  for (size_t i = 0; i < sizeof buildbot_allowlist / sizeof *buildbot_allowlist;
       i++) {
    size_t clen = strlen(buildbot_allowlist[i]);
    if (nlen == clen + 4 && !memcmp(name, buildbot_allowlist[i], clen))
      return 1;
  }
  return 0;
}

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
static int mode;
static Sink sink;
static Progress cancel;
static unsigned *fetched_size;
static int stopped(void) { return cancel && cancel(0); }
static int ready(int ev) {
  int slice = cancel ? 100 : 250;
  while (now() < deadline && !(mode == MODE_ARTWORK && art.stop) &&
         !stopped()) {
    struct pollsd p = {sock, ev, 0};
    int n = net_poll(&p, 1, slice);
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
  if (mode == MODE_ARTWORK) {
    if (strcmp(host, "thumbnails.libretro.com"))
      return 0;
  } else if (mode == MODE_BUILDBOT) {
    if (strcmp(host, "buildbot.libretro.com") || !allowed_buildbot_path(path))
      return 0;
  } else {
    if (strcmp(host, "github.com") &&
        strcmp(host, "release-assets.githubusercontent.com") &&
        strcmp(host, "objects.githubusercontent.com"))
      return 0;
  }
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
    if (stopped())
      return 0;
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
  if ((mode == MODE_ARTWORK || sink) && !strncmp(line + 9, "404 ", 4))
    return -1;
  int redirect = !strncmp(line + 9, "302 ", 4) ||
                 !strncmp(line + 9, "301 ", 4) || !strncmp(line + 9, "307 ", 4);
  if (!redirect && strncmp(line + 9, "200 ", 4))
    return 0;
  if (mode != MODE_GITHUB && redirect)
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
      if (fetched_size)
        *fetched_size = (unsigned)len;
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
      return mode == MODE_ARTWORK ? (int)len : 1;
    }
    if (!strncasecmp(line, "Location: ", 10) && redirect) {
      if (*location || strlen(line + 10) >= sizeof location)
        return 0;
      strcpy(location, line + 10);
    }
    if (!redirect && !strncasecmp(line, "Transfer-Encoding:", 18))
      return 0;
    if (!strncasecmp(line, "Content-Length:", 15) && !redirect) {
      if (mode == MODE_ARTWORK || mode == MODE_BUILDBOT) {
        char *end;
        if (line[15] != ' ' || line[16] < '1' || line[16] > '9')
          return 0;
        unsigned long size = strtoul(line + 16, &end, 10);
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
  if (mode == MODE_ARTWORK || !github_config())
    return 0;
  if (snprintf(url, sizeof url, "https://github.com/%s/releases/%s", repo,
               asset) >= (int)sizeof url)
    return 0;
  mode = MODE_GITHUB;
  fetched_size = NULL;
  return exchange(data, len, 75000) == 1;
}

/* Non-SD background fetch for the 160-byte signed scanline.sig.
 * Caller must call github_config() on the main thread beforehand and serialize
 * all other network users (WiiLink, Online, A_UPDATE, A_ENGINES, A_ART).
 * When own_net == 0, reuses the active libogc network stack without calling
 * net_init_async() or net_deinit(). */
int github_fetch_bg(const char *asset, void *data, size_t len, int own_net,
                    int (*poll)(unsigned)) {
  if (mode == MODE_ARTWORK || !asset || !*asset || !repo[0])
    return 0;
  if (snprintf(url, sizeof url, "https://github.com/%s/releases/%s", repo,
               asset) >= (int)sizeof url)
    return 0;
  mode = MODE_GITHUB;
  sink = NULL;
  cancel = poll;
  fetched_size = NULL;
  int result = 0;
  if (own_net) {
    deadline = now() + 8000;
    int rc = net_init_async(NULL, NULL);
    if (rc >= 0 || rc == -EBUSY) {
      while (net_get_status() == -EBUSY && now() < deadline && !stopped())
        usleep(50000);
      if (!stopped() && !net_get_status() && net_gethostip()) {
        deadline = now() + 12000;
        for (int i = 0; i < 5 && !stopped(); i++) {
          sock = -1;
          result = request_asset(data, len);
          if (sock >= 0)
            net_close(sock);
          if (result != 2)
            break;
        }
      }
      net_deinit();
    }
  } else {
    if (!stopped() && !net_get_status() && net_gethostip()) {
      deadline = now() + 12000;
      for (int i = 0; i < 5 && !stopped(); i++) {
        sock = -1;
        result = request_asset(data, len);
        if (sock >= 0)
          net_close(sock);
        if (result != 2)
          break;
      }
    }
  }
  cancel = NULL;
  return result == 1;
}

int engine_fetch(const char *asset, unsigned size, Sink write_chunk,
                 Progress poll) {
  if (mode == MODE_ARTWORK || !asset || !*asset || !github_config())
    return ENGINE_FETCH_FAIL;
  if (snprintf(url, sizeof url,
               "https://github.com/%s/releases/download/" ENGINE_RELEASE_TAG
               "/%s",
               repo, asset) >= (int)sizeof url)
    return ENGINE_FETCH_FAIL;
  mode = MODE_GITHUB;
  sink = write_chunk;
  cancel = poll;
  fetched_size = NULL;
  int rc = exchange(NULL, size, 180000);
  sink = NULL;
  cancel = NULL;
  return rc == 1 ? ENGINE_FETCH_OK
         : rc == -1 ? ENGINE_FETCH_NOT_FOUND
                    : ENGINE_FETCH_FAIL;
}

int engine_fetch_buildbot(const char *core_dol, unsigned max_size,
                          unsigned *out_size, Sink write_chunk,
                          Progress poll) {
  if (mode == MODE_ARTWORK || !allowed_buildbot_core(core_dol) || !max_size ||
      !out_size || !write_chunk)
    return ENGINE_FETCH_FAIL;
  if (snprintf(url, sizeof url,
               "https://buildbot.libretro.com/nightly/nintendo/wii/latest/"
               "%s.zip",
               core_dol) >= (int)sizeof url)
    return ENGINE_FETCH_FAIL;
  *out_size = 0;
  mode = MODE_BUILDBOT;
  sink = write_chunk;
  cancel = poll;
  fetched_size = out_size;
  int rc = exchange(NULL, max_size, 180000);
  mode = MODE_GITHUB;
  sink = NULL;
  cancel = NULL;
  fetched_size = NULL;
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
  started = 0;
  mode = MODE_GITHUB;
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
  mode = MODE_ARTWORK;
  fetched_size = NULL;
  sock = -1;
  deadline = now() + 18000;
  int result = request_asset(data, cap);
  if (sock >= 0)
    net_close(sock);
  return result;
}

const br_x509_trust_anchor *scanline_trust_anchors(size_t *count_out) {
  if (count_out)
    *count_out = sizeof roots / sizeof *roots;
  return roots;
}
