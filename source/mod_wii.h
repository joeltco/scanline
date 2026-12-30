/* Wii runtime glue for Offline Game Action Popup & Mod Picker (included by source/main.c). */
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
#include "mod_ui.h"

static bool game_popup_manual_btn_held(void)
{
	for (int ch = 0; ch < 4; ch++) {
		u32 wt = 0;
		if (WPAD_Probe(ch, &wt) == WPAD_ERR_NONE) {
			u32 b = remote_buttons(ch, wt);
			if (b & WPAD_BUTTON_1) return true;
			if (wt == WPAD_EXP_CLASSIC && (b & WPAD_CLASSIC_BUTTON_X)) return true;
		}
		if ((last_pad_ok & (1u << ch)) && (PAD_ButtonsHeld(ch) & PAD_BUTTON_X))
			return true;
	}
	return (usbpad_extra() & USBPAD_X) != 0;
}

static int read_popup_keys(int held, int *prev, int *rep)
{
	int down = held & ~(*prev);
	int dirs = held & (MP_UP | MP_DOWN | MP_LEFT | MP_RIGHT);
	if (dirs && dirs == ((*prev) & (MP_UP | MP_DOWN | MP_LEFT | MP_RIGHT))) {
		if (++(*rep) >= 15 && (*rep) % ((*rep) >= 50 ? 2 : 3) == 0) down |= dirs;
	} else {
		*rep = 0;
	}
	*prev = held;
	return down;
}

static void report_launch_error(entry_t *e, const char *error)
{
	audio_play_sfx(SFX_CANCEL);
	if (error && !strcmp(error, "MISSING DOL")) {
		const char *path = e->action == A_WARE ? GECKO_DOL :
		                   library == HOMEBREW ? e->path :
		                   systems[library].dol;
		snprintf(message, sizeof(message), "MISSING %.28s",
		         path ? path + 9 : library == PCFPS ? "PC FPS CORE" : "ARCADE CORE");
	} else {
		snprintf(message, sizeof(message), "%.36s", error ? error : "LAUNCH FAILED");
	}
	message_timer = 300;
}

static void run_game_action_popup_with_gp(entry_t *e, game_popup_t *gp)
{
	int prev = read_held();
	int rep = 0;
	int rel = 0;

	while (!power_req && !reset_req && gp->result == GAME_POPUP_RES_OPEN) {
		wiilink_service();
		draw();
		mod_canvas_t canvas;
		mod_canvas_init(&canvas, fb, false);
		canvas.rot90 = tate_mode();
		game_popup_draw(gp, &canvas, true);
		flip();

		int held = read_held();
		int k = read_popup_keys(held, &prev, &rep);
		if (rel < 2) {
			if (held & (MP_A | MP_B)) rel = 0;
			else rel++;
			k &= ~(MP_A | MP_B);
		}

		if (k & (MP_UP | MP_DOWN | MP_LEFT | MP_RIGHT))
			audio_play_sfx(SFX_SCROLL);
		else if (k & MP_A)
			audio_play_sfx(SFX_SELECT);
		else if (k & MP_B)
			audio_play_sfx(SFX_CANCEL);

		game_popup_handle_input(gp, k);
	}

	game_popup_result_t res = gp->result;
	char patch_path[ROM_PATH];
	char mod_label[64];
	snprintf(patch_path, sizeof patch_path, "%s", gp->chosen_patch_path);
	snprintf(mod_label, sizeof mod_label, "%s", gp->chosen_mod_label);
	game_popup_free(gp);
	free(gp);

	if (res == GAME_POPUP_RES_PLAY_CLEAN) {
		splash("LOADING", e->name);
		const char *error = launch_entry(e);
		report_launch_error(e, error);
	} else if (res == GAME_POPUP_RES_PLAY_MOD) {
		splash("SOFT-PATCHING", mod_label[0] ? mod_label : e->name);
		command_t cmd = {0};
		char cached[ROM_PATH];
		char perr[64] = {0};
		if (!mod_patch_prepare_offline_launch((enum core)library, e->path, patch_path,
		                                      e->name, mod_label, &cmd, cached,
		                                      NULL, NULL, NULL, perr)) {
			report_launch_error(e, perr[0] ? perr : "MOD PATCH FAILED");
			ab_swap_guard = true;
			wake_release = RELEASE_FRAMES;
			held_prev = read_held();
			return;
		}
		splash("LAUNCHING MOD", mod_label[0] ? mod_label : e->name);
		const char *error = launch_dol(&cmd, true);
		report_launch_error(e, error);
	}
	ab_swap_guard = true;
	wake_release = RELEASE_FRAMES;
	held_prev = read_held();
}

static void run_game_action_popup(entry_t *e)
{
	if (!e || e->action != A_GAME || library < 0 || library >= CORES) return;
	game_popup_t *gp = calloc(1, sizeof *gp);
	if (!gp) {
		strcpy(message, "OUT OF MEMORY");
		message_timer = 180;
		return;
	}
	game_popup_init(gp, (enum core)library, e->name, e->path, e->detail, sd_ok != 0);
	run_game_action_popup_with_gp(e, gp);
}

/* Pressing A on a game opens the Game Action Popup when >= 1 matching patch
 * exists in sd:/patches/<system>/; games with 0 matching mods launch directly. */
static bool maybe_open_game_action_popup_on_a(entry_t *e)
{
	if (!e || e->action != A_GAME || library < 0 || library >= CORES) return false;
	enum core core = (enum core)library;
	if (!sd_ok || !mod_patch_system_slug(core)) return false;

	game_popup_t *gp = calloc(1, sizeof *gp);
	if (!gp) return false;
	game_popup_init(gp, core, e->name, e->path, e->detail, true);
	if (!game_popup_should_open_on_a(gp)) {
		game_popup_free(gp);
		free(gp);
		return false;
	}
	run_game_action_popup_with_gp(e, gp);
	return true;
}
#endif
