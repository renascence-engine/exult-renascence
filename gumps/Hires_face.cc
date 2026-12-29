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
#include "Hires_face.h"

#include "Configuration.h"
#include "Hires_face_pass.h"
#include "Hires_overlay.h"
#include "gamewin.h"
#include "ibuf8.h"
#include "shapeid.h"
#include "vgafile.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <string>

namespace Hires_face {
	namespace {
		constexpr int slots = 4;

		struct Slot {
			int layer = -1;    // The native layer, or -1
			int w     = 0;     // Its size
			int h     = 0;
			int dx    = 0;    // Where it is placed (display pixels)
			int dy    = 0;
			// What it shows: the face and the box it was built for.
			int  shape = -1;
			int  frame = -1;
			int  bx    = 0;
			int  by    = 0;
			int  bw    = 0;
			int  bh    = 0;
			int  z     = 0;
			bool set   = false;    // From the hi-res set
		};

		std::array<Slot, slots> state;
		Report                  last;
		int                     option_state = -1;

		bool option_on() {
			if (option_state < 0) {
				std::string v;
				config->value("config/video/hires_overlays/conversation_faces", v, "no");
				option_state = v == "yes" ? 1 : 0;
				// Test hook: EXULT_HIRES_FACES=1 or 0 overrides the option.
				if (const char* env = std::getenv("EXULT_HIRES_FACES"); env && *env) {
					option_state = *env != '0' ? 1 : 0;
				}
			}
			return option_state == 1;
		}

		// The layer's table for a face from the game: only the translucent entries (Guardian, serpents), with
		// the same halfway boost as the classic conversation layer (Conversation::get_conv_layer explains it).
		// Zero entries mean "the layer's own palette colour", so opaque colours are exactly the stock ones.
		void game_table(uint32_t* pal) {
			std::fill(pal, pal + 256, 0u);
			const uint32* base = Shape_manager::get_instance()->get_translucency_argb();
			if (!base) {
				return;
			}
			for (int i = 0; i < 256; ++i) {
				const uint32 argb = base[i];
				if (argb == 0) {
					continue;
				}
				const uint32 a  = (argb >> 24) & 0xff;
				const uint32 a2 = 255 - ((255 - a) * (255 - a)) / 255;
				const uint32 af = (a + a2) / 2;
				pal[i]          = (af << 24) | (argb & 0x00ffffffu);
			}
		}

		// The game's pixels of a face frame as indices (255 transparent).
		bool game_face(Shape_frame* f, Hires::Game_face& out) {
			if (!f || !f->get_data() || f->get_width() <= 0 || f->get_height() <= 0 || f->get_width() > 1024
				|| f->get_height() > 1024) {
				return false;
			}
			const int     w = f->get_width();
			const int     h = f->get_height();
			Image_buffer8 src(w, h);
			src.fill8(255);
			f->paint(&src, f->get_xleft(), f->get_yabove());
			out.px.w    = w;
			out.px.h    = h;
			out.px.hotx = f->get_xleft();
			out.px.hoty = f->get_yabove();
			out.px.px.resize(size_t(w) * size_t(h));
			const unsigned char* bits  = src.get_bits();
			const int            pitch = int(src.get_line_width());
			for (int y = 0; y < h; ++y) {
				std::copy(bits + y * pitch, bits + y * pitch + w, out.px.px.begin() + std::ptrdiff_t(y) * w);
			}
			game_table(out.pal);
			return true;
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
		return option_on();
	}

	bool show(int slot, const ShapeID& id, int x, int y, int w, int h, int z) {
		Game_window* gwin = Game_window::get_instance();
		if (!gwin || slot < 0 || slot >= slots) {
			return false;
		}
		if (!option_on()) {
			hide(slot);
			return false;
		}
		Slot& s = state[size_t(slot)];
		if (s.layer >= 0 && s.shape == id.get_shapenum() && s.frame == id.get_framenum() && s.bx == x && s.by == y && s.bw == w
			&& s.bh == h && s.z == z) {
			gwin->layer_set_visible(s.layer, true);    // Nothing changed: keep what is built.
			++last.shows;
			(s.set ? last.from_set : last.from_game)++;
			last.last_set = s.set;
			return true;
		}
		Shape_frame* f = id.get_shape();
		if (!f || w <= 0 || h <= 0) {
			++last.declined;
			hide(slot);
			return false;
		}
		Hires::Game_face     game;
		const bool           have_game = game_face(f, game);
		const Hires::Assets* set       = Hires_overlay::shared_assets();
		Hires::Face_image    img;
		if (!Hires::compose_face(
					set, id.get_shapenum(), id.get_framenum(), f->get_width(), f->get_height(), have_game ? &game : nullptr, w, h,
					img)) {
			++last.declined;
			hide(slot);
			return false;
		}
		if (s.layer < 0 || s.w != img.w || s.h != img.h) {
			drop(s);
			s.layer = gwin->create_layer("hires conversation face", img.w, img.h, 255, 0, z);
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
		s.shape = id.get_shapenum();
		s.frame = id.get_framenum();
		s.bx    = x;
		s.by    = y;
		s.bw    = w;
		s.bh    = h;
		s.z     = z;
		s.set   = img.from_set;
		++last.shows;
		++last.built;
		(img.from_set ? last.from_set : last.from_game)++;
		last.scale    = img.scale;
		last.x        = x + img.x;
		last.y        = y + img.y;
		last.w        = img.w;
		last.h        = img.h;
		last.last_set = img.from_set;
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
		option_state = -1;
		if (!option_on()) {
			release_all();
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
}    // namespace Hires_face
