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

#include "Mui_dialogue_test.h"

#include "Hires_body.h"
#include "Hires_face.h"
#include "Mui_dialogue.h"
#include "Mui_selftest.h"
#include "actors.h"
#include "conversation.h"
#include "game.h"
#include "gamewin.h"
#include "ucmachine.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace {
	// The keys that choose answers 0, 1, 2 ... (Usecode_internal::get_user_choice_num).
	constexpr const char option_keys[] = "123456789abcdefghijklmnopqrstuvwxyz";

	Conversation* conversation() {
		Usecode_machine* uc = Game_window::get_instance()->get_usecode();
		return uc ? uc->get_conversation() : nullptr;
	}

	bool same_text(const std::string& a, const std::string& b) {
		if (a.size() != b.size()) {
			return false;
		}
		for (size_t i = 0; i < a.size(); i++) {
			if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
				return false;
			}
		}
		return true;
	}

	bool all_digits(const std::string& s) {
		if (s.empty()) {
			return false;
		}
		for (const char c : s) {
			if (!std::isdigit(static_cast<unsigned char>(c))) {
				return false;
			}
		}
		return true;
	}

	// NPC by number, else the first NPC whose name matches (any case).
	Actor* find_npc(const std::string& spec) {
		Game_window* gwin = Game_window::get_instance();
		if (all_digits(spec)) {
			return gwin->get_npc(std::atol(spec.c_str()));
		}
		for (int i = 0; i < gwin->get_num_npcs(); i++) {
			Actor* npc = gwin->get_npc(i);
			if (npc && same_text(npc->get_npc_name(), spec)) {
				return npc;
			}
		}
		return nullptr;
	}

	std::string join(const std::vector<std::string>& items) {
		if (items.empty()) {
			return "-";
		}
		std::string out;
		for (const auto& item : items) {
			if (!out.empty()) {
				out += '|';
			}
			out += item;
		}
		return out;
	}

	const char* face_state(const Conversation::Conv_debug::Slot& slot) {
		if (!slot.used) {
			return "none";
		}
		return slot.drawable ? "shown" : "faceless";
	}

	void log_conversation(const Conversation::Conv_debug& d) {
		std::cout << "MUI-TEST info conv style " << d.style << " wait " << d.wait << " active " << d.active << std::endl;
		for (int i = 0; i < 2; i++) {
			const auto& s = d.slots[i];
			std::cout << "MUI-TEST info conv face " << i << " " << face_state(s) << " shape " << s.shape << " frame " << s.frame
					  << " npc " << s.npc_num << std::endl;
		}
		std::cout << "MUI-TEST info conv page \"" << d.page << "\"" << std::endl;
		std::cout << "MUI-TEST info conv answers " << join(d.answers) << std::endl;
		std::cout << "MUI-TEST info conv chosen \"" << d.last_choice << "\"" << std::endl;
	}

	void talk(const std::string& rest) {
		Game_window*     gwin = Game_window::get_instance();
		Usecode_machine* uc   = gwin->get_usecode();
		Actor*           npc  = find_npc(rest);
		if (!npc) {
			Mui_selftest::report(false, "talk " + rest, "no such NPC");
			return;
		}
		if (uc->get_num_faces_on_screen() > 0) {
			Mui_selftest::report(false, "talk " + rest, "a conversation is open");
			return;
		}
		std::cout << "MUI-TEST info talk " << rest << " (npc " << npc->get_npc_num() << ", usecode 0x" << std::hex
				  << npc->get_usecode() << std::dec << ")" << std::endl;
		// The event the Talk schedule sends when the NPC reaches the Avatar
		// (Talk_schedule in schedule.cc): SI's double click only starts it.
		const auto event = GAME_BG ? Usecode_machine::double_click : Usecode_machine::chat;
		const int  ret   = uc->call_usecode(npc->get_usecode(), npc, event);
		std::cout << "MUI-TEST info talk " << rest << " returned " << ret << std::endl;
	}

	// call-usecode lines that arrived while usecode was running (a conversation
	// waiting for a click or a choice). A nested call_usecode there wipes the
	// outer conversation's answers and could leave the interpreter without a
	// frame, so they run from the main loop once usecode has finished.
	std::vector<std::string>& pending_calls() {
		static std::vector<std::string> pending;
		return pending;
	}

	void call_usecode(const std::string& rest) {
		Game_window* gwin = Game_window::get_instance();
		if (gwin->get_usecode()->in_usecode()) {
			pending_calls().push_back(rest);
			std::cout << "MUI-TEST info call-usecode " << rest << " queued until usecode finishes" << std::endl;
			return;
		}
		std::istringstream args(rest);
		std::string        fn;
		std::string        who;
		args >> fn >> who;
		char*      end = nullptr;
		const long id  = std::strtol(fn.c_str(), &end, 0);
		if (fn.empty() || !end || *end) {
			Mui_selftest::report(false, "call-usecode " + rest, "bad function number");
			return;
		}
		Game_object* item = gwin->get_main_actor();
		if (!who.empty()) {
			item = find_npc(who);
			if (!item) {
				Mui_selftest::report(false, "call-usecode " + rest, "no such NPC");
				return;
			}
		}
		const int ret = gwin->get_usecode()->call_usecode(int(id), item, Usecode_machine::double_click);
		std::cout << "MUI-TEST info call-usecode " << rest << " returned " << ret << std::endl;
	}

	void choose_key(const std::string& text, const Conversation::Conv_debug& d) {
		for (size_t i = 0; i < d.answers.size(); i++) {
			if (d.answers[i] != text) {
				continue;
			}
			if (i >= sizeof(option_keys) - 1) {
				Mui_selftest::report(false, "conv-choose-key " + text, "no key for answer " + std::to_string(i));
				return;
			}
			std::cout << "MUI-TEST info conv-choose-key " << text << " = " << option_keys[i] << std::endl;
			Mui_selftest::press_key(option_keys[i], 0);
			return;
		}
		Mui_selftest::report(false, "conv-choose-key " + text, join(d.answers));
	}

	// Click the middle of a part of the themed view (Mui_dialogue::part_rect).
	void click_part(Mui_dialogue* view, const std::string& part) {
		TileRect r;
		if (!view->part_rect(part, r)) {
			Mui_selftest::report(false, "conv-click " + part, "no such part");
			return;
		}
		Game_window*  gwin = Game_window::get_instance();
		int           sx;
		int           sy;
		float         wx;
		float         wy;
		SDL_Renderer* rend = SDL_GetRenderer(gwin->get_win()->get_screen_window());
		if (!gwin->get_win()->layer_to_screen(view->get_layer(), r.x + r.w / 2, r.y + r.h / 2, sx, sy) || !rend
			|| !SDL_RenderCoordinatesToWindow(rend, float(sx), float(sy), &wx, &wy)) {
			Mui_selftest::report(false, "conv-click " + part, "unmappable");
			return;
		}
		std::cout << "MUI-TEST info conv-click " << part << std::endl;
		Mui_selftest::click_window(wx, wy, SDL_BUTTON_LEFT);
	}

	// A layer point of the view as SDL window coordinates.
	bool layer_to_window(Mui_dialogue* view, int lx, int ly, float& wx, float& wy) {
		Game_window*  gwin = Game_window::get_instance();
		int           sx;
		int           sy;
		SDL_Renderer* rend = SDL_GetRenderer(gwin->get_win()->get_screen_window());
		return gwin->get_win()->layer_to_screen(view->get_layer(), lx, ly, sx, sy) && rend
			   && SDL_RenderCoordinatesToWindow(rend, float(sx), float(sy), &wx, &wy);
	}

	// Press on the title bar (left of the X), move the pointer by (dx, dy) with the button held, release. The
	// pointer stays on the display, so a large move runs the window into the edge.
	void drag_title(Mui_dialogue* view, int dx, int dy) {
		TileRect t;
		TileRect panel;
		view->part_rect("title", t);
		view->part_rect("panel", panel);
		int lw = 0;
		int lh = 0;
		{
			Image_window* w = Game_window::get_instance()->get_win();
			lw              = w->get_display_width();
			lh              = w->get_display_height();
		}
		const int x0 = t.x + t.w / 4;
		const int y0 = t.y + t.h / 2;
		const int x1 = std::clamp(x0 + dx, 0, lw - 1);
		const int y1 = std::clamp(y0 + dy, 0, lh - 1);
		float     wx0;
		float     wy0;
		float     wx1;
		float     wy1;
		if (!layer_to_window(view, x0, y0, wx0, wy0) || !layer_to_window(view, x1, y1, wx1, wy1)) {
			Mui_selftest::report(false, "conv-drag " + std::to_string(dx) + " " + std::to_string(dy), "unmappable");
			return;
		}
		std::cout << "MUI-TEST info conv-drag from " << x0 << "," << y0 << " to " << x1 << "," << y1 << std::endl;
		Mui_selftest::mouse_event(wx0, wy0, 0, 0);
		Mui_selftest::mouse_event(wx0, wy0, 1, SDL_BUTTON_LEFT);
		Mui_selftest::mouse_event(wx1, wy1, 0, SDL_BUTTON_LEFT);
		Mui_selftest::mouse_event(wx1, wy1, 2, SDL_BUTTON_LEFT);
	}

	std::map<std::string, TileRect>& stored_panels() {
		static std::map<std::string, TileRect> m;
		return m;
	}

	// "@avatar" stands for the Avatar's name, "@npc:N" for the label of
	// NPC N (Actor::get_name), so scripts work in both games.
	std::string speaker_spec(const std::string& spec) {
		if (spec == "@avatar") {
			return Game_window::get_instance()->get_main_actor()->get_npc_name();
		}
		if (spec.compare(0, 5, "@npc:") == 0) {
			const Actor* npc = Game_window::get_instance()->get_npc(std::atol(spec.c_str() + 5));
			return npc ? npc->get_name() : std::string("(no such NPC)");
		}
		return spec;
	}

	// Push a wheel turn at the centre of the panel (dy > 0 = up).
	void wheel_panel(Mui_dialogue* view, int dy) {
		TileRect r;
		view->part_rect("panel", r);
		Game_window*  gwin = Game_window::get_instance();
		int           sx;
		int           sy;
		float         wx;
		float         wy;
		SDL_Renderer* rend = SDL_GetRenderer(gwin->get_win()->get_screen_window());
		if (!gwin->get_win()->layer_to_screen(view->get_layer(), r.x + r.w / 2, r.y + r.h / 2, sx, sy) || !rend
			|| !SDL_RenderCoordinatesToWindow(rend, float(sx), float(sy), &wx, &wy)) {
			Mui_selftest::report(false, "conv-wheel " + std::to_string(dy), "unmappable");
			return;
		}
		std::cout << "MUI-TEST info conv-wheel " << dy << std::endl;
		Mui_selftest::wheel_window(wx, wy, dy);
	}

	// expect-conv-history I|SPEAKER|SUBSTR: SPEAKER "-" = no label, "*" = any.
	void expect_history(const std::vector<Mui_dialogue::Entry>& hist, const std::string& rest) {
		const auto        b1   = rest.find('|');
		const auto        b2   = b1 == std::string::npos ? b1 : rest.find('|', b1 + 1);
		const int         i    = std::atoi(rest.substr(0, b1).c_str());
		const std::string spk  = b1 == std::string::npos ? "*" : rest.substr(b1 + 1, b2 - b1 - 1);
		const std::string want = b2 == std::string::npos ? std::string() : rest.substr(b2 + 1);
		if (i < 0 || i >= int(hist.size())) {
			Mui_selftest::report(false, "conv history " + rest, "(no entry, " + std::to_string(hist.size()) + " entries)");
			return;
		}
		const auto& e  = hist[size_t(i)];
		const bool  ok = (spk == "*" || (spk == "-" ? e.speaker.empty() : e.speaker == speaker_spec(spk)))
						&& e.text.find(want) != std::string::npos;
		Mui_selftest::report(
				ok, "conv history " + rest, "\"" + e.speaker + "\" " + (e.choice ? "chose " : "said ") + "\"" + e.text + "\"");
	}

	// Themed-only commands; false if cmd is not one of them.
	bool run_themed(const std::string& cmd, const std::string& rest, Mui_dialogue* view) {
		if (cmd != "expect-conv-speaker" && cmd != "expect-conv-page-log" && cmd != "expect-conv-pages-atleast"
			&& cmd != "conv-click" && cmd.compare(0, 19, "expect-conv-history") != 0 && cmd != "conv-wheel"
			&& cmd != "expect-conv-opacity" && cmd != "expect-conv-layer" && cmd != "expect-conv-title" && cmd != "expect-conv-side"
			&& cmd != "expect-conv-width-pct" && cmd != "expect-conv-height-pct" && cmd != "expect-conv-onscreen"
			&& cmd != "expect-conv-clear-of-actors" && cmd != "conv-drag" && cmd != "conv-pos-store"
			&& cmd != "expect-conv-pos-delta" && cmd != "expect-conv-at-edge" && cmd != "expect-conv-saved"
			&& cmd != "expect-conv-saved-none" && cmd != "expect-conv-saved-here" && cmd != "expect-conv-placed"
			&& cmd != "expect-conv-focus" && cmd != "expect-conv-portrait" && cmd != "expect-conv-part"
			&& cmd != "expect-conv-text-fits") {
			return false;
		}
		if (!view) {
			Mui_selftest::report(false, cmd + " " + rest, "classic conversation");
			return true;
		}
		const auto& log  = view->page_log();
		const auto& hist = view->get_history();
		if (cmd == "expect-conv-speaker") {
			const std::string got = view->speaker();
			Mui_selftest::report(got == speaker_spec(rest), "conv speaker " + rest, "\"" + got + "\"");
		} else if (cmd == "expect-conv-history-count") {
			Mui_selftest::report(
					int(hist.size()) == std::atoi(rest.c_str()), "conv history count " + rest, std::to_string(hist.size()));
		} else if (cmd == "expect-conv-history-atleast") {
			Mui_selftest::report(
					int(hist.size()) >= std::atoi(rest.c_str()), "conv history >= " + rest, std::to_string(hist.size()));
		} else if (cmd == "expect-conv-history-open") {
			// yes|no; "top", "bottom", "middle" and "scrolled" (not at the
			// top) also check the scroll position.
			const int   pos = view->history_scroll();
			const int   max = view->history_scroll_max();
			std::string got = view->history_open() ? "yes" : "no";
			bool        ok  = got == rest;
			if (view->history_open() && (rest == "top" || rest == "bottom" || rest == "middle" || rest == "scrolled")) {
				ok = (rest == "top" && pos <= 0) || (rest == "bottom" && pos >= max) || (rest == "middle" && pos > 0 && pos < max)
					 || (rest == "scrolled" && pos > 0);
			}
			if (view->history_open()) {
				got += " scroll " + std::to_string(pos) + "/" + std::to_string(max);
			}
			Mui_selftest::report(ok, "conv history open " + rest, got);
		} else if (cmd == "expect-conv-history") {
			expect_history(hist, rest);
		} else if (cmd == "conv-wheel") {
			wheel_panel(view, std::atoi(rest.c_str()));
		} else if (cmd == "expect-conv-page-log") {
			const auto        bar  = rest.find('|');
			const int         i    = std::atoi(rest.substr(0, bar).c_str());
			const std::string want = bar == std::string::npos ? std::string() : rest.substr(bar + 1);
			const std::string got  = i >= 0 && i < int(log.size()) ? log[size_t(i)] : std::string("(no page)");
			Mui_selftest::report(
					i >= 0 && i < int(log.size()) && got.find(want) != std::string::npos, "conv page-log " + rest,
					"\"" + got + "\"");
		} else if (cmd == "expect-conv-opacity") {
			TileRect r;
			view->part_rect("panel", r);    // Picks up a changed setting and repaints.
			Mui_selftest::report(
					view->get_opacity() == std::atoi(rest.c_str()), "conv opacity " + rest, std::to_string(view->get_opacity()));
		} else if (cmd == "expect-conv-layer") {
			// expect-conv-layer fg|bg opaque|clear: the pixel just inside the panel's top edge, in the
			// text layer or in the background layer (none at 100%: reads as clear).
			std::istringstream args(rest);
			std::string        which;
			std::string        want;
			args >> which >> want;
			TileRect r;
			view->part_rect("panel", r);
			const int  px        = view->layer_pixel(which == "bg", r.x + r.w / 2, r.y + 2);
			const bool is_opaque = px >= 0 && px != 255;
			Mui_selftest::report(is_opaque == (want == "opaque"), "conv layer " + rest, std::to_string(px));
		} else if (cmd == "expect-conv-title") {
			// The title bar text: a name, @avatar, @npc:N, or "-" for an empty title.
			const std::string got  = view->title_text();
			const std::string want = rest == "-" ? std::string() : speaker_spec(rest);
			Mui_selftest::report(got == want, "conv title " + rest, "\"" + got + "\"");
		} else if (cmd == "expect-conv-side") {
			TileRect r;
			view->part_rect("panel", r);
			const int  lw   = Game_window::get_instance()->get_win()->get_display_width();
			const bool left = r.x + r.w / 2 < lw / 2;
			Mui_selftest::report(
					left == (rest == "left"), "conv side " + rest,
					std::string(left ? "left" : "right") + " x " + std::to_string(r.x));
		} else if (cmd == "expect-conv-width-pct") {
			// expect-conv-width-pct LO HI: the window's width as a percentage of the display's.
			std::istringstream args(rest);
			int                lo = 0;
			int                hi = 100;
			args >> lo >> hi;
			TileRect r;
			view->part_rect("panel", r);
			const int lw  = Game_window::get_instance()->get_win()->get_display_width();
			const int pct = r.w * 100 / std::max(1, lw);
			Mui_selftest::report(
					pct >= lo && pct <= hi, "conv width % " + rest,
					std::to_string(pct) + "% (" + std::to_string(r.w) + " of " + std::to_string(lw) + ")");
		} else if (cmd == "expect-conv-height-pct") {
			// expect-conv-height-pct LO HI: the window's height as a percentage of the display's (full height less margins).
			std::istringstream args(rest);
			int                lo = 0;
			int                hi = 100;
			args >> lo >> hi;
			TileRect r;
			view->part_rect("panel", r);
			const int lh  = Game_window::get_instance()->get_win()->get_display_height();
			const int pct = r.h * 100 / std::max(1, lh);
			Mui_selftest::report(
					pct >= lo && pct <= hi, "conv height % " + rest,
					std::to_string(pct) + "% (" + std::to_string(r.h) + " of " + std::to_string(lh) + ")");
		} else if (cmd == "expect-conv-onscreen") {
			TileRect r;
			view->part_rect("panel", r);
			Image_window* w  = Game_window::get_instance()->get_win();
			const bool    ok = r.x >= 0 && r.y >= 0 && r.x + r.w <= w->get_display_width() && r.y + r.h <= w->get_display_height();
			Mui_selftest::report(
					ok, "conv window on screen",
					std::to_string(r.x) + "," + std::to_string(r.y) + " " + std::to_string(r.w) + "x" + std::to_string(r.h));
		} else if (cmd == "expect-conv-clear-of-actors") {
			// The window covers neither the Avatar nor any NPC with a face (rectangles from Mui_dialogue::actor_rects).
			TileRect r;
			view->part_rect("panel", r);
			const auto  rects = view->actor_rects();
			std::string hit;
			for (const TileRect& a : rects) {
				if (a.intersects(r)) {
					hit += " [" + std::to_string(a.x) + "," + std::to_string(a.y) + " " + std::to_string(a.w) + "x"
						   + std::to_string(a.h) + "]";
				}
			}
			for (const TileRect& a : rects) {
				std::cout << "MUI-TEST info conv actor rect " << a.x << "," << a.y << " " << a.w << "x" << a.h << " window " << r.x
						  << "," << r.y << " " << r.w << "x" << r.h << std::endl;
			}
			Mui_selftest::report(
					hit.empty(), "conv clear of actors (" + std::to_string(rects.size()) + " checked)",
					hit.empty() ? "clear" : "covers" + hit);
		} else if (cmd == "conv-drag") {
			std::istringstream args(rest);
			int                dx = 0;
			int                dy = 0;
			args >> dx >> dy;
			drag_title(view, dx, dy);
		} else if (cmd == "conv-pos-store") {
			TileRect r;
			view->part_rect("panel", r);
			stored_panels()[rest] = r;
			std::cout << "MUI-TEST info conv-pos-store " << rest << " " << r.x << "," << r.y << std::endl;
		} else if (cmd == "expect-conv-pos-delta") {
			// expect-conv-pos-delta NAME DX DY: the window has moved by exactly this since conv-pos-store.
			std::istringstream args(rest);
			std::string        name;
			int                dx = 0;
			int                dy = 0;
			args >> name >> dx >> dy;
			TileRect r;
			view->part_rect("panel", r);
			const auto it = stored_panels().find(name);
			if (it == stored_panels().end()) {
				Mui_selftest::report(false, "conv pos delta " + rest, "nothing stored as " + name);
			} else {
				const int gx = r.x - it->second.x;
				const int gy = r.y - it->second.y;
				Mui_selftest::report(gx == dx && gy == dy, "conv pos delta " + rest, std::to_string(gx) + " " + std::to_string(gy));
			}
		} else if (cmd == "expect-conv-at-edge") {
			TileRect r;
			view->part_rect("panel", r);
			Image_window* w  = Game_window::get_instance()->get_win();
			bool          ok = false;
			if (rest == "left") {
				ok = r.x == 0;
			} else if (rest == "right") {
				ok = r.x + r.w == w->get_display_width();
			} else if (rest == "top") {
				ok = r.y == 0;
			} else if (rest == "bottom") {
				ok = r.y + r.h == w->get_display_height();
			}
			Mui_selftest::report(ok, "conv at edge " + rest, std::to_string(r.x) + "," + std::to_string(r.y));
		} else if (cmd == "expect-conv-saved") {
			// expect-conv-saved X Y: the position saved in config for this display size.
			std::istringstream args(rest);
			int                x = 0;
			int                y = 0;
			args >> x >> y;
			int        sx   = -1;
			int        sy   = -1;
			const bool have = view->saved_position(sx, sy);
			Mui_selftest::report(
					have && sx == x && sy == y, "conv saved " + rest,
					have ? std::to_string(sx) + " " + std::to_string(sy) + " in " + view->position_key()
						 : "nothing in " + view->position_key());
		} else if (cmd == "expect-conv-saved-here") {
			// The position saved in config for this display size is where the window is now.
			TileRect r;
			view->part_rect("panel", r);
			int        sx   = -1;
			int        sy   = -1;
			const bool have = view->saved_position(sx, sy);
			Mui_selftest::report(
					have && sx == r.x && sy == r.y, "conv saved here",
					have ? "saved " + std::to_string(sx) + "," + std::to_string(sy) + " window " + std::to_string(r.x) + ","
									+ std::to_string(r.y)
						 : "nothing in " + view->position_key());
		} else if (cmd == "expect-conv-saved-none") {
			int sx = 0;
			int sy = 0;
			Mui_selftest::report(!view->saved_position(sx, sy), "conv nothing saved", view->position_key());
		} else if (cmd == "expect-conv-placed") {
			// yes: the player's place (dragged or saved); no: the default side.
			Mui_selftest::report(view->user_placed() == (rest == "yes"), "conv placed " + rest, view->user_placed() ? "yes" : "no");
		} else if (cmd == "expect-conv-focus") {
			Mui_selftest::report(
					view->focus_index() == std::atoi(rest.c_str()), "conv focus " + rest, std::to_string(view->focus_index()));
		} else if (cmd == "expect-conv-portrait") {
			// yes|no: the speaker's portrait card is shown.
			TileRect r;
			bool     shown = false;
			for (const char* part : {"face.0", "face.1"}) {
				shown = shown || view->part_rect(part, r);
			}
			Mui_selftest::report(shown == (rest == "yes"), "conv portrait " + rest, shown ? "yes" : "no");
		} else if (cmd == "expect-conv-part") {
			// expect-conv-part PART inside panel: a part (answer.N, text, footer ...) lies inside the window.
			TileRect panel;
			TileRect r;
			view->part_rect("panel", panel);
			const bool have = view->part_rect(rest, r);
			const bool in
					= have && r.x >= panel.x && r.y >= panel.y && r.x + r.w <= panel.x + panel.w && r.y + r.h <= panel.y + panel.h;
			Mui_selftest::report(
					in, "conv part " + rest + " inside the window",
					have ? std::to_string(r.x) + "," + std::to_string(r.y) + " " + std::to_string(r.w) + "x" + std::to_string(r.h)
						 : "no such part");
		} else if (cmd == "expect-conv-text-fits") {
			// The shown page's lines all fit the text area (no clipped line).
			TileRect r;
			view->part_rect("text", r);
			Mui_selftest::report(r.w > 0 && r.h > 0, "conv text area", std::to_string(r.w) + "x" + std::to_string(r.h));
		} else if (cmd == "expect-conv-pages-atleast") {
			Mui_selftest::report(int(log.size()) >= std::atoi(rest.c_str()), "conv pages >= " + rest, std::to_string(log.size()));
		} else {
			click_part(view, rest);
		}
		return true;
	}
}    // namespace

Mui_dialogue* Mui_dialogue_test::view() {
	Conversation* conv = conversation();
	return conv ? conv->get_view() : nullptr;
}

void Mui_dialogue_test::run_pending() {
	if (pending_calls().empty() || Game_window::get_instance()->get_usecode()->in_usecode()) {
		return;
	}
	std::vector<std::string> calls;
	calls.swap(pending_calls());
	for (const auto& rest : calls) {
		std::cout << "MUI-TEST info running queued call-usecode " << rest << std::endl;
		call_usecode(rest);
	}
}

namespace {
	// conv-hires SUB ARGS: the hi-res conversation faces (Hires_face.h).
	//   clear | report
	//   expect-layers N          native face layers visible now
	//   expect-source set|game   what the last face shown was drawn from
	//   expect-built N           faces built since clear (a kept face is not built again)
	//   expect-scale N           the art scale of the last built face (0 for no scale)
	//   expect-slot SLOT yes|no  slot has a visible native layer
	//   expect-size SLOT W H     the native layer's size in display pixels
	//   expect-inside SLOT X Y W H   the native layer lies inside the display rectangle
	void run_hires(const std::string& rest) {
		std::istringstream args(rest);
		std::string        sub;
		args >> sub;
		const Hires_face::Report& r    = Hires_face::report();
		const std::string         name = "conv-hires " + rest;
		if (sub == "clear") {
			Hires_face::clear_report();
		} else if (sub == "report") {
			std::cout << "MUI-TEST info conv-hires shows " << r.shows << " set " << r.from_set << " game " << r.from_game
					  << " declined " << r.declined << " built " << r.built << " scale " << r.scale << " rect " << r.x << "," << r.y
					  << " " << r.w << "x" << r.h << " layers " << Hires_face::visible_layers() << std::endl;
		} else if (sub == "expect-layers") {
			int n = -1;
			args >> n;
			Mui_selftest::report(Hires_face::visible_layers() == n, name, std::to_string(Hires_face::visible_layers()));
		} else if (sub == "expect-source") {
			std::string want;
			args >> want;
			const std::string got = r.shows == 0 ? "none" : r.last_set ? "set" : "game";
			Mui_selftest::report(got == want, name, got);
		} else if (sub == "expect-built") {
			int n = -1;
			args >> n;
			Mui_selftest::report(r.built == n, name, std::to_string(r.built));
		} else if (sub == "expect-scale") {
			int n = -1;
			args >> n;
			Mui_selftest::report(r.scale == n, name, std::to_string(r.scale));
		} else if (sub == "expect-slot") {
			int         slot = -1;
			std::string want;
			args >> slot >> want;
			const bool vis = Hires_face::slot_visible(slot);
			Mui_selftest::report(vis == (want == "yes"), name, vis ? "yes" : "no");
		} else if (sub == "expect-size") {
			int slot = -1;
			int ew   = 0;
			int eh   = 0;
			args >> slot >> ew >> eh;
			int        x, y, w, h;
			const bool have = Hires_face::slot_rect(slot, x, y, w, h);
			Mui_selftest::report(have && w == ew && h == eh, name, have ? std::to_string(w) + "x" + std::to_string(h) : "no layer");
		} else if (sub == "expect-inside") {
			int slot = -1;
			int bx   = 0;
			int by   = 0;
			int bw   = 0;
			int bh   = 0;
			args >> slot >> bx >> by >> bw >> bh;
			int        x, y, w, h;
			const bool have = Hires_face::slot_rect(slot, x, y, w, h);
			const bool ok   = have && x >= bx && y >= by && x + w <= bx + bw && y + h <= by + bh;
			Mui_selftest::report(
					ok, name,
					have ? std::to_string(x) + "," + std::to_string(y) + " " + std::to_string(w) + "x" + std::to_string(h)
						 : "no layer");
		} else {
			Mui_selftest::report(false, name, "unknown conv-hires command");
		}
	}
}    // namespace

namespace {
	// conv-body SUB ARGS: the full-body portraits (Hires_body.h).
	//   clear | report
	//   expect-layers N          native body layers visible now
	//   expect-slot SLOT yes|no  slot has a visible native layer
	//   expect-built N           bodies built since clear (a kept body is not built again)
	//   expect-scale N           the art scale of the last built body
	//   expect-loads N           times hires_bodies.flx was read since clear
	//   expect-size SLOT W H     the layer's size in display pixels
	//   expect-inside SLOT X Y W H   the layer lies inside the display rectangle
	//   expect-taller SLOT       the layer is taller than wide (a 2:3 figure)
	void run_body(const std::string& rest) {
		std::istringstream args(rest);
		std::string        sub;
		args >> sub;
		const Hires_body::Report& r    = Hires_body::report();
		const std::string         name = "conv-body " + rest;
		if (sub == "clear") {
			Hires_body::clear_report();
		} else if (sub == "report") {
			std::cout << "MUI-TEST info conv-body shows " << r.shows << " declined " << r.declined << " built " << r.built
					  << " scale " << r.scale << " loads " << r.loads << " rect " << r.x << "," << r.y << " " << r.w << "x" << r.h
					  << " layers " << Hires_body::visible_layers() << std::endl;
		} else if (sub == "expect-layers") {
			int n = -1;
			args >> n;
			Mui_selftest::report(Hires_body::visible_layers() == n, name, std::to_string(Hires_body::visible_layers()));
		} else if (sub == "expect-built") {
			int n = -1;
			args >> n;
			Mui_selftest::report(r.built == n, name, std::to_string(r.built));
		} else if (sub == "expect-scale") {
			int n = -1;
			args >> n;
			Mui_selftest::report(r.scale == n, name, std::to_string(r.scale));
		} else if (sub == "expect-loads") {
			int n = -1;
			args >> n;
			Mui_selftest::report(r.loads == n, name, std::to_string(r.loads));
		} else if (sub == "expect-slot") {
			int         slot = -1;
			std::string want;
			args >> slot >> want;
			const bool vis = Hires_body::slot_visible(slot);
			Mui_selftest::report(vis == (want == "yes"), name, vis ? "yes" : "no");
		} else if (sub == "expect-size") {
			int slot = -1;
			int ew   = 0;
			int eh   = 0;
			args >> slot >> ew >> eh;
			int        x, y, w, h;
			const bool have = Hires_body::slot_rect(slot, x, y, w, h);
			Mui_selftest::report(have && w == ew && h == eh, name, have ? std::to_string(w) + "x" + std::to_string(h) : "no layer");
		} else if (sub == "expect-inside") {
			int slot = -1;
			int bx   = 0;
			int by   = 0;
			int bw   = 0;
			int bh   = 0;
			args >> slot >> bx >> by >> bw >> bh;
			int        x, y, w, h;
			const bool have = Hires_body::slot_rect(slot, x, y, w, h);
			const bool ok   = have && x >= bx && y >= by && x + w <= bx + bw && y + h <= by + bh;
			Mui_selftest::report(
					ok, name,
					have ? std::to_string(x) + "," + std::to_string(y) + " " + std::to_string(w) + "x" + std::to_string(h)
						 : "no layer");
		} else if (sub == "expect-taller") {
			int slot = -1;
			args >> slot;
			int        x, y, w, h;
			const bool have = Hires_body::slot_rect(slot, x, y, w, h);
			Mui_selftest::report(have && h > w, name, have ? std::to_string(w) + "x" + std::to_string(h) : "no layer");
		} else {
			Mui_selftest::report(false, name, "unknown conv-body command");
		}
	}
}    // namespace

bool Mui_dialogue_test::run(const std::string& cmd, const std::string& rest) {
	if (cmd == "conv-body") {
		run_body(rest);
		return true;
	}
	if (cmd == "conv-hires") {
		run_hires(rest);
		return true;
	}
	if (cmd == "conv-remove-face") {
		// conv-remove-face SLOT: remove one face, as UI_remove_npc_face0/1 does.
		Conversation* conv = conversation();
		if (!conv) {
			Mui_selftest::report(false, cmd + " " + rest, "no conversation");
			return true;
		}
		conv->remove_slot_face(std::atoi(rest.c_str()));
		return true;
	}
	if (cmd == "conv-show-face" || cmd == "conv-end-faces") {
		// conv-show-face SLOT SHAPE FRAME: put a face (a faces.vga shape) in a slot without usecode, to
		// test the second speaker and faces with no hi-res entry. conv-end-faces clears the faces and the session.
		Conversation* conv = conversation();
		if (!conv) {
			Mui_selftest::report(false, cmd + " " + rest, "no conversation");
			return true;
		}
		if (cmd == "conv-end-faces") {
			conv->init_faces();
			conv->enter_usecode();
			conv->leave_usecode();
			return true;
		}
		std::istringstream args(rest);
		int                slot  = 0;
		int                shape = 0;
		int                frame = 0;
		args >> slot >> shape >> frame;
		conv->show_face(shape, frame, slot, nullptr);
		return true;
	}
	if (cmd == "talk") {
		talk(rest);
		return true;
	}
	if (cmd == "call-usecode") {
		call_usecode(rest);
		return true;
	}
	if (cmd == "conv-fake-actor") {
		// conv-fake-actor X Y W H (layer pixels) adds a rectangle that counts as an actor; "clear" removes them.
		if (rest == "clear") {
			Mui_dialogue::test_actors().clear();
		} else {
			std::istringstream args(rest);
			int                x = 0;
			int                y = 0;
			int                w = 0;
			int                h = 0;
			args >> x >> y >> w >> h;
			Mui_dialogue::test_actors().emplace_back(x, y, w, h);
		}
		return true;
	}
	if (cmd.compare(0, 5, "conv-") != 0 && cmd.compare(0, 12, "expect-conv-") != 0) {
		return false;
	}
	Conversation* conv = conversation();
	if (!conv) {
		Mui_selftest::report(false, cmd + " " + rest, "no conversation");
		return true;
	}
	if (run_themed(cmd, rest, conv->get_view())) {
		return true;
	}
	Conversation::Conv_debug d;
	conv->describe(d);
	if (cmd == "conv-dump") {
		const bool ok = conv->dump_layers(rest.c_str());
		std::cout << "MUI-TEST info conv-dump " << rest << std::endl;
		if (!ok) {
			Mui_selftest::report(false, "conv-dump " + rest, "write error");
		}
	} else if (cmd == "conv-log") {
		log_conversation(d);
		if (const Mui_dialogue* view = conv->get_view()) {
			std::cout << "MUI-TEST info conv speaker \"" << view->speaker() << "\" pages " << view->page_log().size() << std::endl;
			for (size_t i = 0; i < view->page_log().size(); i++) {
				std::cout << "MUI-TEST info conv page-log " << i << " \"" << view->page_log()[i] << "\"" << std::endl;
			}
			for (size_t i = 0; i < view->get_history().size(); i++) {
				const auto& e = view->get_history()[i];
				std::cout << "MUI-TEST info conv history " << i << " \"" << e.speaker << "\" " << (e.choice ? "chose" : "said")
						  << " \"" << e.text << "\"" << std::endl;
			}
		}
	} else if (cmd == "conv-choose-key") {
		choose_key(rest, d);
	} else if (cmd == "expect-conv-style") {
		Mui_selftest::report(d.style == rest, "conv style " + rest, d.style);
	} else if (cmd == "expect-conv-wait") {
		Mui_selftest::report(d.wait == rest, "conv wait " + rest, d.wait);
	} else if (cmd == "expect-conv-faces") {
		const int got = Game_window::get_instance()->get_usecode()->get_num_faces_on_screen();
		Mui_selftest::report(got == std::atoi(rest.c_str()), "conv faces " + rest, std::to_string(got));
	} else if (cmd == "expect-conv-face") {
		std::istringstream args(rest);
		int                slot = -1;
		std::string        want;
		args >> slot >> want;
		const std::string got = slot >= 0 && slot < 2 ? face_state(d.slots[slot]) : "bad slot";
		Mui_selftest::report(got == want, "conv face " + rest, got);
	} else if (cmd == "expect-conv-page") {
		Mui_selftest::report(d.page.find(rest) != std::string::npos, "conv page has " + rest, "\"" + d.page + "\"");
	} else if (cmd == "expect-conv-answers") {
		const std::string got = join(d.answers);
		Mui_selftest::report(got == rest, "conv answers " + rest, got);
	} else if (cmd == "expect-conv-chosen") {
		Mui_selftest::report(d.last_choice == rest, "conv chosen " + rest, "\"" + d.last_choice + "\"");
	} else {
		Mui_selftest::report(false, "command " + cmd + " " + rest, "unknown conversation command");
	}
	return true;
}
