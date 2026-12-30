#ifndef MENU240_BGM_H
#define MENU240_BGM_H
#include "sfx.h"
void audio_init(void);
void audio_play_sfx(sfx_id_t id);
void audio_shutdown(void);
void bgm_start(void);
void bgm_poll(void);
void bgm_begin_scan(void);
void bgm_end_scan(void);
int bgm_is_playing(void);
void bgm_stop(void);
#endif
