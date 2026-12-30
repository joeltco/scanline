#ifndef MENU240_PRESS_H
#define MENU240_PRESS_H
#include <stdint.h>
#include <string.h>

/* Opening screen input filter, one per controller. A button only counts when
   it was seen released for PRESS_SETTLE frames in a row and then stays down for
   PRESS_HOLD frames. Buttons that are stuck, floating, already held when the
   controller appears, or blip while it syncs never count. */
#define PRESS_SETTLE 30
#define PRESS_HOLD 2
typedef struct { unsigned id; uint8_t up[32], down[32]; } press_t;

/* id is 0 when nothing is connected. A new id (another extension, another
   controller) starts over. */
static inline int press_update(press_t *p, unsigned id, uint32_t held)
{
	if (p->id != id) { memset(p, 0, sizeof(*p)); p->id = id; }
	if (!id) return 0;
	int hit = 0;
	for (int i = 0; i < 32; i++) {
		if (held >> i & 1) {
			if (p->up[i] < PRESS_SETTLE) p->up[i] = 0;
			else if (++p->down[i] >= PRESS_HOLD) { p->down[i] = PRESS_HOLD; hit = 1; }
		} else if (p->down[i]) {
			p->down[i] = 0;
			p->up[i] = 1;
		} else if (p->up[i] < PRESS_SETTLE) p->up[i]++;
	}
	return hit;
}
#endif
