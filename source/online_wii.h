/* Wii runtime glue for Scanline Online (included by source/main.c). */
#if !defined(FORWARDER) && !defined(GECKO_BOOT)
#include "online_ui.h"
#include <ogc/lwp_watchdog.h>

static int read_online_held(void)
{
	int k = read_held();
	/* Read extended Online buttons (+, -, 1, 2, X, Y) without mutating main menu maps. */
	for (int ch = 0; ch < 4; ch++) {
		u32 wtype = 0;
		if (WPAD_Probe(ch, &wtype) == WPAD_ERR_NONE) {
			u32 b = remote_buttons(ch, wtype);
			if (b & WPAD_BUTTON_PLUS)  k |= OK_PLUS;
			if (b & WPAD_BUTTON_MINUS) k |= OK_MINUS;
			if (b & WPAD_BUTTON_1)     k |= OK_ONE;
			if (b & WPAD_BUTTON_2)     k |= OK_TWO;
			if (wtype == WPAD_EXP_CLASSIC) {
				if (b & WPAD_CLASSIC_BUTTON_PLUS)  k |= OK_PLUS;
				if (b & WPAD_CLASSIC_BUTTON_MINUS) k |= OK_MINUS;
				if (b & WPAD_CLASSIC_BUTTON_X)     k |= OK_ONE;
				if (b & WPAD_CLASSIC_BUTTON_Y)     k |= OK_TWO;
			}
		}
		if (last_pad_ok & (1u << ch)) {
			u16 p = PAD_ButtonsHeld(ch);
			if (p & PAD_BUTTON_START) k |= OK_PLUS;
			if (p & PAD_TRIGGER_Z)    k |= OK_MINUS;
			if (p & PAD_BUTTON_X)     k |= OK_ONE;
			if (p & PAD_BUTTON_Y)     k |= OK_TWO;
		}
	}
	{
		int uex = usbpad_extra();
		if (uex & USBPAD_X) k |= OK_ONE;
		if (uex & USBPAD_Y) k |= OK_TWO;
		if (k & K_START)  k |= OK_PLUS;
		if (k & K_SELECT) k |= OK_MINUS;
	}
	return k;
}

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

static int read_online_keys(int held, int *prev, int *rep)
{
	int down = held & ~(*prev);
	int dirs = held & (OK_UP | OK_DOWN | OK_LEFT | OK_RIGHT);
	if (dirs && dirs == ((*prev) & (OK_UP | OK_DOWN | OK_LEFT | OK_RIGHT))) {
		if (++(*rep) >= 15 && (*rep) % ((*rep) >= 50 ? 2 : 3) == 0) down |= dirs;
	} else {
		*rep = 0;
	}
	*prev = held;
	/* When PLUS/MINUS are pressed on Wiimote, prefer PLUS/MINUS over TABR/TABL inside Online. */
	if (down & OK_PLUS)  down &= ~OK_TABR;
	if (down & OK_MINUS) down &= ~OK_TABL;
	return down;
}

static const char *online_pad_label(void)
{
	if (active_pad == PAD_USB || usbpad_count() > 0) return "USB PAD";
	if (active_pad == PAD_GC || last_pad_ok) return "GC PAD";
	return "WII PAD";
}

static void run_online_menu_ex(enum core host_core, const char *host_title,
                               const char *host_rom_path, const char *host_patch_path,
                               bool start_private, const char *showcase_mode, bool tate_ui)
{
	bg_update_cancel();
	if (wiilink_busy()) {
		strcpy(message, "WIILINK BUSY");
		message_timer = 180;
		return;
	}
	wiilink_before_sd_io();
	wiilink_shutdown();

	splash(tate_ui ? "TATE ONLINE" : "SCANLINE ONLINE",
	       tate_ui ? "LOADING TATE LOBBIES..." : "LOADING ONLINE LOBBIES...");
	online_ui_t *ui = calloc(1, sizeof *ui);
	if (!ui) {
		wiilink_init();
		wiilink_after_sd_io();
		strcpy(message, "OUT OF MEMORY");
		message_timer = 180;
		return;
	}

	online_ui_init(ui, sd_ok != 0, online_pad_label());
	online_ui_set_tate_mode(ui, tate_ui);
	bool is_demo = false;
	if (showcase_mode && !strncmp(showcase_mode, "demo:", 5)) {
		is_demo = true;
		const char *which = showcase_mode + 5;
		if (!strncmp(which, "lounge-", 7) || !strncmp(which, "tate-lounge-", 12)) {
			online_ui_load_demo_lounge_state(ui, which);
		} else if (!strcmp(which, "tate-lobbies") || !strcmp(which, "tate-waiting") ||
		    !strcmp(which, "tate-code") || !strcmp(which, "tate-host") ||
		    !strcmp(which, "tate-tag") || !strcmp(which, "tate-pause")) {
			online_ui_load_demo_tate_state(ui, which);
		} else if (!strcmp(which, "horiz-dynamic")) {
			online_ui_load_demo_horiz_dynamic_state(ui);
		} else if (!strcmp(which, "arcade-lobbies") || !strcmp(which, "arcade-waiting")) {
			online_ui_load_demo_arcade_state(ui, which);
		} else if (!strcmp(which, "genesis-lobbies") || !strcmp(which, "genesis-waiting")) {
			online_ui_load_demo_genesis_state(ui, which);
		} else if (!strcmp(which, "snes-lobbies") || !strcmp(which, "snes-waiting")) {
			online_ui_load_demo_snes_state(ui, which);
		} else if (!strcmp(which, "mod-lobbies") || !strcmp(which, "patch-picker") ||
		    !strcmp(which, "host-patch")) {
			online_ui_load_demo_mod_state(ui, which);
		} else {
			online_ui_load_demo_state(ui);
			if (!strcmp(which, "waiting")) ui->screen = ONLINE_SCR_WAITING;
			else if (!strcmp(which, "tag")) { ui->screen = ONLINE_SCR_TAG_SETUP; ui->tab = ONLINE_TAB_PROFILE; }
			else if (!strcmp(which, "pause")) ui->screen = ONLINE_SCR_PAUSE;
			else { ui->screen = ONLINE_SCR_LOBBIES; ui->tab = ONLINE_TAB_LOBBIES; }
		}
	} else {
		online_ui_connect_and_refresh(ui);
		if (showcase_mode && !strcmp(showcase_mode, "live:lounge-roundtrip")) {
			ui->screen = ONLINE_SCR_LOBBIES;
			ui->tab = ONLINE_TAB_CHAT;
			ui->chat_on_room = false;
			ui->chat_unread = 0;
			char marker[64];
			snprintf(marker, sizeof marker, "BEARSSL-DOLPHIN-RT-%04X", (unsigned)(gettime() & 0xFFFFu));
			uint32_t before_id = ui->lobby_chat.next_id;
			bool sent_ok = ui->connected && online_ui_send_chat_line(ui, marker, true);
			/* Reset cursor to before_id and re-poll GET /v1/lounge?since=before_id over BearSSL TLS */
			ui->lobby_chat.next_id = before_id;
			online_ui_poll_lounge(ui);
			bool recv_ok = false;
			for (int i = 0; i < ui->lobby_chat.count; i++) {
				if (strstr(ui->lobby_chat.msgs[i].text, marker)) {
					recv_ok = true;
					break;
				}
			}
			if (sd_ok) {
				FILE *rf = fopen("sd:/menu240/lounge_roundtrip.txt", "wb");
				if (rf) {
					fprintf(rf, "connected=%d auth=%d sent=%d recv=%d online=%d marker=%s ann=%s err=%s\n",
					        ui->connected ? 1 : 0, ui->authenticated ? 1 : 0,
					        sent_ok ? 1 : 0, recv_ok ? 1 : 0,
					        ui->online_player_count, marker,
					        ui->lounge_announcement, ui->client.last_error_msg);
					fclose(rf);
				}
			}
		} else if (showcase_mode && !strcmp(showcase_mode, "waiting")) ui->screen = ONLINE_SCR_WAITING;
		else if (showcase_mode && !strcmp(showcase_mode, "tag")) { ui->screen = ONLINE_SCR_TAG_SETUP; ui->tab = ONLINE_TAB_PROFILE; }
		else if (showcase_mode && !strcmp(showcase_mode, "pause")) ui->screen = ONLINE_SCR_PAUSE;
		else if (showcase_mode && !strcmp(showcase_mode, "patch-picker")) {
			ui->screen = ONLINE_SCR_LOBBIES;
			ui->tab = ONLINE_TAB_LOBBIES;
			ui->popup = ONLINE_POPUP_PATCH_PICKER;
			ui->patch_picker_sel = ui->patches.count > 0 ? 1 : 0;
		}
		if (host_rom_path && *host_rom_path) {
			online_ui_open_host_for_game(ui, host_core, host_title, host_rom_path, host_patch_path);
			ui->host_private = start_private;
		}
	}

	int prev = read_online_held();
	int rep = 0;
	int rel = 0;
	unsigned hb_ticks = 0;

	while (!power_req && !reset_req && !ui->exit_requested) {
		online_canvas_t canvas;
		online_canvas_init(&canvas, fb, false);
		canvas.rot90 = online_ui_is_rot90(ui);
		online_ui_draw(ui, &canvas);
		flip();

		int held = read_online_held();
		int k = read_online_keys(held, &prev, &rep);
		if (rel < 3) {
			if (held & (OK_A | OK_B)) rel = 0;
			else rel++;
			k &= ~(OK_A | OK_B);
		}

		if (k & (OK_UP | OK_DOWN | OK_LEFT | OK_RIGHT | OK_TABL | OK_TABR))
			audio_play_sfx(SFX_SCROLL);
		else if (k & (OK_A | OK_PLUS | OK_ONE))
			audio_play_sfx(SFX_SELECT);
		else if (k & (OK_B | OK_MINUS | OK_TWO))
			audio_play_sfx(SFX_CANCEL);

		online_ui_handle_input(ui, k, !is_demo);

		/* Drain IOS58 USB HID boot-protocol keyboard events into Lounge UI */
		{
			usbkey_event_t kev;
			while (usbkey_pop(&kev)) {
				online_ui_handle_key(ui, &kev, !is_demo);
			}
		}

		if (!is_demo && ui->connected) {
			if (ui->authenticated && ui->in_room && ++ui->poll_ticks >= 90) {
				ui->poll_ticks = 0;
				online_ui_poll_waiting_room(ui);
			}
			unsigned lounge_interval = (ui->tab == ONLINE_TAB_CHAT) ? 180u : 300u;
			if (!online_ui_is_typing(ui) && ++ui->lounge_poll_ticks >= lounge_interval) {
				ui->lounge_poll_ticks = 0;
				online_ui_poll_lounge(ui);
			}
			if (++hb_ticks >= 1800) {
				hb_ticks = 0;
				if (ui->authenticated) online_client_heartbeat(&ui->client);
				online_ui_lounge_heartbeat(ui);
			}
		}

		if (ui->launch_ready) {
			command_t cmd = ui->launch_cmd;
			char title[64];
			bool is_snes = !strcasecmp(ui->active_room.engine, "snes9xgx") ||
			               !strcasecmp(ui->active_room.system, "snes");
			bool is_gen  = !strcasecmp(ui->active_room.engine, "genplus-gx") ||
			               !strcasecmp(ui->active_room.system, "genesis");
			bool is_tate = !strcasecmp(ui->active_room.system, "tate");
			bool is_arc  = !strcasecmp(ui->active_room.system, "arcade");
			snprintf(title, sizeof title, "%s", ui->active_room.title);
			online_ui_free(ui);
			free(ui);
			splash(is_tate ? "LAUNCHING TATE"
			       : (is_arc ? "LAUNCHING ARCADE"
			       : (is_gen ? "LAUNCHING GENPLUS-GX"
			       : (is_snes ? "LAUNCHING SNES9XGX" : "LAUNCHING FCEUGX"))), title);
			const char *err = launch_dol(&cmd, true);
			audio_play_sfx(SFX_CANCEL);
			snprintf(message, sizeof message, "ONLINE: %.28s", err ? err : "LAUNCH FAILED");
			message_timer = 300;
			wiilink_init();
			wiilink_after_sd_io();
			ab_swap_guard = true;
			wake_release = RELEASE_FRAMES;
			return;
		}
	}

	online_ui_free(ui);
	free(ui);
	wiilink_init();
	wiilink_after_sd_io();
	ab_swap_guard = true;
	wake_release = RELEASE_FRAMES;
}

static void run_online_menu(const char *host_rom_path, bool start_private, const char *showcase_mode)
{
	run_online_menu_ex(CORES, NULL, host_rom_path, NULL, start_private, showcase_mode, tate_mode());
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

static void run_game_action_popup_with_gp(entry_t *e, game_popup_t *gp,
                                          game_popup_view_t initial_view, bool showcase_loop)
{
	gp->view = initial_view;
	if (initial_view == GAME_POPUP_VIEW_MODS) {
		gp->browse_all = false;
		gp->mod_sel = 0;
		gp->mod_top = 0;
	}

	int prev = read_online_held();
	int rep = 0;
	int rel = 0;

	while (!power_req && !reset_req && gp->result == GAME_POPUP_RES_OPEN) {
		wiilink_service();
		draw();
		online_canvas_t canvas;
		online_canvas_init(&canvas, fb, false);
		canvas.rot90 = tate_mode();
		game_popup_draw(gp, &canvas, true);
		flip();

		int held = read_online_held();
		int k = read_online_keys(held, &prev, &rep);
		if (rel < 2) {
			if (held & (OK_A | OK_B)) rel = 0;
			else rel++;
			k &= ~(OK_A | OK_B);
		}
		if (showcase_loop) continue;

		if (k & (OK_UP | OK_DOWN | OK_LEFT | OK_RIGHT))
			audio_play_sfx(SFX_SCROLL);
		else if (k & (OK_A | OK_PLUS | OK_ONE))
			audio_play_sfx(SFX_SELECT);
		else if (k & OK_B)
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
		if (!online_patch_prepare_offline_launch((enum core)library, e->path, patch_path,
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
	} else if (res == GAME_POPUP_RES_PLAY_ONLINE) {
		run_online_menu_ex((enum core)library, e->name, e->path, NULL, false, NULL, tate_mode());
	} else if (res == GAME_POPUP_RES_HOST_MOD) {
		run_online_menu_ex((enum core)library, e->name, e->path, patch_path, false, NULL, tate_mode());
	}
	ab_swap_guard = true;
	wake_release = RELEASE_FRAMES;
	held_prev = read_held();
}

static void run_game_action_popup_ex(entry_t *e, game_popup_view_t initial_view, bool showcase_loop)
{
	if (!e || e->action != A_GAME || library < 0 || library >= CORES) return;
	game_popup_t *gp = calloc(1, sizeof *gp);
	if (!gp) {
		strcpy(message, "OUT OF MEMORY");
		message_timer = 180;
		return;
	}
	game_popup_init(gp, (enum core)library, e->name, e->path, e->detail, sd_ok != 0);
	run_game_action_popup_with_gp(e, gp, initial_view, showcase_loop);
}

static void run_game_action_popup(entry_t *e)
{
	run_game_action_popup_ex(e, GAME_POPUP_VIEW_ACTIONS, false);
}

/* Option 1: pressing A on a game opens the Game Action Popup when the game has
   >= 1 matching patch in sd:/patches/<system>/ OR belongs to an Online system.
   Offline-only games with 0 matching patches return false and launch directly. */
static bool maybe_open_game_action_popup_on_a(entry_t *e)
{
	if (!e || e->action != A_GAME || library < 0 || library >= CORES) return false;
	enum core core = (enum core)library;
	if (!game_popup_core_has_online(core) && (!sd_ok || !online_patch_system_slug(core)))
		return false;

	game_popup_t *gp = calloc(1, sizeof *gp);
	if (!gp) return false;
	game_popup_init(gp, core, e->name, e->path, e->detail, sd_ok != 0);
	if (!game_popup_should_open_on_a(gp)) {
		game_popup_free(gp);
		free(gp);
		return false;
	}
	run_game_action_popup_with_gp(e, gp, GAME_POPUP_VIEW_ACTIONS, false);
	return true;
}

static bool maybe_run_online_showcase(void)
{
	if (!sd_ok) return false;
	FILE *f = fopen("sd:/menu240/online_showcase.txt", "rb");
	if (!f) return false;
	char mode[32] = {0};
	size_t n = fread(mode, 1, sizeof mode - 1, f);
	fclose(f);
	while (n && (mode[n - 1] == '\n' || mode[n - 1] == '\r' || mode[n - 1] == ' '))
		mode[--n] = 0;
	if (!mode[0]) return false;

	if (!strcmp(mode, "demo:update-horiz") || !strcmp(mode, "demo:update-horiz-bar") ||
	    !strcmp(mode, "demo:update-sys-horiz") || !strcmp(mode, "demo:update-tate") ||
	    !strcmp(mode, "demo:update-tate-bar") || !strcmp(mode, "demo:update-sys-tate")) {
		bool is_tate = (!strcmp(mode, "demo:update-tate") ||
		                !strcmp(mode, "demo:update-tate-bar") ||
		                !strcmp(mode, "demo:update-sys-tate"));
		bool is_sys = (!strcmp(mode, "demo:update-sys-horiz") ||
		               !strcmp(mode, "demo:update-sys-tate"));
		bool show_toast = (!strcmp(mode, "demo:update-horiz") ||
		                   !strcmp(mode, "demo:update-tate"));
		bg_upd_showcase_active = true;
		bg_upd_started_once = true;
		update_notify_set_available(&bg_upd_notify, BUILD_ID + 1u, NULL);
		bg_upd_notify.toast_pending = 0;
		update_toast_timer = show_toast ? 36000 : 0;
		if (is_tate) games(ARCADE_TATE, 0, true);
		else games(-1, 0, true);
		tab = is_sys ? T_SYSTEM : T_GAMES;
		if (is_sys) {
			list_t *sl = &lists[T_SYSTEM];
			for (int i = 0; i < sl->n; i++) {
				if (sl->e[i].action == A_UPDATE) {
					sl->sel = i;
					break;
				}
			}
		}
		while (!power_req && !reset_req) {
			draw();
			flip();
		}
		return true;
	}

	if (!strcmp(mode, "demo:game-action") || !strcmp(mode, "demo:mods-picker") ||
	    !strcmp(mode, "demo:snes-game-action") || !strcmp(mode, "demo:snes-mods-picker") ||
	    !strcmp(mode, "demo:genesis-game-action") || !strcmp(mode, "demo:genesis-mods-picker") ||
	    !strcmp(mode, "demo:arcade-game-action") || !strcmp(mode, "demo:tate-game-action")) {
		bool is_arc  = !strcmp(mode, "demo:arcade-game-action");
		bool is_tate = !strcmp(mode, "demo:tate-game-action");
		bool is_gen  = (!strcmp(mode, "demo:genesis-game-action") ||
		                !strcmp(mode, "demo:genesis-mods-picker"));
		bool is_snes = (!strcmp(mode, "demo:snes-game-action") ||
		                !strcmp(mode, "demo:snes-mods-picker"));
		bool show_mods = (!strcmp(mode, "demo:mods-picker") ||
		                  !strcmp(mode, "demo:snes-mods-picker") ||
		                  !strcmp(mode, "demo:genesis-mods-picker"));
		tab = T_GAMES;
		games(is_tate ? ARCADE_TATE
		      : (is_arc ? ARCADE
		      : (is_gen ? GENESIS : (is_snes ? SNES : NES))),
		      is_arc ? 1 : 0, true);
		list_t *l = &lists[T_GAMES];
		int pick = -1;
		for (int i = 0; i < l->n; i++) {
			if (l->e[i].action == A_GAME) {
				if (pick < 0) pick = i;
				if (is_arc && (!strncasecmp(l->e[i].name, "Marvel", 6) || !strcasecmp(l->e[i].name, "mvsc"))) {
					pick = i;
					break;
				}
				if (is_tate && (!strncasecmp(l->e[i].name, "DoDonPachi", 10) || !strcasecmp(l->e[i].name, "ddonpach"))) {
					pick = i;
					break;
				}
				if (is_gen && !strncasecmp(l->e[i].name, "Sonic The Hedgehog 2", 20)) {
					pick = i;
					break;
				}
				if (is_snes && !strncasecmp(l->e[i].name, "Super Mario World", 17)) {
					pick = i;
					break;
				}
				if (!is_arc && !is_tate && !is_gen && !is_snes && !strncasecmp(l->e[i].name, "Super Mario Bros", 16)) {
					pick = i;
					break;
				}
			}
		}
		if (pick >= 0) {
			l->sel = pick;
			run_game_action_popup_ex(&l->e[pick],
			                         show_mods ? GAME_POPUP_VIEW_MODS
			                                   : GAME_POPUP_VIEW_ACTIONS,
			                         true);
			return true;
		}
	}

	if (!strcmp(mode, "live:play-online-snes") || !strcmp(mode, "live:play-online-tate")) {
		bool is_tate = !strcmp(mode, "live:play-online-tate");
		tab = T_GAMES;
		games(is_tate ? ARCADE_TATE : SNES, 0, true);
		list_t *l = &lists[T_GAMES];
		int pick = -1;
		for (int i = 0; i < l->n; i++) {
			if (l->e[i].action == A_GAME) {
				if (pick < 0) pick = i;
				if (!is_tate && !strncasecmp(l->e[i].name, "Metal Warriors", 14)) {
					pick = i;
					break;
				}
				if (is_tate && (!strncasecmp(l->e[i].name, "DoDonPachi", 10) ||
				                !strcasecmp(l->e[i].name, "ddonpach"))) {
					pick = i;
					break;
				}
			}
		}
		if (pick >= 0) {
			l->sel = pick;
			run_online_menu_ex((enum core)library, l->e[pick].name, l->e[pick].path,
			                   NULL, false, NULL, is_tate);
			return true;
		}
	}

	if (!strncmp(mode, "demo:tate-", 10)) {
		tab = T_GAMES;
		library = ARCADE_TATE;
		run_online_menu_ex(CORES, NULL, NULL, NULL, false, mode, true);
		return true;
	}

	run_online_menu_ex(CORES, NULL, NULL, NULL, false, mode, false);
	return true;
}
#endif
