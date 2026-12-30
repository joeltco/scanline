#include "../../source/menu_nav.h"
#include "../../source/usbpad.h"
#include <assert.h>
#include <stdio.h>

_Static_assert((int)USBPAD_ZL == K_ZL && (int)USBPAD_ZR == K_ZR &&
               (int)USBPAD_SELECT == K_SELECT && (int)USBPAD_START == K_START, "key layout");

int main(void)
{
	rail_t r = {0};
	assert(rail_jump(&r, 0, 0, K_ZR) == 0);
	for (int c = 0; c < 26; c++) {
		assert(rail_bucket('a' + c) == c + 1);
		assert(rail_bucket('A' + c) == c + 1);
	}
	assert(!rail_bucket('9') && !rail_bucket('!') && !rail_bucket(0xff));
	rail_add(&r, 0, 'm');
	rail_add(&r, 1, 'M');
	assert(rail_jump(&r, 1, 'M', K_ZL) == 1);
	assert(rail_jump(&r, 1, 'M', K_ZR) == 1);
	rail_add(&r, 2, 'b');
	assert(rail_jump(&r, 1, 'M', K_ZR) == 2);
	assert(rail_jump(&r, 2, 'b', K_ZL) == 0);
	rail_add(&r, 3, '!');
	rail_add(&r, 4, '2');
	rail_add(&r, 5, 'Z');
	assert(rail_jump(&r, 4, '2', K_ZR) == 2);
	assert(rail_jump(&r, 3, '!', K_ZL) == 5);
	assert(rail_jump(&r, 5, 'Z', K_ZR) == 3);
	assert(rail_jump(&r, 5, 'Z', K_ZL) == 0);
	assert(rail_jump(&r, 2, 'b', K_ZR) == 0);
	assert(rail_jump(&r, 2, 'b', K_ZL) == 3);
	assert(rail_jump(&r, 1, 'M', K_JUMP) == 1);
	assert(rail_jump(&r, 1, 'M', K_A | K_ZR) == 1);
	assert(rail_jump(&r, 1, 'M', K_TABL | K_ZL) == 1);
	assert(rail_jump(&r, 1, 'M', K_SELECT | K_ZL) == 1);
	assert(menu_view(T_GAMES, K_TABR | K_ZR) == T_GAMES);
	assert(menu_view(T_SYSTEM, K_TABL | K_ZL) == T_SYSTEM);
	assert(menu_view(T_GAMES, K_SELECT | K_ZR) == T_SYSTEM);
	assert(menu_view(T_SYSTEM, K_SELECT | K_ZL) == T_GAMES);
	assert(menu_view(T_GAMES, K_ZL) == T_GAMES);
	assert(menu_view(T_SYSTEM, K_ZR) == T_SYSTEM);

	int timer = 0;
	assert(jump_event(K_ZR, 0, &timer) == K_ZR);
	for (int i = 1; i <= 42; ++i)
		assert(jump_event(K_ZR, K_ZR, &timer) == (i == 24 || i == 33 || i == 42 ? K_ZR : 0));
	assert(jump_event(K_ZL, K_ZR, &timer) == K_ZL);
	assert(!jump_event(K_JUMP, K_ZL, &timer));
	assert(!jump_event(K_ZL, K_JUMP, &timer));
	assert(!jump_event(0, K_ZL, &timer));
	assert(jump_event(K_ZL, 0, &timer) == K_ZL);
	puts("Letter jumps and repeat passed");
}
