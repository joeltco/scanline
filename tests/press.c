#include <assert.h>
#include <stdio.h>
#include "../source/press.h"

static press_t p;
static int run(int frames, unsigned id, uint32_t held)
{
	int hit = 0;
	while (frames--) hit |= press_update(&p, id, held);
	return hit;
}

int main(void)
{
	assert(!run(3600, 0, ~0u));                    /* nothing connected */
	assert(!run(3600, 1, 0));                      /* idle for a minute */
	assert(run(2, 1, 8));                          /* fresh press */
	memset(&p, 0, sizeof(p));
	assert(!run(3600, 1, ~0u));                    /* stuck or held since power-on */
	assert(!run(29, 1, 0) && !run(60, 1, 8));      /* too soon after release */
	assert(!run(30, 1, 0) && run(2, 1, 8));        /* released, then pressed */
	memset(&p, 0, sizeof(p));
	run(60, 1, 0);
	for (int i = 0; i < 100; i++) assert(!run(1, 1, 8) && !run(7, 1, 0));   /* blips */
	run(60, 1, 0);
	for (int i = 0; i < 3600; i++) assert(!run(1, 1, i & 1 ? 0xffff0000u : 0)); /* floating */
	memset(&p, 0, sizeof(p));
	run(60, 1, 0);
	assert(!run(60, 3, 0xffff0000u));              /* extension appears with bits set */
	assert(!run(60, 0, 0) && !run(60, 1, 8));      /* reconnect with a button down */
	memset(&p, 0, sizeof(p));
	run(40, 1, 0x80);
	assert(run(2, 1, 0x88));                       /* a stuck bit does not block others */
	puts("Title input filter: all cases passed");
	return 0;
}
