#pragma once
#include <stddef.h>
#include <stdint.h>
#define HOME_DIR "sd:/apps/menu240/"
#define MAX_DOL (3 * 1024 * 1024)
#define BUILD_ID 20401
#define VERSION "2.4.1"
#define UPDATE_VERSION_STR "V" VERSION
#define ENGINE_RELEASE_TAG "v" VERSION
// Wire format: magic, big-endian release and length, SHA256, ASCII note, P256
// signature.
typedef struct {
  unsigned char magic[8], version[4], size[4], hash[32];
  char note[48];
  unsigned char sig[64];
} Release;
typedef enum {
  UPD_STATE_IDLE = 0,
  UPD_STATE_CHECKING,
  UPD_STATE_UP_TO_DATE,
  UPD_STATE_AVAILABLE,
  UPD_STATE_FAILED,
} UpdateState;
typedef struct {
  UpdateState state;
  unsigned version;
  char version_str[16];
  char toast_horiz[48];
  char toast_tate[40];
  Release release;
  int toast_pending;
} UpdateNotify;
typedef int (*Fetch)(const char *, void *, size_t);
unsigned number(const unsigned char *p);
int check_release(Release *, Fetch);
void update_format_version(unsigned version, char out[16]);
void update_notify_reset(UpdateNotify *);
void update_notify_set_available(UpdateNotify *, unsigned version,
                                 const Release *);
int update_notify_check(UpdateNotify *, Fetch);
int update_notify_available(const UpdateNotify *);
int update_notify_take_toast(UpdateNotify *, int tate, char *out, size_t cap);
const char *install_release(Release *, Fetch, void *, uint64_t);
int select_image(void *, size_t *);
int confirm_image(unsigned);
int github_fetch(const char *, void *, size_t);
int github_fetch_bg(const char *, void *, size_t, int own_net,
                    int (*poll)(unsigned));
int github_config(void);
int staged_image(const Release *, void *);
