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

#include "Mui_dialogue.h"

#include "Configuration.h"
#include "Controller.h"
#include "Hires_body.h"
#include "Hires_face.h"
#include "Mui_font.h"
#include "Mui_painter.h"
#include "Mui_router.h"
#include "Mui_selftest.h"
#include "Mui_widgets.h"
#include "Mui_window.h"
#include "Tts.h"
#include "actors.h"
#include "audiomix.h"
#include "exult.h"
#include "game.h"
#include "gamewin.h"
#include "gump_utils.h"
#include "ibuf8.h"
#include "items.h"
#include "keys.h"
#include "mouse.h"
#include "shapeid.h"
#include "tqueue.h"
#include "ui_frame_timing.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace {
	// The window's scale: the menus' (display based, times the Menu size) so
	// the frame and the title bar are the Quest Journal's, times the player's
	// Conversation size (config/gameplay/conversation_scale, percent).
	float conversation_scale(int display_w, int display_h, int percent) {
		return std::clamp(Mui_theme::ui_scale(display_w, display_h, Mui::menu_scale()) * float(percent) / 100.f, 0.5f, 6.f);
	}

	class Strings : public GumpStrings {
	public:
		static auto Continue() {
			return get_text_msg(0xDC0 - msg_file_start);
		}

		static auto ContinueHint() {
			return get_text_msg(0xDC1 - msg_file_start);
		}

		static auto ChooseHint() {
			return get_text_msg(0xDC2 - msg_file_start);
		}

		static auto HistoryTitle() {
			return get_text_msg(0xDC3 - msg_file_start);
		}

		static auto HistoryHint() {
			return get_text_msg(0xDC5 - msg_file_start);
		}

		// Shorter hints for the narrow window, used when the long ones do not fit one line.
		static auto ContinueHintShort() {
			return get_text_msg(0x107D - msg_file_start);
		}

		static auto ChooseHintShort() {
			return get_text_msg(0x107E - msg_file_start);
		}

		static auto HistoryHintShort() {
			return get_text_msg(0x107F - msg_file_start);
		}
	};

	// The keys that choose answers 0, 1, 2 ... (as in the classic view).
	constexpr const char option_keys[]   = "123456789abcdefghijklmnopqrstuvwxyz";
	constexpr int        num_option_keys = int(sizeof(option_keys)) - 1;

	// Reference sizes (pixels at scale 1). The window is about a third of the
	// display wide, floored at these.
	constexpr float win_min_ref = 360;
	constexpr float card_ref    = 136;
	// The conversation text is one font step above the Quest Journal's body text (16 px -> 20 px at the
	// reference size); dialogue_text_size small/normal/large scales from there.
	constexpr float base_text_size = 1.25f;
	// The window is at least this fraction of the display wide (a 3.5th), so the larger text keeps lines of a readable length.
	constexpr float floor_div    = 3.5f;
	constexpr float card_pad_ref = 6;
	constexpr int   face_z       = 2;    // Layer order of a native hi-res face, above "mui dlg faces" (1).

	Image_window* iwin() {
		return Game_window::get_instance()->get_win();
	}

	// "bye", "goodbye", "good-bye" or "farewell" (any case, trimmed).
	bool is_farewell(const std::string& s) {
		const auto b = s.find_first_not_of(" \t");
		if (b == std::string::npos) {
			return false;
		}
		const auto  e = s.find_last_not_of(" \t");
		std::string t = s.substr(b, e - b + 1);
		for (char& c : t) {
			c = char(std::tolower(static_cast<unsigned char>(c)));
		}
		return t == "bye" || t == "goodbye" || t == "good-bye" || t == "farewell";
	}

	// The game fonts draw '@' as a double quote and usecode relies on it
	// ("@Yes?@"); the themed fonts draw a real '@', so map it.
	char game_glyph(char c) {
		return c == '@' ? '"' : c;
	}

	// Text for the history: '*' and '\r' dropped, '^x' upper-cases x, '@' is
	// a quote, trimmed.
	// Line breaks and tabs in a usecode string are layout left over in the
	// original data (Shamino's "Documents signed by\r\n\t\t...the
	// traitor!"); the body font draws them as glyphs. Each run of them,
	// with the spaces around it, becomes one space.
	std::string flatten_whitespace(const std::string& text) {
		std::string out;
		out.reserve(text.size());
		for (size_t i = 0; i < text.size();) {
			const char c = text[i];
			if (c != '\r' && c != '\n' && c != '\t') {
				out += c;
				i++;
				continue;
			}
			while (!out.empty() && out.back() == ' ') {
				out.pop_back();
			}
			while (i < text.size() && (text[i] == '\r' || text[i] == '\n' || text[i] == '\t' || text[i] == ' ')) {
				i++;
			}
			if (!out.empty() && i < text.size()) {
				out += ' ';
			}
		}
		return out;
	}

	std::string history_text(const std::string& text) {
		std::string out;
		for (size_t i = 0; i < text.size(); i++) {
			const char c = text[i];
			if (c == '*' || c == '\r') {
				continue;
			}
			if (c == '^') {
				if (i + 1 < text.size()) {
					out += char(std::toupper(static_cast<unsigned char>(text[++i])));
				}
				continue;
			}
			out += game_glyph(c);
		}
		const auto b = out.find_first_not_of(" \t\n");
		if (b == std::string::npos) {
			return std::string();
		}
		return out.substr(b, out.find_last_not_of(" \t\n") - b + 1);
	}

	std::string join_lines(const std::vector<std::string>& lines, const char* sep) {
		std::string out;
		for (const auto& l : lines) {
			if (!out.empty()) {
				out += sep;
			}
			out += l;
		}
		return out;
	}
}    // namespace

/*
 *  Resolve the conversation style: config/gameplay/dialogue_style, where a
 *  missing or empty key and "follow" use the menu style. Reading never
 *  creates the key.
 */
bool Mui_dialogue::resolve_style(std::string& theme_out) {
	std::string style;
	config->value("config/gameplay/dialogue_style", style, "follow");
	if (style.empty() || style == "follow") {
		style = Mui::menu_style();
	}
	if (style == "classic_enhanced") {
		style = "ultima";
	}
	theme_out         = "classic";
	Game_window* gwin = Game_window::get_instance();
	if (style == "classic" || !gwin || gwin->is_in_exult_menu() || Mui_theme::load(style) == nullptr) {
		return false;
	}
	theme_out = style;
	return true;
}

/*
 *  Created at the start of a session, so the accessibility settings are
 *  read once per conversation (without creating the keys):
 *  dialogue_text_size small/normal/large scales the body text,
 *  conversation_scale (percent) scales the whole panel,
 *  dialogue_auto_advance off/slow/normal/fast turns text pages by itself.
 */
Mui_dialogue::Mui_dialogue(std::shared_ptr<Mui_theme> theme_) : theme(std::move(theme_)) {
	std::string size;
	config->value("config/gameplay/dialogue_text_size", size, "normal");
	text_size = base_text_size * (size == "small" ? 0.85f : size == "large" ? 1.3f : 1.0f);
	config->value("config/gameplay/conversation_scale", size_percent, 100);
	std::string advance;
	config->value("config/gameplay/dialogue_auto_advance", advance, "off");
	advance_ms = advance == "slow" ? 60 : advance == "normal" ? 40 : advance == "fast" ? 25 : 0;
	Tts::get().configure();    // Read-aloud, off unless config/audio/tts/enabled says so.
}

Mui_dialogue::~Mui_dialogue() {
	destroy_layers();
}

/*
 *  Layers: the panel layer and, above it, the portrait layer, both the
 *  size of the display and below every gump.
 */
bool Mui_dialogue::ensure_layers() {
	Image_window* w  = iwin();
	const int     dw = w->get_display_width();
	const int     dh = w->get_display_height();
	if (dw <= 0 || dh <= 0) {
		return false;
	}
	const int opa = Mui::menu_opacity(theme->opacity);
	if (layer >= 0 && dw == layer_w && dh == layer_h && opa == opacity_pct) {
		return true;
	}
	destroy_layers();
	opacity_pct = opa;
	layer       = w->create_layer("mui dlg", dw, dh, 255, 0, 0);
	face_layer  = w->create_layer("mui dlg faces", dw, dh, 255, 0, 1);
	// Below 100% the panel frame and fills go to a layer under the text,
	// which the opacity fades; at 100% there is no extra layer.
	if (opacity_pct < 100) {
		bg_layer = w->create_layer("mui dlg bg", dw, dh, 255, 0, -1);
	}
	if (layer < 0 || face_layer < 0 || (opacity_pct < 100 && bg_layer < 0)) {
		destroy_layers();
		return false;
	}
	layer_w = dw;
	layer_h = dh;
	for (const int l : {bg_layer, layer, face_layer}) {
		if (l < 0) {
			continue;
		}
		w->layer_set_ui_kind(l, Image_window::UiLayerMenus);
		w->layer_set_dest(l, 0, 0, dw, dh);
		w->layer_set_visible(l, false);
	}
	if (bg_layer >= 0) {
		w->layer_set_alpha(bg_layer, static_cast<unsigned char>(opacity_pct * 255 / 100));
	}
	// Translucent face pixels (Guardian, serpents) become real alpha, with
	// the same halfway boost as the classic conversation layer (copied from
	// Conversation::get_conv_layer, which explains the boost).
	const uint32* base = Shape_manager::get_instance()->get_translucency_argb();
	if (base) {
		uint32 boosted[256];
		for (int i = 0; i < 256; i++) {
			const uint32 argb = base[i];
			if (argb == 0) {
				boosted[i] = 0;
				continue;
			}
			const uint32 a  = (argb >> 24) & 0xff;
			const uint32 a2 = 255 - ((255 - a) * (255 - a)) / 255;
			const uint32 af = (a + a2) / 2;
			boosted[i]      = (af << 24) | (argb & 0x00ffffffu);
		}
		w->layer_set_index_argb(face_layer, boosted);
	}
	scale = conversation_scale(dw, dh, size_percent);
	shown = false;
	dirty = true;
	load_position();
	return true;
}

void Mui_dialogue::destroy_layers() {
	Hires_face::release_all();
	Hires_body::release_all();
	Image_window* w = iwin();
	if (layer >= 0) {
		w->destroy_layer(layer);
	}
	if (face_layer >= 0) {
		w->destroy_layer(face_layer);
	}
	if (bg_layer >= 0) {
		w->destroy_layer(bg_layer);
	}
	layer = face_layer = bg_layer = -1;
	layer_w = layer_h = 0;
}

void Mui_dialogue::hide() {
	Image_window* w = iwin();
	if (layer >= 0) {
		w->layer_set_visible(layer, false);
	}
	if (face_layer >= 0) {
		w->layer_set_visible(face_layer, false);
	}
	if (bg_layer >= 0) {
		w->layer_set_visible(bg_layer, false);
	}
	Hires_face::hide_all();
	Hires_body::hide_all();
	shown = false;
	Tts::get().end_session();
	Game_window::get_instance()->set_all_dirty();
}

const Mui_text_font* Mui_dialogue::body_font() const {
	const auto& spec = theme->font(Mui_font_role::body);
	return Mui_fonts::get().pick(spec.face, int(std::lround(spec.px * scale * text_size * Mui_theme::text_mul())));
}

/*
 *  State pushed by Conversation.
 */

void Mui_dialogue::set_faces(const std::array<Face, 2>& list, int active_slot) {
	faces  = list;
	active = active_slot;
	// The text goes with the face that said it.
	if (text_slot >= 0 && (text_slot > 1 || !faces[size_t(text_slot)].used || faces[size_t(text_slot)].shape != text_shape)) {
		text_slot = -1;
		page_lines.clear();
		page_text.clear();
	}
	dirty = true;
}

void Mui_dialogue::set_answers(const std::vector<std::string>& list) {
	answers = list;
	focus   = std::clamp(focus, 0, std::max(0, int(answers.size()) - 1));
	hover   = -1;
	dirty   = true;
}

void Mui_dialogue::show_choices(bool on) {
	if (on && !choosing) {
		focus  = 0;
		scroll = 0;
	}
	choosing = on;
	hover    = -1;
	dirty    = true;
}

std::string Mui_dialogue::speaker() const {
	const int slot = text_slot >= 0 ? text_slot : active;
	if (slot < 0 || slot > 1 || !faces[size_t(slot)].used) {
		return std::string();
	}
	return faces[size_t(slot)].name;
}

Speech_speaker Mui_dialogue::speaker_info() const {
	Speech_speaker who;
	const int      slot = text_slot >= 0 ? text_slot : active;
	if (slot < 0 || slot > 1 || !faces[size_t(slot)].used) {
		return who;
	}
	const Face& f = faces[size_t(slot)];
	who.name      = f.name;
	who.npc       = f.npc_num > 0 ? f.npc_num : 0;
	who.face      = f.face_num;
	who.sex       = f.sex;
	who.desc      = f.desc;
	who.creature  = f.creature;
	who.avatar    = f.avatar;
	return who;
}

/*
 *  The window. Default place: down the left-hand side, or the right-hand
 *  side when the Avatar or the speaker is under the left one (decided once
 *  per conversation). Once the player has dragged it, or a position is
 *  saved for this display size, that place is used, kept on screen.
 */
void Mui_dialogue::place_window(Layout& L, int margin) {
	const int w = L.panel.w;
	const int h = L.panel.h;
	int       x = margin;
	int       y = std::max(0, (layer_h - h) / 2);
	if (user_pos) {
		x = user_x;
		y = user_y;
	} else {
		if (!side_decided && (faces[0].used || faces[1].used)) {
			side_decided = true;
			const TileRect left(margin, y, w, h);
			const TileRect right(layer_w - margin - w, y, w, h);
			bool           hit_left  = false;
			bool           hit_right = false;
			for (const TileRect& a : actor_rects()) {
				hit_left  = hit_left || a.intersects(left);
				hit_right = hit_right || a.intersects(right);
			}
			side_right = hit_left && !hit_right;
		}
		x = side_right ? layer_w - margin - w : margin;
	}
	L.panel.x = std::clamp(x, 0, std::max(0, layer_w - w));
	L.panel.y = std::clamp(y, 0, std::max(0, layer_h - h));
}

std::vector<TileRect>& Mui_dialogue::test_actors() {
	static std::vector<TileRect> v;
	return v;
}

std::vector<TileRect> Mui_dialogue::actor_rects() const {
	if (Mui_selftest::active() && !test_actors().empty()) {
		return test_actors();
	}
	Game_window*          gwin = Game_window::get_instance();
	std::vector<TileRect> out;
	auto                  add = [&](const Game_object* o) {
        if (!o) {
            return;
        }
        const TileRect r = gwin->get_shape_rect(o);
        if (r.w <= 0 || r.h <= 0) {
            return;
        }
        int x0;
        int y0;
        int x1;
        int y1;
        iwin()->game_to_screen(r.x, r.y, false, x0, y0);
        iwin()->game_to_screen(r.x + r.w, r.y + r.h, false, x1, y1);
        out.emplace_back(x0, y0, x1 - x0, y1 - y0);
	};
	add(gwin->get_main_actor());
	for (const Face& f : faces) {
		if (f.used && f.npc_num >= 0) {
			add(gwin->get_npc(f.npc_num));
		}
	}
	return out;
}

/*
 *  The saved position: config/gameplay/dialogue_panel_pos_<W>x<H> = "x,y"
 *  in layer pixels, one key for each display size. Reading never creates
 *  the key; it is written when a drag ends.
 */
std::string Mui_dialogue::position_key() const {
	return "config/gameplay/dialogue_panel_pos_" + std::to_string(layer_w) + "x" + std::to_string(layer_h);
}

bool Mui_dialogue::saved_position(int& x, int& y) const {
	std::string v;
	config->value(position_key(), v, "");
	return std::sscanf(v.c_str(), "%d,%d", &x, &y) == 2;
}

void Mui_dialogue::load_position() {
	if (pos_w == layer_w && pos_h == layer_h) {
		return;
	}
	pos_w = layer_w;
	pos_h = layer_h;
	int x;
	int y;
	// A position set in this conversation stays; otherwise the saved one, if any.
	if (!drag_moved && saved_position(x, y)) {
		user_pos = true;
		user_x   = x;
		user_y   = y;
	}
}

void Mui_dialogue::save_position() {
	config->set(position_key(), std::to_string(user_x) + "," + std::to_string(user_y), true);
}

void Mui_dialogue::set_window_pos(int x, int y) {
	user_pos = true;
	user_x   = std::clamp(x, 0, std::max(0, layer_w - lay.panel.w));
	user_y   = std::clamp(y, 0, std::max(0, layer_h - lay.panel.h));
	dirty    = true;
}

void Mui_dialogue::move_by(int dx, int dy) {
	if (!ensure_layers()) {
		return;
	}
	if (dirty) {
		paint();    // Layout must be current.
	}
	set_window_pos(lay.panel.x + dx, lay.panel.y + dy);
	drag_moved = true;
	save_position();
	paint();
}

/*
 *  Layout (reference pixels times the window scale): one standard window
 *  (Mui_window::frame_layout) about a third of the display wide, between a
 *  minimum and a maximum width so the text stays readable, and as tall as
 *  the display less its margins. Inside it, top to bottom: the speaker's
 *  portrait, the text, the answers (stacked, at the bottom of their area)
 *  and a footer line with the hint and the continue cue. Nothing depends on
 *  whether answers are showing, so a page keeps its lines when they appear.
 */
void Mui_dialogue::layout(Mui_painter& p) {
	const auto&          m    = theme->metrics;
	const Mui_text_font* body = body_font();
	Layout               L;
	L.line_h         = body ? std::max(1, body->height()) : p.px(20);
	L.gap            = p.px(m.gap);
	const int margin = p.px(Mui_window::margin_ref);
	// The proportion rule for a side panel (Mui_window::panel_size): the main window's height, and its width in
	// the panel : main ratio, floored at win_min_ref and at a 4.5th of the display width (so an ultrawide display
	// keeps a usable window), and kept inside the display margins.
	int pw      = 0;
	int panel_h = 0;
	Mui_window::panel_size(layer_w, layer_h, scale, pw, panel_h);
	// The height is the display's less its margins (D-R3).
	panel_h           = layer_h;
	const int floor_w = std::max(p.px(win_min_ref), int(std::lround(float(layer_w) / floor_div)));
	const int w       = std::max(1, std::min(layer_w - 2 * margin, std::max(pw, floor_w)));
	const int h       = std::max(1, layer_h - 2 * margin);
	L.panel           = TileRect(0, 0, w, h);
	place_window(L, margin);
	L.fr          = Mui_window::frame_layout(*theme, scale, L.panel, 0);
	const int top = L.fr.title.y + L.fr.title.h;
	L.inner       = TileRect(
            L.fr.inner.x + L.fr.pad, top + L.fr.pad, L.fr.inner.w - 2 * L.fr.pad, L.fr.inner.y + L.fr.inner.h - top - 2 * L.fr.pad);
	const TileRect& C        = L.inner;
	const int       small_h  = p.line_height(Mui_font_role::small);
	const int       footer_h = std::max(small_h, p.px(20));
	L.footer                 = TileRect(C.x, C.y + C.h - footer_h, C.w, footer_h);
	// The speaker's portrait, top left, when anyone but the Avatar has a face. It is drawn at twice the
	// integer scale the old centred card used (a sharp scale), so the face art stays crisp; the text flows
	// to its right and continues full width below it. The large faces (Guardian, serpents) keep a square card.
	bool any_face = false;
	for (const Face& f : faces) {
		any_face = any_face || (f.used && f.drawable && f.npc_num != 0);
	}
	const int pad     = p.px(card_pad_ref);
	int       pw_card = 0;
	int       ph_card = 0;
	const int spk     = text_slot >= 0 ? text_slot : active;
	if (any_face && spk >= 0 && spk <= 1 && faces[size_t(spk)].used && faces[size_t(spk)].drawable
		&& faces[size_t(spk)].npc_num != 0) {
		const int old_side = std::max(0, std::min({p.px(card_ref), C.w, C.h / 4}));
		int       fw       = 0;
		int       fh       = 0;
		ShapeID   sid(faces[size_t(spk)].shape, faces[size_t(spk)].frame, SF_FACES_VGA);
		if (Shape_frame* fr = sid.get_shape()) {
			fw = fr->get_width();
			fh = fr->get_height();
		}
		const int old_s = fw > 0 && fh > 0 ? std::min((old_side - 2 * pad) / fw, (old_side - 2 * pad) / fh) : 0;
		// A full body (Hires_body.h) replaces the face: a tall card, 40% of the display's height at most.
		int body_w = 0;
		int body_h = 0;
		if (Hires_body::available(faces[size_t(spk)].shape, faces[size_t(spk)].frame)) {
			Hires_body::card_size(layer_h, C.w - 2 * pad, body_w, body_h);
			if (body_h + 2 * pad > C.h / 2) {    // Leave the text and the answers room on a short display.
				body_h = std::max(0, C.h / 2 - 2 * pad);
				body_w = body_h * 2 / 3;
			}
		}
		if (body_w > 0 && body_h > 0) {
			pw_card          = body_w + 2 * pad;
			ph_card          = body_h + 2 * pad;
			L.body_card[spk] = true;
		} else if (old_s >= 1) {
			// Twice the old scale, kept to half the width and a third of the height.
			int s = 2 * old_s;
			while (s > old_s && (fw * s + 2 * pad > C.w / 2 || fh * s + 2 * pad > C.h / 3)) {
				s--;
			}
			pw_card = fw * s + 2 * pad;
			ph_card = fh * s + 2 * pad;
		} else {
			pw_card = ph_card = std::max(0, std::min({p.px(card_ref * 1.6f), C.w / 2, C.h / 3}));
		}
	}
	int y = C.y;
	if (pw_card > 0) {
		L.portrait        = TileRect(C.x, C.y, pw_card, ph_card);
		L.card_shown[spk] = true;
		L.cards[spk]      = L.portrait;
		L.indent          = pw_card + L.gap * 2;
		L.narrow_lines    = (ph_card + L.line_h - 1) / L.line_h;
	}
	L.btn_h         = p.px(m.control_h);
	const int avail = L.footer.y - L.gap - y;    // For the text and the answers.
	// The page length does not depend on the answers (a page keeps its lines when they appear): up to
	// 60% of the room, and at least the portrait's height and 3 lines.
	const int lines = std::min((avail * 3 / 5) / L.line_h, (avail - L.btn_h - L.gap) / L.line_h);
	L.lines         = std::max({3, lines, L.narrow_lines});
	// The text area holds the lines being shown; the answers take the rest, at the bottom, growing upwards.
	const int shown_lines = std::max({3, int(page_lines.size()), L.narrow_lines});
	const int text_h      = choosing ? shown_lines * L.line_h : L.lines * L.line_h;
	L.text                = TileRect(C.x, y, C.w, text_h);
	const int ay          = std::max(L.text.y + L.text.h + L.gap, L.text.y);
	L.answers             = TileRect(C.x, ay, C.w, std::max(0, L.footer.y - L.gap - ay));
	if (choosing && !answers.empty()) {
		const int            n    = int(answers.size());
		const Mui_text_font* bf   = body_font();
		const int            lh   = bf ? std::max(1, bf->height()) : L.line_h;
		const int            vpad = std::max(2, p.px(6));
		const int            bs   = L.btn_h - 2 * std::max(2, p.px(5));
		const int            xoff = (L.btn_h - bs) / 2 + bs + p.px(8);
		L.rows                    = n;
		auto build                = [&](int bw) {
            L.btn_y.assign(size_t(n), 0);
            L.btn_hh.assign(size_t(n), 0);
            L.btn_lines.assign(size_t(n), {});
            int yy = 0;
            for (int i = 0; i < n; i++) {
                auto lines_i = bf ? bf->wrap(answers[size_t(i)], std::max(1, bw - xoff - p.px(8)))
												 : std::vector<std::string>{answers[size_t(i)]};
                if (lines_i.empty()) {
                    lines_i.emplace_back();
                }
                const int hh           = std::max(L.btn_h, int(lines_i.size()) * lh + 2 * vpad);
                L.btn_y[size_t(i)]     = yy;
                L.btn_hh[size_t(i)]    = hh;
                L.btn_lines[size_t(i)] = std::move(lines_i);
                yy += hh + L.gap;
            }
            L.content_h = std::max(0, yy - L.gap);
		};
		build(L.answers.w);
		if (L.content_h > L.answers.h) {
			L.bar_w = std::max(4, p.px(6));
			build(L.answers.w - L.bar_w - L.gap);
		}
		L.top_off = std::max(0, L.answers.h - L.content_h);
	}
	// The arrow is drawn footer_h * 4 / 5 wide. Above scale 1 that exceeds the
	// small line height and cut "Continue" short; at 1 the layout is kept as it was.
	const int icon_w = scale > 1.0f ? std::max(small_h, footer_h * 4 / 5) : small_h;
	const int cue_w  = icon_w + L.gap / 2 + p.text_width(Strings::Continue(), Mui_font_role::small);
	L.cue            = TileRect(L.footer.x + L.footer.w - cue_w, L.footer.y, cue_w, footer_h);
	lay              = std::move(L);
	scroll           = std::clamp(scroll, 0, std::max(0, lay.content_h - lay.answers.h));
}

/*
 *  Paging, with the rules of Shape_manager::paint_text_box: '\n' breaks
 *  the line, '\r' is dropped, '^x' upper-cases x, '*' starts a new page
 *  unless it falls on the page's first line (then it is dropped). '@' is
 *  shown as the double quote the game fonts draw for it.
 */
std::vector<std::vector<std::string>> Mui_dialogue::paginate(const std::string& text, const Mui_text_font* font) const {
	std::vector<std::string> chunks(1);
	for (size_t i = 0; i < text.size(); i++) {
		const char c = text[i];
		if (c == '\r') {
			continue;
		}
		if (c == '^') {
			if (i + 1 < text.size()) {
				chunks.back() += char(std::toupper(static_cast<unsigned char>(text[++i])));
			}
			continue;
		}
		if (c == '*') {
			chunks.emplace_back();
			continue;
		}
		chunks.back() += game_glyph(c);
	}
	std::vector<std::vector<std::string>> pages;
	const size_t                          per   = size_t(std::max(3, lay.lines));
	const int                             max_w = std::max(1, lay.text.w);
	// The first narrow_lines lines sit beside the portrait (narrower); the rest run the full width.
	auto wrap = [&](const std::string& s) {
		if (!font) {
			return std::vector<std::string>{s};
		}
		const int narrow_w = std::max(1, max_w - lay.indent);
		if (lay.narrow_lines <= 0 || narrow_w >= max_w) {
			return font->wrap(s, max_w);
		}
		std::vector<std::string> lines = font->wrap(s, narrow_w);
		if (int(lines.size()) <= lay.narrow_lines) {
			return lines;
		}
		const std::string rest = join_lines(std::vector<std::string>(lines.begin() + lay.narrow_lines, lines.end()), " ");
		lines.resize(size_t(lay.narrow_lines));
		for (std::string& l : font->wrap(rest, max_w)) {
			lines.push_back(std::move(l));
		}
		return lines;
	};
	// Move whole pages from the front of lines to pages.
	auto take_full = [&](std::vector<std::string>& lines) {
		while (lines.size() > per) {
			pages.emplace_back(lines.begin(), lines.begin() + long(per));
			lines.erase(lines.begin(), lines.begin() + long(per));
		}
	};
	std::string cur;    // Text of the page being filled.
	for (size_t k = 0; k < chunks.size(); k++) {
		if (k > 0) {    // A '*' came before this chunk.
			std::vector<std::string> lines = wrap(cur);
			take_full(lines);
			if (lines.size() > 1) {
				pages.push_back(lines);    // Past the first line: new page.
				cur.clear();
			} else {
				cur = lines.empty() ? std::string() : lines[0];    // Dropped.
			}
		}
		cur += chunks[k];
	}
	std::vector<std::string> lines = wrap(cur);
	take_full(lines);
	if (!lines.empty() && !(lines.size() == 1 && lines[0].empty())) {
		pages.push_back(lines);
	}
	return pages;
}

void Mui_dialogue::show_page(const std::vector<std::string>& lines) {
	page_lines = lines;
	page_text  = join_lines(lines, " ");
	if (Mui_selftest::active()) {
		log.push_back(page_text);
	}
	dirty = true;
	paint();
	if (Tts::get().lines_wanted()) {    // Read-aloud or a voice clip pack.
		Tts::get().say(page_text, Speech_kind::conversation, speaker_info());
	}
}

void Mui_dialogue::say(const std::string& raw, bool large) {
	const std::string text = flatten_whitespace(raw);
	text_large             = large;
	text_slot              = active >= 0 && active <= 1 ? active : -1;
	text_shape             = text_slot >= 0 ? faces[size_t(text_slot)].shape : -1;
	std::string said       = history_text(text);
	if (!said.empty()) {
		history.push_back(Entry{speaker(), std::move(said), false});
	}
	std::vector<std::vector<std::string>> pages;
	if (ensure_layers()) {
		auto*       buf = static_cast<Image_buffer8*>(iwin()->get_layer_ibuf(layer));
		Mui_painter p(buf, *theme, scale);
		layout(p);
		pages = paginate(text, body_font());
	}
	if (pages.empty()) {
		pages.emplace_back();
	}
	for (size_t k = 0; k < pages.size(); k++) {
		show_page(pages[k]);
		if (k + 1 < pages.size()) {
			wait_input(Wait::page);
		}
	}
}

void Mui_dialogue::add_choice(const std::string& who, const std::string& text) {
	history.push_back(Entry{who, text, true});
	dirty = true;
	if (Tts::get().enabled()) {    // The chosen answer, once, in the Avatar's voice, before the NPC replies.
		Tts::get().say(text, Speech_kind::avatar);
	}
}

void Mui_dialogue::clear_history() {
	history.clear();
	hist_open   = false;
	hist_drag   = false;
	hist_scroll = 0;
	dirty       = true;
}

void Mui_dialogue::wait_continue() {
	wait_input(Wait::cont);
}

int Mui_dialogue::choose() {
	if (answers.empty()) {
		return -2;
	}
	// The list of answers is never read aloud; the one the player picks is (add_choice).
	return wait_input(Wait::choice);
}

/*
 *  Answers: one column of buttons, each as tall as its wrapped text needs,
 *  at the bottom of the answer area. The keys 1, 2, 3 ... run down it.
 */

TileRect Mui_dialogue::answer_rect(int i) const {
	if (i < 0 || size_t(i) >= lay.btn_y.size()) {
		return TileRect(0, 0, 0, 0);
	}
	const int aw = lay.answers.w - (lay.bar_w > 0 ? lay.bar_w + lay.gap : 0);
	return TileRect(lay.answers.x, lay.answers.y + lay.top_off + lay.btn_y[size_t(i)] - scroll, aw, lay.btn_hh[size_t(i)]);
}

int Mui_dialogue::answer_at(int x, int y) const {
	if (!choosing || !lay.answers.has_point(x, y)) {
		return -1;
	}
	for (int i = 0; i < int(answers.size()); i++) {
		if (answer_rect(i).has_point(x, y)) {
			return i;
		}
	}
	return -1;
}

void Mui_dialogue::set_focus(int i) {
	if (answers.empty()) {
		return;
	}
	focus            = std::clamp(i, 0, int(answers.size()) - 1);
	const TileRect r = answer_rect(focus);
	if (r.y < lay.answers.y) {
		scroll_by(r.y - lay.answers.y);
	} else if (r.y + r.h > lay.answers.y + lay.answers.h) {
		scroll_by(r.y + r.h - lay.answers.y - lay.answers.h);
	}
	dirty = true;
}

void Mui_dialogue::scroll_by(int dy) {
	scroll = std::clamp(scroll + dy, 0, std::max(0, lay.content_h - lay.answers.h));
	dirty  = true;
}

/*
 *  Painting.
 */

// The speaker's portrait card (the face itself goes to the portrait layer).
void Mui_dialogue::paint_card(Mui_painter& p, int slot, bool fill, bool label) {
	ignore_unused_variable_warning(label);
	if (!fill) {
		return;
	}
	const auto&    th   = *theme;
	const TileRect r    = lay.cards[slot];
	const int      rad  = p.px(th.metrics.radius);
	const int      line = std::max(2, p.px(2));
	if (th.frame_stone) {
		p.fill_rect(r, th.colour(Mui_colour::panel_alt));
		p.bevel(r, line, th.colour(Mui_colour::frame_dark), th.colour(Mui_colour::frame_light));
	} else {
		p.rounded_fill(r, rad, th.colour(Mui_colour::panel_alt));
		p.rounded_frame(r, rad, std::max(1, p.px(th.metrics.border)), th.colour(Mui_colour::frame));
	}
}

void Mui_dialogue::paint_answers(Mui_painter& p) {
	const auto&          th   = *theme;
	const uint8          surf = th.colour(Mui_colour::panel);
	const int            rad  = p.px(th.metrics.radius);
	const int            bord = std::max(1, p.px(th.metrics.border));
	const Mui_text_font* bf   = body_font();
	const int            lh   = bf ? std::max(1, bf->height()) : lay.line_h;
	// Room for the focus ring around the edge buttons.
	TileRect clip = lay.answers;
	clip.enlarge(std::max(2, p.px(2)) + 2);
	p.push_clip(clip);
	for (int i = 0; i < int(answers.size()); i++) {
		const TileRect r = answer_rect(i);
		if (r.y + r.h < lay.answers.y || r.y > lay.answers.y + lay.answers.h) {
			continue;
		}
		const bool farewell = is_farewell(answers[size_t(i)]);
		const bool hot      = i == hover;
		uint8      fill     = th.colour(farewell ? Mui_colour::panel : Mui_colour::panel_alt);
		uint8      ink      = th.colour(farewell ? Mui_colour::text_dim : Mui_colour::text);
		uint8      outline  = th.colour(Mui_colour::frame);
		if (farewell && !th.frame_stone) {
			fill = surf;    // Secondary: outline only.
		}
		if (hot) {
			fill = th.colour(Mui_colour::accent_hover);
			ink  = th.colour(Mui_colour::text_on_accent);
		}
		if (th.frame_stone) {
			p.fill_rect(r, fill);
			if (!farewell || hot) {
				p.bevel(r, std::max(1, p.px(2)), th.colour(Mui_colour::frame_light), th.colour(Mui_colour::frame_dark));
			} else {
				p.frame_rect(r, bord, th.colour(Mui_colour::frame_dark));
			}
		} else {
			p.rounded_fill(r, rad, fill);
			p.rounded_frame(r, rad, bord, outline);
		}
		// Key badge, then the wrapped text.
		const int bs = lay.btn_h - 2 * std::max(2, p.px(5));
		TileRect  badge(r.x + (lay.btn_h - bs) / 2, r.y + (lay.btn_h - bs) / 2, bs, bs);
		if (i < num_option_keys) {
			const uint8 bfill = th.colour(farewell && !hot ? Mui_colour::frame : Mui_colour::accent);
			if (th.frame_stone) {
				p.fill_rect(badge, bfill);
			} else {
				p.rounded_fill(badge, std::max(1, rad / 2), bfill);
			}
			const char key[2] = {option_keys[i], 0};
			p.text_in_idx(key, badge, Mui_font_role::small, th.colour(Mui_colour::text_on_accent), bfill, Mui_align::centre);
		}
		const int   tx = badge.x + badge.w + p.px(8);
		const auto& tl = lay.btn_lines[size_t(i)];
		int         ty = r.y + (r.h - int(tl.size()) * lh) / 2;
		for (const std::string& line : tl) {
			if (bf) {
				p.push_clip(r);
				bf->draw(p.get_buf(), line, tx, ty, ink, fill);
				p.pop_clip();
			}
			ty += lh;
		}
		if (i == focus) {
			p.focus_ring(r, th.frame_stone ? 0 : rad);
		}
	}
	p.pop_clip();
	if (lay.bar_w > 0) {
		const TileRect track(lay.answers.x + lay.answers.w - lay.bar_w, lay.answers.y, lay.bar_w, lay.answers.h);
		const int      th_h = std::max(lay.bar_w * 3, track.h * track.h / std::max(1, lay.content_h));
		const int      th_y = track.y + (track.h - th_h) * scroll / std::max(1, lay.content_h - track.h);
		p.rounded_fill(track, lay.bar_w / 2, th.colour(Mui_colour::panel_alt));
		p.rounded_fill(TileRect(track.x, th_y, track.w, th_h), lay.bar_w / 2, th.colour(Mui_colour::frame_light));
	}
}

/*
 *  The window: frame, title bar (the speaker's name) and the one X, as the
 *  Quest Journal paints them. With a background layer (opacity under 100 %)
 *  the frame and fills go there and fade; the title text and the X stay on
 *  the text layer.
 */
void Mui_dialogue::paint_window(Mui_painter& p, Mui_painter* bg) {
	const auto& th = *theme;
	Mui_window::paint_chrome(bg ? *bg : p, lay.fr, lay.inner);
	Mui_window::paint_title_text(p, lay.fr, speaker(), Mui_font_role::title);
	Mui_button close_x("mui.close", "", Mui_button::Style::flat);
	close_x.has_icon         = true;
	close_x.icon             = Mui_icon::close;
	close_x.surface_override = th.bevelled() ? th.colour(Mui_colour::frame) : th.colour(Mui_colour::window);
	close_x.flat_ink         = th.bevelled() ? Mui_colour::title_text : Mui_colour::text;
	close_x.rect             = lay.fr.close;
	close_x.paint(p);
}

// Hint text that fits `w`: the long one, else the short one, else none.
static const char* fitting_hint(Mui_painter& p, const char* full, const char* shortened, int w) {
	if (p.text_width(full, Mui_font_role::small) <= w) {
		return full;
	}
	return p.text_width(shortened, Mui_font_role::small) <= w ? shortened : "";
}

void Mui_dialogue::paint_panel(Mui_painter& p, Mui_painter* bg) {
	const auto& th = *theme;
	paint_window(p, bg);
	const uint8 surf = th.colour(Mui_colour::panel);
	for (int i = 0; i < 2; i++) {
		if (lay.card_shown[i]) {
			paint_card(bg ? *bg : p, i, true, false);
		}
	}
	// The text.
	if (const Mui_text_font* body = body_font()) {
		const uint8 ink = th.colour(text_large ? Mui_colour::danger : Mui_colour::text);
		p.push_clip(lay.text);
		for (size_t i = 0; i < page_lines.size(); i++) {
			const int x = lay.text.x + (int(i) < lay.narrow_lines ? lay.indent : 0);
			body->draw(p.get_buf(), page_lines[i], x, lay.text.y + int(i) * lay.line_h, ink, surf);
		}
		p.pop_clip();
	}
	if (choosing && lay.answers.h > 0) {
		paint_answers(p);
	}
	// Footer: hint on the left, continue cue on the right.
	const bool cont = wait == Wait::page || wait == Wait::cont;
	TileRect   hr   = lay.footer;
	if (cont) {
		hr.w         = lay.cue.x - hr.x - lay.gap;
		const int is = lay.cue.h * 4 / 5;
		p.icon(Mui_icon::arrow_down, TileRect(lay.cue.x, lay.cue.y + (lay.cue.h - is) / 2, is, is), th.colour(Mui_colour::accent));
		TileRect ct(lay.cue.x + is + lay.gap / 2, lay.cue.y, lay.cue.w - is - lay.gap / 2, lay.cue.h);
		p.text_in_idx(Strings::Continue(), ct, Mui_font_role::small, th.colour(Mui_colour::text), surf, Mui_align::left);
	}
	const char* hint = choosing ? fitting_hint(p, Strings::ChooseHint(), Strings::ChooseHintShort(), hr.w)
								: fitting_hint(p, Strings::ContinueHint(), Strings::ContinueHintShort(), hr.w);
	std::string pad_hint;
	if (Controller::last_input_was_pad()) {
		// The pad's buttons instead of the keys (exultmsg 0xFF0, 0xFF1).
		pad_hint = choosing ? Controller::with_glyphs(
									  get_text_msg(0xFF0 - msg_file_start), {Pad_button::A, Pad_button::B, Pad_button::LB})
							: Controller::with_glyphs(get_text_msg(0xFF1 - msg_file_start), {Pad_button::A, Pad_button::LB});
		hint     = pad_hint.c_str();
	}
	if (*hint) {
		p.text_in_idx(hint, hr, Mui_font_role::small, th.colour(Mui_colour::text_dim), surf, Mui_align::left);
	}
}

/*
 *  History mode: the page of the window shows a header with a close
 *  button, the entries (one speaker label per run of lines of the same
 *  speaker; chosen answers start with "> ") and a scrollbar. The window
 *  keeps its size and place.
 */
void Mui_dialogue::layout_history(Mui_painter& p) {
	const auto&          m    = theme->metrics;
	const Mui_text_font* body = body_font();
	Hist_layout          H;
	H.line_h               = body ? std::max(1, body->height()) : p.px(20);
	H.label_h              = p.line_height(Mui_font_role::heading);
	const TileRect& inner  = lay.inner;
	const int       gap    = p.px(m.gap);
	const int       head_h = std::max(H.label_h, p.px(m.control_h));
	const int       bar_w  = std::max(6, p.px(10));
	H.header               = TileRect(inner.x, inner.y, inner.w - head_h - gap, head_h);
	H.close                = TileRect(inner.x + inner.w - head_h, inner.y, head_h, head_h);
	H.footer               = lay.footer;
	const int vy           = inner.y + head_h + gap;
	const int vh           = std::max(H.line_h, H.footer.y - gap - vy);
	H.track                = TileRect(inner.x + inner.w - bar_w, vy, bar_w, vh);
	H.view                 = TileRect(inner.x, vy, inner.w - bar_w - gap, vh);
	int         y          = 0;
	bool        first      = true;
	std::string prev;
	for (const Entry& e : history) {
		if (first || e.speaker != prev) {
			if (!first) {
				y += gap;
			}
			if (!e.speaker.empty()) {
				H.lines.push_back(Hist_line{e.speaker, y, true, e.choice});
				y += H.label_h;
			}
			prev = e.speaker;
		} else {
			y += gap / 2;
		}
		first                                = false;
		const std::string              t     = e.choice ? "> " + e.text : e.text;
		const std::vector<std::string> lines = body ? body->wrap(t, std::max(1, H.view.w)) : std::vector<std::string>{t};
		for (const auto& l : lines) {
			H.lines.push_back(Hist_line{l, y, false, e.choice});
			y += H.line_h;
		}
	}
	H.content_h       = y;
	hl                = std::move(H);
	const int max_s   = hist_max_scroll();
	hist_scroll       = std::clamp(hist_scroll, 0, max_s);
	const int thumb_h = max_s > 0 ? std::max(bar_w * 3, hl.track.h * hl.view.h / std::max(1, hl.content_h)) : hl.track.h;
	const int th_h    = std::min(thumb_h, hl.track.h);
	const int th_y    = hl.track.y + (max_s > 0 ? (hl.track.h - th_h) * hist_scroll / max_s : 0);
	hl.thumb          = TileRect(hl.track.x, th_y, hl.track.w, th_h);
}

void Mui_dialogue::paint_history(Mui_painter& p, Mui_painter* bg) {
	const auto& th   = *theme;
	const uint8 surf = th.colour(Mui_colour::panel);
	const int   rad  = p.px(th.metrics.radius);
	paint_window(p, bg);
	p.text_in_idx(Strings::HistoryTitle(), hl.header, Mui_font_role::heading, th.colour(Mui_colour::text), surf, Mui_align::left);
	// Close button.
	const uint8 cfill = th.colour(Mui_colour::panel_alt);
	if (th.frame_stone) {
		p.fill_rect(hl.close, cfill);
		p.bevel(hl.close, std::max(1, p.px(2)), th.colour(Mui_colour::frame_light), th.colour(Mui_colour::frame_dark));
	} else {
		p.rounded_fill(hl.close, rad, cfill);
		p.rounded_frame(hl.close, rad, std::max(1, p.px(th.metrics.border)), th.colour(Mui_colour::frame));
	}
	TileRect ci = hl.close;
	ci.enlarge(-hl.close.h / 4);
	p.icon(Mui_icon::close, ci, th.colour(Mui_colour::text));
	// Entries.
	const Mui_text_font* body = body_font();
	p.push_clip(hl.view);
	for (const Hist_line& l : hl.lines) {
		const int y = hl.view.y + l.y - hist_scroll;
		if (y + std::max(hl.line_h, hl.label_h) < hl.view.y || y > hl.view.y + hl.view.h) {
			continue;
		}
		if (l.label) {
			p.text_idx(l.text, hl.view.x, y, Mui_font_role::heading, th.colour(Mui_colour::accent), surf);
		} else if (body) {
			body->draw(p.get_buf(), l.text, hl.view.x, y, th.colour(l.choice ? Mui_colour::text_dim : Mui_colour::text), surf);
		}
	}
	p.pop_clip();
	// Scrollbar.
	const int bw = hl.track.w;
	p.rounded_fill(hl.track, bw / 2, th.colour(Mui_colour::panel_alt));
	p.rounded_fill(hl.thumb, bw / 2, th.colour(hist_drag ? Mui_colour::accent : Mui_colour::frame_light));
	const char* hint = fitting_hint(p, Strings::HistoryHint(), Strings::HistoryHintShort(), hl.footer.w);
	if (*hint) {
		p.text_in_idx(hint, hl.footer, Mui_font_role::small, th.colour(Mui_colour::text_dim), surf, Mui_align::left);
	}
}

int Mui_dialogue::hist_max_scroll() const {
	return std::max(0, hl.content_h - hl.view.h);
}

void Mui_dialogue::hist_scroll_to(int y) {
	hist_scroll = std::clamp(y, 0, hist_max_scroll());
	dirty       = true;
}

// Opens scrolled to the bottom (the newest lines).
void Mui_dialogue::open_history() {
	if (hist_open) {
		return;
	}
	hist_open   = true;
	hist_drag   = false;
	hist_scroll = std::numeric_limits<int>::max() / 2;
	hover       = -1;
	dirty       = true;
	paint();    // Layout must be current for the next input.
}

void Mui_dialogue::close_history() {
	hist_open = false;
	hist_drag = false;
	dirty     = true;
}

/*
 *  Keys while the history is open: Escape and H close it, End goes to the
 *  bottom and closes it when already there, Home/PgUp/PgDn/Up/Down
 *  scroll. Every other key is ignored (it must not continue or choose).
 */
bool Mui_dialogue::hist_key(int key) {
	const int page = std::max(hl.line_h, hl.view.h - hl.line_h);
	switch (key) {
	case SDLK_ESCAPE:
	case SDLK_H:
		close_history();
		break;
	case SDLK_END:
		if (hist_scroll >= hist_max_scroll()) {
			close_history();
		} else {
			hist_scroll_to(hist_max_scroll());
		}
		break;
	case SDLK_HOME:
		hist_scroll_to(0);
		break;
	case SDLK_PAGEUP:
		hist_scroll_to(hist_scroll - page);
		break;
	case SDLK_PAGEDOWN:
		hist_scroll_to(hist_scroll + page);
		break;
	case SDLK_UP:
		hist_scroll_to(hist_scroll - hl.line_h);
		break;
	case SDLK_DOWN:
		hist_scroll_to(hist_scroll + hl.line_h);
		break;
	default:
		return false;
	}
	return true;
}

void Mui_dialogue::paint_faces(Mui_painter& p) {
	const int  pad    = p.px(card_pad_ref);
	const bool native = Hires_face::wanted();    // Hi-res faces (Hires_face.h): the face is drawn by its own native layer.
	for (size_t i = 0; i < 2; i++) {
		const Face& f = faces[i];
		if (!f.used || !f.drawable || !lay.card_shown[i]) {
			if (native) {
				Hires_face::hide(int(i));
			}
			Hires_body::hide(int(i));
			continue;
		}
		if (lay.body_card[i]) {
			// The card was laid out for a full body (Hires_body.h): the body replaces the face.
			TileRect bin = lay.cards[i];
			bin.enlarge(-pad);
			if (Hires_body::show(int(i), f.shape, f.frame, bin.x, bin.y, bin.w, bin.h, face_z)) {
				Hires_face::hide(int(i));
				continue;
			}
		}
		Hires_body::hide(int(i));
		ShapeID      sid(f.shape, f.frame, SF_FACES_VGA);
		Shape_frame* fr = sid.get_shape();
		if (!fr || fr->get_width() <= 0 || fr->get_height() <= 0) {
			if (native) {
				Hires_face::hide(int(i));
			}
			continue;
		}
		const int fw = fr->get_width();
		const int fh = fr->get_height();
		TileRect  in = lay.cards[i];
		in.enlarge(-pad);
		const int s = std::min(in.w / fw, in.h / fh);
		if (native) {
			// The same rectangle the 8-bit face would fill: the card's inside, or the integer scale's size centred in it.
			const TileRect box = s < 1 ? in : TileRect(in.x + (in.w - fw * s) / 2, in.y + (in.h - fh * s) / 2, fw * s, fh * s);
			if (Hires_face::show(int(i), sid, box.x, box.y, box.w, box.h, face_z)) {
				continue;
			}
		}
		if (s < 1) {
			p.blit_shape(fr, in, true);    // Too big for the card (the large faces): shrink.
			continue;
		}
		const int w = fw * s;
		const int h = fh * s;
		p.blit_shape(fr, TileRect(in.x + (in.w - w) / 2, in.y + (in.h - h) / 2, w, h), false);
	}
}

void Mui_dialogue::paint() {
	if (!ensure_layers()) {
		return;
	}
	const bool visible = choosing || hist_open || faces[0].used || faces[1].used;
	if (!visible) {
		if (shown) {
			hide();
		}
		return;
	}
	Image_window* w    = iwin();
	auto*         buf  = static_cast<Image_buffer8*>(w->get_layer_ibuf(layer));
	auto*         fbuf = static_cast<Image_buffer8*>(w->get_layer_ibuf(face_layer));
	buf->clear_clip();
	buf->fill8(255);
	fbuf->clear_clip();
	fbuf->fill8(255);
	Mui_painter p(buf, *theme, scale);
	// The frame and fills of the panel, below the text, when the opacity is under 100%.
	Image_buffer8*               bbuf = bg_layer >= 0 ? static_cast<Image_buffer8*>(w->get_layer_ibuf(bg_layer)) : nullptr;
	std::unique_ptr<Mui_painter> bp;
	if (bbuf) {
		bbuf->clear_clip();
		bbuf->fill8(255);
		bp = std::make_unique<Mui_painter>(bbuf, *theme, scale);
	}
	layout(p);
	if (hist_open) {
		layout_history(p);
		paint_history(p, bp.get());
	} else {
		paint_panel(p, bp.get());
	}
	buf->clear_clip();
	if (bbuf) {
		bbuf->clear_clip();
		w->layer_set_dirty(bg_layer);
		w->layer_set_visible(bg_layer, true);
	}
	Mui_painter fp(fbuf, *theme, scale);
	if (!hist_open) {    // The portraits are hidden while the history is open.
		paint_faces(fp);
	} else {
		Hires_face::hide_all();
		Hires_body::hide_all();
	}
	fbuf->clear_clip();
	w->layer_set_dirty(layer);
	w->layer_set_dirty(face_layer);
	w->layer_set_visible(layer, true);
	w->layer_set_visible(face_layer, !hist_open);
	shown = true;
	dirty = false;
	Game_window::get_instance()->set_painted();
}

bool Mui_dialogue::part_rect(const std::string& part, TileRect& r) {
	if (!ensure_layers()) {
		return false;
	}
	if (dirty) {
		paint();    // Layout must be current.
	}
	if (part == "text") {
		r = lay.text;
		return true;
	}
	if (part == "panel") {
		r = lay.panel;
		return true;
	}
	if (part == "title") {
		r = lay.fr.title;
		return true;
	}
	if (part == "close") {
		r = lay.fr.close;
		return true;
	}
	if (part == "footer") {
		r = lay.footer;
		return true;
	}
	if (part == "answers") {
		r = lay.answers;
		return choosing;
	}
	if (part == "face") {
		r = lay.portrait;
		return lay.portrait.w > 0;
	}
	if (part.compare(0, 8, "history.") == 0) {
		const std::string what = part.substr(8);
		r                      = what == "close" ? hl.close : what == "thumb" ? hl.thumb : hl.track;
		return hist_open && (what == "close" || what == "thumb" || what == "track");
	}
	if (part == "continue") {
		r = lay.cue;
		return wait == Wait::page || wait == Wait::cont;
	}
	if (part == "face.0" || part == "face.1") {
		const int i = part[5] - '0';
		r           = lay.cards[i];
		return lay.card_shown[i];
	}
	if (part.compare(0, 7, "answer.") == 0 && choosing) {
		const int i = std::atoi(part.c_str() + 7);
		if (i < 0 || i >= int(answers.size())) {
			return false;
		}
		set_focus(i);    // Scroll it into view.
		if (dirty) {
			paint();
		}
		r = answer_rect(i);
		return true;
	}
	return false;
}

bool Mui_dialogue::frame_metrics(Mui_frame_rects& out) {
	if (!ensure_layers()) {
		return false;
	}
	if (dirty) {
		paint();
	}
	out = lay.fr;
	return true;
}

int Mui_dialogue::layer_pixel(bool background, int x, int y) const {
	const int handle = background ? bg_layer : layer;
	if (handle < 0 || x < 0 || y < 0 || x >= layer_w || y >= layer_h) {
		return -1;
	}
	return static_cast<Image_buffer8*>(iwin()->get_layer_ibuf(handle))->get_pixel8(x, y);
}

bool Mui_dialogue::to_layer(int sx, int sy, int& lx, int& ly) const {
	return layer >= 0 && iwin()->screen_to_layer(layer, sx, sy, lx, ly);
}

/*
 *  Wait for input, modelled on the static Get_click loop in exult.cc:
 *  palette rotation, paused timer queue, focus events and the Ctrl+Alt+S
 *  screenshot. Continue: left or right click, Space, Enter, Escape or any
 *  printable key. Choice: the keys 1-9, a-z, arrows/Tab and Enter/Space,
 *  a click on an answer; Escape or right click return -2. Wheel up over
 *  the panel, PgUp, Home, H or Up (not choosing) open the history; while
 *  it is open no input continues or chooses.
 */
int Mui_dialogue::wait_input(Wait mode) {
	Game_window*              gwin      = Game_window::get_instance();
	Image_window*             w         = gwin->get_win();
	const Mouse::Mouse_shapes saveshape = Mouse::mouse()->get_shape();
	Mouse::mouse()->set_shape(Mouse::hand);
	wait  = mode;
	hover = -1;
	if (mode == Wait::choice) {
		set_focus(focus);
	}
	dirty = true;
	paint();
	Mouse::mouse()->show();
	gwin->show(true);
	gwin->get_tqueue()->pause(Game::get_ticks());
	g_waiting_for_click       = true;
	SDL_Renderer* renderer    = SDL_GetRenderer(w->get_screen_window());
	uint32        last_rotate = 0;
	float         last_mx     = -1;
	float         last_my     = -1;
	bool          rightclick  = false;
	bool          bar_press   = false;    // Left button went down on the history scrollbar.
	// Auto-advance of text pages (never of choices): reading time of the
	// page, at least 1.5 s; it starts again when the history closes.
	const uint32 read_ms
			= advance_ms > 0 && mode != Wait::choice ? std::max<uint32>(1500, uint32(page_text.size()) * uint32(advance_ms)) : 0;
	uint32 deadline = SDL_GetTicks() + read_ms;
	int    result   = -1;
	bool   done     = false;
	auto   hover_at = [&](int sx, int sy) {
        int lx;
        int ly;
        if (mode == Wait::choice && !hist_open && to_layer(sx, sy, lx, ly)) {
            const int h = answer_at(lx, ly);
            if (h != hover) {
                hover = h;
                dirty = true;
            }
        }
	};
	while (!done) {
		Delay();
		const uint32 bench_b0 = gwin->blits;
		Ui_frame_timing::frame_begin();
		if (Tts::get().enabled()) {
			Tts::get().pump();    // Lets the platform voice deliver its audio.
		}
		const uint32 ticks = SDL_GetTicks();
		Game::set_ticks(ticks);
		Audio_mix::pump(ticks);    // A music fade goes on while the conversation holds the game.
		Mui_selftest::on_dialogue_frame();
		Mouse::mouse()->hide();
		Mouse::mouse_update = false;
		const int rot_speed = 100 << (w->fast_palette_rotate() ? 0 : 1);
		if (ticks > last_rotate + rot_speed) {
			w->rotate_colors(0xfc, 3, 0);
			w->rotate_colors(0xf8, 4, 0);
			w->rotate_colors(0xf4, 4, 0);
			w->rotate_colors(0xf0, 4, 0);
			w->rotate_colors(0xe8, 8, 0);
			w->rotate_colors(0xe0, 8, 1);
			while (ticks > last_rotate + rot_speed) {
				last_rotate += rot_speed;
			}
			if (!w->is_palettized()) {
				gwin->set_painted();
			}
		}
		// Hover follows the real mouse when it moves.
		if (!Mouse::use_touch_input && renderer) {
			float fx;
			float fy;
			float rx;
			float ry;
			SDL_GetMouseState(&fx, &fy);
			if ((fx != last_mx || fy != last_my) && SDL_RenderCoordinatesFromWindow(renderer, fx, fy, &rx, &ry)) {
				last_mx = fx;
				last_my = fy;
				hover_at(int(rx), int(ry));
			}
		}
		SDL_Event event;
		// A held d-pad direction repeats as its key (gamepad, conversation map).
		bool pad_key = false;    // The event below is a key made from a pad button.
		{
			Pad_logic::Win_action act;
			SDL_Keycode           key;
			if (Controller::window_repeat(ticks, Pad_context::conversation, act, false) && Controller::window_key(act, key)) {
				SDL_zero(event);
				event.type     = SDL_EVENT_KEY_DOWN;
				event.key.key  = key;
				event.key.down = true;
				pad_key        = true;
			}
		}
		while (!done && (pad_key || SDL_PollEvent(&event))) {
			if (!pad_key) {
				SDL_ConvertEventToRenderCoordinates(renderer, &event);
				// The pad's buttons are the keys the loop below already knows: A is
				// Enter, B is Escape, the d-pad the arrows, LB and the left trigger
				// with RT page up (the history). Keys and clicks take the hints back.
				Pad_logic::Win_action act;
				SDL_Keycode           key;
				if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_DOWN
					|| event.type == SDL_EVENT_MOUSE_MOTION) {
					Controller::observe(event, false);
				} else if (
						(event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION)
						&& Controller::window_event(event, Pad_context::conversation, act, false)) {
					if (!Controller::window_key(act, key)) {
						continue;
					}
					SDL_zero(event);
					event.type     = SDL_EVENT_KEY_DOWN;
					event.key.key  = key;
					event.key.down = true;
				}
			}
			pad_key = false;
			switch (event.type) {
			case SDL_EVENT_MOUSE_BUTTON_DOWN: {
				if (event.button.button == 3) {
					rightclick = true;
				}
				int lx;
				int ly;
				// The title bar drags the window; the X is pressed here and acts on release.
				if (event.button.button == 1 && to_layer(int(event.button.x), int(event.button.y), lx, ly)
					&& lay.fr.title.has_point(lx, ly)) {
					if (lay.fr.close.has_point(lx, ly)) {
						close_press = true;
					} else {
						drag       = true;
						drag_moved = false;
						grab_x     = lx - lay.panel.x;
						grab_y     = ly - lay.panel.y;
					}
					break;
				}
				if (hist_open && event.button.button == 1 && to_layer(int(event.button.x), int(event.button.y), lx, ly)) {
					bar_press = hl.track.has_point(lx, ly);
					if (hl.thumb.has_point(lx, ly)) {
						hist_drag = true;
						hist_grab = ly - hl.thumb.y;
						dirty     = true;
					} else if (bar_press) {    // Track: a page towards the click.
						const int page = std::max(hl.line_h, hl.view.h - hl.line_h);
						hist_scroll_to(hist_scroll + (ly < hl.thumb.y ? -page : page));
					}
				}
				break;
			}
			case SDL_EVENT_MOUSE_BUTTON_UP: {
				if (event.button.button == 1 && (drag || close_press)) {
					int lx;
					int ly;
					if (drag) {
						drag = false;
						if (drag_moved) {
							save_position();
						}
					} else {
						close_press = false;
						// The X does what Escape does.
						if (to_layer(int(event.button.x), int(event.button.y), lx, ly) && lay.fr.close.has_point(lx, ly)) {
							if (hist_open) {
								close_history();
							} else if (mode == Wait::choice) {
								result = -2;
								done   = true;
							} else {
								done = true;
							}
						}
					}
					break;
				}
				if (hist_open) {
					// A click outside the scrollbar closes the history.
					if (event.button.button == 3) {
						rightclick = false;
						close_history();
					} else if (event.button.button == 1) {
						if (!hist_drag && !bar_press) {
							close_history();
						}
						hist_drag = false;
						bar_press = false;
						dirty     = true;
					}
					break;
				}
				if (event.button.button == 3) {
					if (rightclick) {
						rightclick = false;
						result     = -2;
						done       = true;
					}
					break;
				}
				if (event.button.button != 1) {
					break;
				}
				if (mode != Wait::choice) {
					done = true;
					break;
				}
				int lx;
				int ly;
				if (to_layer(int(event.button.x), int(event.button.y), lx, ly)) {
					const int i = answer_at(lx, ly);
					if (i >= 0) {
						result = i;
						done   = true;
					}
				}
				break;
			}
			case SDL_EVENT_MOUSE_MOTION: {
				int mx;
				int my;
				w->screen_to_game(int(event.motion.x), int(event.motion.y), gwin->get_fastmouse(), mx, my);
				Mouse::mouse()->move(mx, my);
				Mouse::mouse_update = true;
				hover_at(int(event.motion.x), int(event.motion.y));
				int lx;
				int ly;
				if (drag && to_layer(int(event.motion.x), int(event.motion.y), lx, ly)) {
					const int ox = lay.panel.x;
					const int oy = lay.panel.y;
					set_window_pos(lx - grab_x, ly - grab_y);
					drag_moved = drag_moved || user_x != ox || user_y != oy;
				}
				if (hist_drag && to_layer(int(event.motion.x), int(event.motion.y), lx, ly)) {
					const int range = hl.track.h - hl.thumb.h;
					if (range > 0) {
						hist_scroll_to((ly - hist_grab - hl.track.y) * hist_max_scroll() / range);
					}
				}
				break;
			}
			case SDL_EVENT_MOUSE_WHEEL: {
				int lx;
				int ly;
				if (!to_layer(int(event.wheel.mouse_x), int(event.wheel.mouse_y), lx, ly)) {
					break;
				}
				float            dy = event.wheel.y;
				const Wheel_step ws = classify_wheel(event.wheel);
				if (ws.precise) {
					// A trackpad swipe: act per whole notch, not per tiny event.
					dy = float(wheel_acc.take(ws.dy));
					if (dy == 0) {
						break;
					}
				}
				if (hist_open) {
					const int lines = dy > 0 ? -3 : dy < 0 ? 3 : 0;
					hist_scroll_to(hist_scroll + lines * hl.line_h);
				} else if (mode == Wait::choice && lay.answers.has_point(lx, ly) && (lay.bar_w > 0 || dy < 0)) {    // Scrollable
																													// answers.
					scroll_by(-int(dy) * std::max(lay.btn_h, lay.answers.h / 4));
				} else if (dy > 0 && lay.panel.has_point(lx, ly)) {
					open_history();
				}
				break;
			}
			case SDL_EVENT_KEY_DOWN: {
				const SDL_Keycode c   = event.key.key;
				const SDL_Keymod  mod = event.key.mod;
				switch (c) {
				case SDLK_RSHIFT:
				case SDLK_LSHIFT:
				case SDLK_RCTRL:
				case SDLK_LCTRL:
				case SDLK_RALT:
				case SDLK_LALT:
				case SDLK_RGUI:
				case SDLK_LGUI:
				case SDLK_NUMLOCKCLEAR:
				case SDLK_CAPSLOCK:
				case SDLK_SCROLLLOCK:
					continue;
				default:
					break;
				}
				if (c == SDLK_S && (mod & SDL_KMOD_ALT) && (mod & SDL_KMOD_CTRL)) {
					make_screenshot(true);
					break;
				}
				if (hist_open) {
					hist_key(int(c));
					break;
				}
				// History keys: PgUp, Home, H (unless it picks an answer)
				// and Up while not choosing.
				const bool h_answers
						= mode == Wait::choice && int(std::strchr(option_keys, 'h') - option_keys) < int(answers.size());
				if (c == SDLK_PAGEUP || c == SDLK_HOME || (c == SDLK_UP && mode != Wait::choice) || (c == SDLK_H && !h_answers)) {
					open_history();
					break;
				}
				if (mode == Wait::choice) {
					const int n    = int(answers.size());
					const int rows = std::max(1, lay.rows);
					switch (c) {
					case SDLK_ESCAPE:
						result = -2;
						done   = true;
						break;
					case SDLK_UP:
						set_focus(focus - 1);
						break;
					case SDLK_DOWN:
						set_focus(focus + 1);
						break;
					case SDLK_LEFT:
						if (focus - rows >= 0) {
							set_focus(focus - rows);
						}
						break;
					case SDLK_RIGHT:
						if (focus + rows < n) {
							set_focus(focus + rows);
						}
						break;
					case SDLK_TAB:
						set_focus((focus + ((mod & SDL_KMOD_SHIFT) ? n - 1 : 1)) % std::max(1, n));
						break;
					case SDLK_RETURN:
					case SDLK_KP_ENTER:
					case SDLK_SPACE:
						if (focus >= 0 && focus < n) {
							result = focus;
							done   = true;
						}
						break;
					default:
						if (!(mod & SDL_KMOD_SHIFT) && c < 128) {
							const char* k = std::strchr(option_keys, int(c));
							if (c != 0 && k && int(k - option_keys) < n) {
								result = int(k - option_keys);
								done   = true;
							}
						}
						break;
					}
					break;
				}
				// Continue.
				if (c == SDLK_ESCAPE || c == SDLK_RETURN || c == SDLK_KP_ENTER || (c >= ' ' && c < 127)) {
					done = true;
				}
				break;
			}
			case SDL_EVENT_WINDOW_FOCUS_GAINED:
				gwin->get_focus();
				break;
			case SDL_EVENT_WINDOW_FOCUS_LOST:
				gwin->lose_focus();
				break;
			default:
				break;
			}
		}
		if (!done && read_ms > 0) {
			if (hist_open) {
				deadline = ticks + read_ms;
			} else if (ticks >= deadline) {
				done = true;
			}
		}
		if (dirty && !done) {
			const Ui_frame_timing::Scope ui_frame_paint(Ui_frame_timing::Part::ui);
			paint();
		}
		Mouse::mouse()->show();
		bool ui_frame_shown;
		{
			const Ui_frame_timing::Scope ui_frame_show(Ui_frame_timing::Part::show);
			ui_frame_shown = gwin->show();
		}
		if (!ui_frame_shown && Mouse::mouse_update) {
			Mouse::mouse()->blit_dirty();
		}
		Ui_frame_timing::frame_end(true, gwin->blits != bench_b0);
	}
	g_waiting_for_click = false;
	if (Tts::get().lines_wanted()) {    // The page was advanced, an answer chosen, or Escape pressed.
		Tts::get().stop(result == -2 ? "escape" : mode == Wait::choice ? "answered" : "advance");
	}
	gwin->get_tqueue()->resume(Game::get_ticks());
	Mouse::mouse()->set_shape(saveshape);
	wait  = Wait::none;
	hover = -1;
	dirty = true;
	paint();
	return result;
}
