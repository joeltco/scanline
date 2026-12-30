#include "../source/menu_nav.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
	assert(T_COUNT == 2);
	for (int view = 0; view < T_COUNT; ++view) {
		int other = view == T_GAMES ? T_SYSTEM : T_GAMES;
		/* Only Select toggles between T_GAMES and T_SYSTEM. */
		assert(menu_view(view, K_SELECT) == other);
		assert(menu_view(view, K_SELECT | K_B) == other);
		assert(menu_view(view, K_SELECT | K_TABL) == other);
		assert(menu_view(view, K_SELECT | K_TABR) == other);

		/* L, R, Start/Home, Plus, ZL, ZR, D-pad, and A must NEVER open or toggle T_SYSTEM. */
		assert(menu_view(view, K_TABL) == view);
		assert(menu_view(view, K_TABR) == view);
		assert(menu_view(view, K_TABL | K_TABR) == view);
		assert(menu_view(view, K_HOME) == view);
		assert(menu_view(view, K_START) == view);
		assert(menu_view(view, K_ZL) == view);
		assert(menu_view(view, K_ZR) == view);
		assert(menu_view(view, K_LEFT) == view);
		assert(menu_view(view, K_RIGHT) == view);
		assert(menu_view(view, K_A) == view);

		/* Back returns cleanly from T_SYSTEM to T_GAMES, and keeps T_GAMES on T_GAMES. */
		assert(menu_view(view, K_B) == T_GAMES);
		assert(menu_view(view, K_TABR | K_B) == T_GAMES);
		assert(restored_view(saved_view(view)) == view);
	}
	assert(saved_view(T_GAMES) == 0 && saved_view(T_SYSTEM) == 3);
	assert(restored_view(1) == -1 && restored_view(2) == -1);
	assert(restored_view(-1) == -1 && restored_view(4) == -1);

	/* Root Back -> Title Screen triggers ONLY on T_GAMES at root (library < 0, folder == 0). */
	assert(menu_root_back_to_title(T_GAMES, -1, 0, K_B) == 1);
	assert(menu_root_back_to_title(T_GAMES, -1, 0, K_B | K_TABL) == 1);
	assert(menu_root_back_to_title(T_GAMES, -1, 0, K_B | K_SELECT) == 0);
	assert(menu_root_back_to_title(T_GAMES, -1, 0, K_A) == 0);
	assert(menu_root_back_to_title(T_GAMES, -1, 0, K_SELECT) == 0);
	assert(menu_root_back_to_title(T_GAMES, -1, 0, K_TABL) == 0);
	assert(menu_root_back_to_title(T_GAMES, -1, 0, K_TABR) == 0);
	assert(menu_root_back_to_title(T_GAMES, 0, 0, K_B) == 0);
	assert(menu_root_back_to_title(T_GAMES, 1, 1, K_B) == 0);
	assert(menu_root_back_to_title(T_GAMES, -1, 1, K_B) == 0);
	assert(menu_root_back_to_title(T_SYSTEM, -1, 0, K_B) == 0);

	/* Silent Title Screen BGM gating: NEVER allow BGM while on Title Screen or when gated off. */
	assert(menu_bgm_should_play(1, 1, 1, 1) == 0);
	assert(menu_bgm_should_play(1, 0, 1, 1) == 0);
	assert(menu_bgm_should_play(0, 0, 1, 1) == 0);
	assert(menu_bgm_should_play(0, 1, 0, 1) == 0);
	assert(menu_bgm_should_play(0, 1, 1, 0) == 0);
	assert(menu_bgm_should_play(0, 1, 1, 1) == 1);

	puts("Select-only System, root Back->Title, BGM gating, and saved views passed");
}
