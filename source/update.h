#pragma once
#include <stddef.h>
#include <stdint.h>
#define HOME_DIR "sd:/apps/menu240/"
#define MAX_DOL (3 * 1024 * 1024)
#define BUILD_ID 20310
#define VERSION "2.3.10"
#define UPDATE_VERSION_STR "V" VERSION
#define ENGINE_RELEASE_TAG "v" VERSION
// Wire format: magic, big-endian release and length, SHA256, ASCII note, P256
// signature.
typedef struct {
  unsigned char magic[8], version[4], size[4], hash[32];
  char note[48];
  unsigned char sig[64];
} Release;
typedef int (*Fetch)(const char *, void *, size_t);
unsigned number(const unsigned char *p);
int check_release(Release *, Fetch);
const char *install_release(Release *, Fetch, void *, uint64_t);
int select_image(void *, size_t *);
int confirm_image(unsigned);
int github_fetch(const char *, void *, size_t);
int github_config(void);
int staged_image(const Release *, void *);
