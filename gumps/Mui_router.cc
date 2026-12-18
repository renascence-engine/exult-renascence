/*
Copyright (C) 2026 The Exult Team

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
*/

#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif

#include "Mui_router.h"

#include "Configuration.h"
#include "Custom_bar.h"
#include "Gamemenu_gump.h"
#include "Gump_button.h"
#include "Gump_manager.h"
#include "Mui_book.h"
#include "Mui_cheats.h"
#include "Mui_game_menu.h"
#include "Mui_journey_log.h"
#include "Mui_options.h"
#include "Mui_quest_journal.h"
#include "Mui_theme.h"
#include "Mui_world_map.h"
#include "Text_gump.h"
#include "cheat.h"
#include "codexlog.h"
#include "exult.h"
#include "gamewin.h"
#include "mouse.h"
#include "questlog.h"
#include "worldmap.h"

#include <algorithm>

namespace Mui {
	std::string menu_style() {
		std::string style;
		// Reading does not create the key; classic is the default.
		config->value("config/gameplay/menu_style", style, "classic");
		if (style == "classic_enhanced") {
			// Alias of the stored value "ultima" (shown as Enhanced).
			return "ultima";
		}
		return style.empty() ? std::string("classic") : style;
	}

	std::string window_style(const char* window) {
		const std::string global = menu_style();
		if (!window || !*window) {
			return global;
		}
		// Reading does not create the key; "follow" (the default) uses the menu style.
		std::string style;
		config->value(std::string("config/gameplay/window_style/") + window, style, "follow");
		if (style == "classic_enhanced") {
			style = "ultima";
		}
		return style.empty() || style == "follow" ? global : style;
	}

	int menu_scale() {
		int pct = 100;
		config->value("config/gameplay/menu_scale", pct, 100);
		return std::clamp(pct, 50, 200);
	}

	int menu_opacity(int default_pct) {
		int pct = default_pct;
		config->value("config/gameplay/menu_opacity", pct, default_pct);
		pct = std::clamp(pct, 60, 100);
		return pct - pct % 5;
	}

	bool themed(const char* window) {
		const std::string style = window_style(window);
		if (style == "classic") {
			return false;
		}
		Game_window* gwin = Game_window::get_instance();
		if (!gwin || gwin->is_in_exult_menu()) {
			return false;
		}
		return Mui_theme::load(style) != nullptr;
	}

	bool open_game_menu() {
		if (!themed("gamemenu")) {
			return false;
		}
		Gump_manager* gman = Game_window::get_instance()->get_gump_man();
		bool          classic;
		{
			Mui_game_menu menu;
			gman->do_modal_gump(&menu, Mouse::hand);
			classic = menu.wants_classic();
		}
		if (classic && quitting_time == QUIT_TIME_NO) {
			// The style was set to classic in Options: go on there.
			Gamemenu_gump gmenu;
			gman->do_modal_gump(&gmenu, Mouse::hand);
		}
		return true;
	}

	bool open_options(const char* tab) {
		if (!themed("options")) {
			return false;
		}
		Game_window*       gwin = Game_window::get_instance();
		Mui_options_window options(tab);
		gwin->get_gump_man()->do_modal_gump(&options, Mouse::hand);
		gwin->set_all_dirty();
		return true;
	}

	bool open_journey_log(bool* restored, int mode) {
		if (restored) {
			*restored = false;
		}
		if (!themed("journey")) {
			return false;
		}
		Game_window*       gwin = Game_window::get_instance();
		Mui_journey_window log(
				mode == 1   ? Mui_journey_window::Mode::save_only
				: mode == 2 ? Mui_journey_window::Mode::load_only
							: Mui_journey_window::Mode::both);
		gwin->get_gump_man()->do_modal_gump(&log, Mouse::hand);
		gwin->set_all_dirty();
		if (restored) {
			*restored = log.restored_game();
		}
		return true;
	}

	bool books_themed() {
		std::string style;
		config->value("config/gameplay/books/style", style, "classic");
		return style == "themed" && themed("books");
	}

	bool read_book(Text_gump* book) {
		if (!book || !book->is_themed_view()) {
			return false;
		}
		Mui_book_window::read(book);
		return true;
	}

	bool open_quest_journal() {
		// Without quests.txt or codex.txt the window still opens and says there is no data.
		if (!themed("journal")) {
			return false;
		}
		Game_window* gwin = Game_window::get_instance();
		if (gwin->get_gump_man()->gumps_dont_pause_game()) {
			// "Pause while windows are open" is off: the journal stays open
			// over the running game. The same key closes it again.
			for (Mui_window* w : Mui_window::live_windows()) {
				if (auto* open = dynamic_cast<Mui_quest_window*>(w)) {
					open->close();
					return true;
				}
			}
			Quest_log::get_instance().evaluate();
			auto* live = new Mui_quest_window;
			live->set_live(true);
			gwin->get_gump_man()->add_gump(live);
			gwin->set_all_dirty();
			return true;
		}
		Quest_log::get_instance().evaluate();
		Mui_quest_window journal;
		gwin->get_gump_man()->do_modal_gump(&journal, Mouse::hand);
		gwin->set_all_dirty();
		return true;
	}

	bool open_world_map() {
		Game_window* gwin = Game_window::get_instance();
		World_map::get().refresh_config();
		if (!World_map::enabled() || !gwin || gwin->is_in_exult_menu() || !gwin->get_main_actor()) {
			return false;
		}
		Quest_log::get_instance().evaluate();    // Markers follow the journal's state.
		// feature/live-windows adds the journal's non-modal branch here at integration.
		Mui_world_map_window map;
		gwin->get_gump_man()->do_modal_gump(&map, Mouse::hand);
		gwin->set_all_dirty();
		return true;
	}

	bool open_cheats() {
		if (!themed("cheats") || !cheat() || !cheat.get_cheat_screen()) {
			return false;
		}
		Game_window*     gwin = Game_window::get_instance();
		Mui_cheat_window window;
		gwin->get_gump_man()->do_modal_gump(&window, Mouse::hand);
		gwin->set_all_dirty();
		return true;
	}

	bool open_doctor(const char* section) {
		Game_window* gwin = Game_window::get_instance();
		if (!cheat() || !cheat.get_cheat_screen() || !gwin || gwin->is_in_exult_menu()) {
			return false;
		}
		Mui_cheat_window window;
		window.select_section(section ? section : "doctor_checkup");
		gwin->get_gump_man()->do_modal_gump(&window, Mouse::hand);
		gwin->set_all_dirty();
		return true;
	}

	std::string cycle_menu_style() {
		const std::string cur  = menu_style();
		std::string       next = "classic";
		if (cur == "classic") {
			next = "ultima";
		} else if (cur == "ultima") {
			next = "modern";
		}
		config->set("config/gameplay/menu_style", next, true);
		Custom_bar::sync();
		return next;
	}
}    // namespace Mui
