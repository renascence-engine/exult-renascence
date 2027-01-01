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
#include "Hires_body.h"

#include "Configuration.h"
#include "Hires_assets.h"
#include "Hires_face_pass.h"
#include "databuf.h"
#include "gamewin.h"
#include "ibuf8.h"
#include "utils.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <string>
#include <vector>

namespace Hires_body {
	namespace {
		constexpr int         slots      = 2;
		constexpr const char* patch_file = "<PATCH>/hires_bodies.flx";

		struct Slot {
			int layer = -1;    // The native layer, or -1
			int w     = 0;     // Its size
			int h     = 0;
			int dx    = 0;    // Where it is placed (display pixels)
			int dy    = 0;
			// What it shows: the body and the box it was built for.
			int shape = -1;
			int frame = -1;
			int bx    = 0;
			int by    = 0;
			int bw    = 0;
			int bh    = 0;
			int z     = 0;
		};

		std::array<Slot, slots> state;
		Report                  last;
		int                     conv_state = -1;    // Cached option: -1 unread
		Hires::Assets           assets;
		bool                    tried = false;    // The file was looked for
		std::string             loaded_for;

		bool read_key(const char* key) {
			std::string v;
			config->value(key, v, "no");
			return v == "yes";
		}

		void read_options() {
			if (conv_state >= 0) {
				return;
			}
			conv_state = read_key("config/video/hires_overlays/full_body_conversation") ? 1 : 0;
			// Test hook: EXULT_HIRES_BODIES=1 or 0 overrides the row.
			if (const char* env = std::getenv("EXULT_HIRES_BODIES"); env && *env) {
				conv_state = *env != '0' ? 1 : 0;
			}
		}

		const Hires::Assets* set() {
			const std::string now = is_system_path_defined("<PATCH>") ? get_system_path("<PATCH>") : std::string();
			if (tried && now == loaded_for) {
				return assets.empty() ? nullptr : &assets;
			}
			loaded_for = now;
			assets     = Hires::Assets();
			tried      = true;
			if (is_system_path_defined("<PATCH>") && U7exists(patch_file)) {
				IFileDataSource in(patch_file);
				if (in.good() && in.getAvail() > 0) {
					std::vector<uint8_t> data(in.getAvail());
					in.read(data.data(), data.size());
					assets.load(std::move(data));
					++last.loads;
				}
			}
			return assets.empty() ? nullptr : &assets;
		}

		void drop(Slot& s) {
			if (s.layer >= 0) {
				if (Game_window* gwin = Game_window::get_instance()) {
					gwin->destroy_layer(s.layer);
				}
			}
			s = Slot();
		}
	}    // namespace

	bool wanted() {
		read_options();
		return conv_state == 1;
	}

	bool conversation_wanted() {
		read_options();
		return conv_state == 1;
	}

	bool available(int shape, int frame) {
		if (!conversation_wanted()) {
			return false;
		}
		return Hires::has_body(set(), shape, frame);
	}

	void card_size(int dh, int panel_w, int& w, int& h) {
		h = dh * 40 / 100;
		w = h * Hires::body_w / Hires::body_h;
		if (w > panel_w / 2) {
			w = panel_w / 2;
			h = w * Hires::body_h / Hires::body_w;
		}
		if (w < 1 || h < 1) {
			w = h = 0;
		}
	}

	bool show(int slot, int shape, int frame, int x, int y, int w, int h, int z) {
		Game_window* gwin = Game_window::get_instance();
		if (!gwin || slot < 0 || slot >= slots) {
			return false;
		}
		if (!conversation_wanted()) {
			hide(slot);
			return false;
		}
		Slot& s = state[size_t(slot)];
		if (s.layer >= 0 && s.shape == shape && s.frame == frame && s.bx == x && s.by == y && s.bw == w && s.bh == h && s.z == z) {
			gwin->layer_set_visible(s.layer, true);    // Nothing changed: keep what is built.
			++last.shows;
			return true;
		}
		Hires::Face_image img;
		if (w <= 0 || h <= 0 || !Hires::compose_body(set(), shape, frame, w, h, img)) {
			++last.declined;
			hide(slot);
			return false;
		}
		if (s.layer < 0 || s.w != img.w || s.h != img.h) {
			drop(s);
			s.layer = gwin->create_layer("full body portrait", img.w, img.h, 255, 0, z);
			if (s.layer < 0) {
				++last.declined;
				return false;
			}
			gwin->layer_set_ui_kind(s.layer, Image_window::UiLayerMenus);
			s.w = img.w;
			s.h = img.h;
		}
		auto* buf = static_cast<Image_buffer8*>(gwin->get_layer_ibuf(s.layer));
		if (!buf) {
			drop(s);
			++last.declined;
			return false;
		}
		buf->fill8(255);
		unsigned char* bits  = buf->get_bits();
		const int      pitch = int(buf->get_line_width());
		for (int row = 0; row < img.h; ++row) {
			std::copy(
					img.px.begin() + std::ptrdiff_t(row) * img.w, img.px.begin() + std::ptrdiff_t(row + 1) * img.w,
					bits + row * pitch);
		}
		gwin->layer_set_z(s.layer, z);
		gwin->layer_set_dest(s.layer, x + img.x, y + img.y, img.w, img.h);
		s.dx = x + img.x;
		s.dy = y + img.y;
		gwin->layer_set_index_argb(s.layer, img.pal);
		gwin->layer_set_dirty(s.layer);
		gwin->layer_set_visible(s.layer, true);
		s.shape = shape;
		s.frame = frame;
		s.bx    = x;
		s.by    = y;
		s.bw    = w;
		s.bh    = h;
		s.z     = z;
		++last.shows;
		++last.built;
		last.scale = img.scale;
		last.x     = x + img.x;
		last.y     = y + img.y;
		last.w     = img.w;
		last.h     = img.h;
		return true;
	}

	void hide(int slot) {
		if (slot < 0 || slot >= slots) {
			return;
		}
		Slot& s = state[size_t(slot)];
		if (s.layer >= 0) {
			if (Game_window* gwin = Game_window::get_instance()) {
				gwin->layer_set_visible(s.layer, false);
			}
		}
	}

	void hide_all() {
		for (int i = 0; i < slots; ++i) {
			hide(i);
		}
	}

	void release_all() {
		for (Slot& s : state) {
			drop(s);
		}
	}

	void refresh_config() {
		conv_state = -1;
		read_options();
		if (!wanted()) {
			release_all();
			assets = Hires::Assets();    // Nothing is kept while no row is on
			tried  = false;
		}
	}

	const Report& report() {
		return last;
	}

	void clear_report() {
		last = Report();
	}

	int visible_layers() {
		Game_window* gwin = Game_window::get_instance();
		int          n    = 0;
		for (const Slot& s : state) {
			if (gwin && s.layer >= 0 && gwin->layer_is_visible(s.layer)) {
				++n;
			}
		}
		return n;
	}

	bool slot_rect(int slot, int& x, int& y, int& w, int& h) {
		if (slot < 0 || slot >= slots || state[size_t(slot)].layer < 0) {
			return false;
		}
		const Slot& s = state[size_t(slot)];
		x             = s.dx;
		y             = s.dy;
		w             = s.w;
		h             = s.h;
		return true;
	}

	bool slot_visible(int slot) {
		Game_window* gwin = Game_window::get_instance();
		return gwin && slot >= 0 && slot < slots && state[size_t(slot)].layer >= 0
			   && gwin->layer_is_visible(state[size_t(slot)].layer);
	}
}    // namespace Hires_body
