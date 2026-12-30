#include "../source/menu_nav.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
	assert(T_COUNT == 2);
	for (int view = 0; view < T_COUNT; ++view) {
		int other = view == T_GAMES ? T_SYSTEM : T_GAMES;
		assert(menu_view(view, K_TABL) == other);
		assert(menu_view(view, K_TABR) == other);
		assert(menu_view(view, K_TABL | K_TABR) == other);
		assert(menu_view(view, K_TABR | K_B) == other);
		assert(menu_view(view, K_LEFT) == view);
		assert(menu_view(view, K_RIGHT) == view);
		assert(menu_view(view, K_A) == view);
		assert(menu_view(view, K_B) == T_GAMES);
		assert(restored_view(saved_view(view)) == view);
	}
	assert(saved_view(T_GAMES) == 0 && saved_view(T_SYSTEM) == 3);
	assert(restored_view(1) == -1 && restored_view(2) == -1);
	assert(restored_view(-1) == -1 && restored_view(4) == -1);
	puts("Games/System navigation and saved views passed");
}
