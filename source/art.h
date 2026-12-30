#pragma once
#include "thumbs.h"
#define ART_DIR "sd:/menu240/thumbs/cache"
#define ART_NAME 240
typedef struct {
  uint32_t palette[256];
  uint8_t pixels[THUMB_W * THUMB_H];
} image_t;
typedef struct {
  char name[ART_NAME];
  uint64_t key;
  unsigned mask;
} match_t;
match_t art_match(int core, const char *path);
void art_path(char *dest, uint64_t key, int slot);
unsigned art_missing(int core, const char *title, match_t m);
void thumbs_game(int core, const char *title, const char *path, bool moving);
typedef struct {
  _Atomic int stop, done, checked, saved, missed, requests;
  const char *result;
} art_job;
extern art_job art;
void *art_run(void *arg);
int art_fetch(const char *path, void *data, size_t cap);
void art_disconnect(void);
