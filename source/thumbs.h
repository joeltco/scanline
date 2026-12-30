#ifndef MENU240_THUMBS_H
#define MENU240_THUMBS_H
#include <stdbool.h>
#include <stdint.h>
#include "launch.h"

enum { THUMB_W = 104, THUMB_H = 78, TATE_THUMB_W = 96 };
void thumbs_close(void);
/* NULL title hides the panel. Call once per frame, including during repeat. */
void thumbs_update(int core, const char *title, bool moving);
bool thumbs_loading(void);
bool thumbs_blit(unsigned slot, uint32_t *dst, unsigned stride);
bool thumbs_blit_tate(unsigned slot, uint32_t *fb, int u0, int v0);
#endif
