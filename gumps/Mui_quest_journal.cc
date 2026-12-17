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

#include "Mui_quest_journal.h"

#include "Mui_codex_section.h"
#include "Mui_font.h"
#include "actors.h"
#include "codexlog.h"
#include "gamewin.h"
#include "items.h"
#include "questlog.h"
#include "shapeid.h"
#include "vgafile.h"
#include "worldmap.h"

#include <SDL3/SDL_keyboard.h>

#include <algorithm>
#include <cctype>

namespace {
	class Strings {
	public:
		static auto Msg(unsigned id) {
			return get_text_msg(id - unsigned(msg_file_start));
		}

		static auto Title() {
			return Msg(0xE27);
		}

		static auto Search() {
			return Msg(0xE28);
		}

		static auto State() {
			return Msg(0xE29);
		}

		static auto All() {
			return Msg(0xE2A);
		}

		// 0 = Not started, 1 = Started, 2 = Completed, 3 = Failed.
		static auto StateName(int i) {
			return Msg(0xE2B + unsigned(i));
		}

		static auto Region() {
			return Msg(0xE2F);
		}

		static auto AllRegions() {
			return Msg(0xE30);
		}

		static auto Sort() {
			return Msg(0xE31);
		}

		static auto SortName(int i) {
			return Msg(0xE32 + unsigned(i));
		}

		static auto Reset() {
			return Msg(0xE37);
		}

		static auto GivenBy() {
			return Msg(0xE39);
		}

		static auto Changed() {
			return Msg(0xE3A);
		}

		static auto Tale() {
			return Msg(0xE3B);
		}

		static auto CurrentStep() {
			return Msg(0xE3C);
		}

		static auto StepsSoFar() {
			return Msg(0xE3D);
		}

		static auto Hints() {
			return Msg(0xEB0);
		}

		static auto HintLabel(int tier) {
			return Msg(unsigned(0xEB3 + tier));    // Hint 1, Hint 2, Solution.
		}

		static auto ClickToReveal() {
			return Msg(0xEB6);
		}

		static auto RevealFirst() {
			return Msg(0xEB7);
		}

		static auto Nothing() {
			return Msg(0xE3E);
		}

		static auto NoMatch() {
			return Msg(0xE3F);
		}

		static auto Shown() {
			return Msg(0xE90);
		}

		static auto Elsewhere() {
			return Msg(0xE91);
		}

		static auto DefaultHelp() {
			return Msg(0xE92);
		}

		static auto SearchHelp() {
			return Msg(0xE95);
		}

		static auto StateHelp() {
			return Msg(0xE96);
		}

		static auto RegionHelp() {
			return Msg(0xE4B);
		}

		static auto SortHelp() {
			return Msg(0xE4C);
		}

		static auto ListHelp() {
			return Msg(0xE4D);
		}

		static auto ResetHelp() {
			return Msg(0xE4E);
		}

		static auto Done() {
			return Msg(0xE93);
		}

		static auto FailedLine() {
			return Msg(0xE94);
		}

		static auto Day() {
			return Msg(0xCA1);
		}

		static auto MainQuest() {
			return Msg(0x107B);
		}

		static auto SideQuests() {
			return Msg(0x107C);
		}
	};

	// Remembered until the game is closed (not saved, no config key).
	struct Memory {
		int            state = 0;    // 0 All, 1 Not started, 2 Started, 3 Completed, 4 Failed.
		int            sort  = 0;
		std::string    region;      // Empty = all regions.
		std::string    selected;    // Quest id.
		Mui_tree_state tree;        // Open groups of the list ("main", "side").
		bool           tree_set = false;
		int            section  = 0;    // 0 Quests, 1 Bestiary, 2 Library, 3 Journey (the last three only while the codex is on).
	};

	Memory& memory() {
		static Memory m;
		return m;
	}

	constexpr float portrait_ref = 88;

	std::string lower(std::string s) {
		for (auto& c : s) {
			c = char(std::tolower(static_cast<unsigned char>(c)));
		}
		return s;
	}

	std::string format_shown(int shown, int total) {
		std::string s = Strings::Shown();
		const auto  a = s.find("%1");
		if (a != std::string::npos) {
			s.replace(a, 2, std::to_string(shown));
		}
		const auto b = s.find("%2");
		if (b != std::string::npos) {
			s.replace(b, 2, std::to_string(total));
		}
		return s;
	}

	std::string day_text(int day) {
		return day < 0 ? std::string() : std::string(Strings::Day()) + " " + std::to_string(day);
	}

	// 0 = Not started ... 3 = Failed.
	int state_slot(Quest_status s) {
		switch (s) {
		case Quest_status::started:
			return 1;
		case Quest_status::completed:
			return 2;
		case Quest_status::failed:
			return 3;
		default:
			return 0;
		}
	}

	Mui_colour state_colour(Quest_status s) {
		switch (s) {
		case Quest_status::started:
			return Mui_colour::warning;
		case Quest_status::completed:
			return Mui_colour::success;
		case Quest_status::failed:
			return Mui_colour::danger;
		default:
			return Mui_colour::text_dim;
		}
	}

	// Glyph and word, so the state never rests on colour alone. Returns the
	// width used.
	int paint_state(Mui_painter& p, Quest_status s, int x, int y, Mui_font_role role, uint8 ink, uint8 bg, int max_w) {
		const int      lh = p.line_height(role);
		const int      g  = std::max(p.px(10), lh * 7 / 10);
		const TileRect gr(x, y + (lh - g) / 2, g, g);
		switch (s) {
		case Quest_status::started:
			p.rounded_fill(gr, g / 2, ink);
			break;
		case Quest_status::completed:
			p.icon(Mui_icon::check, gr, ink);
			break;
		case Quest_status::failed:
			p.icon(Mui_icon::close, gr, ink);
			break;
		default:
			p.rounded_frame(gr, g / 2, std::max(1, p.px(1.5f)), ink);
			break;
		}
		const std::string word = Strings::StateName(state_slot(s));
		const int         tx   = x + g + p.px(6);
		p.text_in_idx(word, TileRect(tx, y, std::max(1, max_w - g - p.px(6)), lh), role, ink, bg, Mui_align::left);
		return g + p.px(6) + p.text_width(word, role);
	}

	char initial(const std::string& s) {
		for (const char c : s) {
			if (std::isalnum(static_cast<unsigned char>(c))) {
				return char(std::toupper(static_cast<unsigned char>(c)));
			}
		}
		return '?';
	}
}    // namespace

/*
 *  One quest as shown.
 */

struct Mui_quest_window::Row {
	const Quest_def* def    = nullptr;
	Quest_status     status = Quest_status::known;    // Never 'unknown' here.
	int              day    = -1;
	unsigned         seq    = 0;
	size_t           order  = 0;    // Position in the quest file.
	std::string      giver;         // NPC name, empty = none.
	std::string      region;
	std::string      hay;                              // Lower case text the search looks at.
	int              face      = -1;                   // Face shape of the giver, -1 = none.
	int              cur_step  = -1;                   // Started quests only.
	int              hint_rank = -1;                   // Stage rank of the hints, -1 = none (option off, no file or no hint).
	std::string      hint[Quest_hints::tier_total];    // Hint 1, Hint 2, Solution at this stage; empty = none.
	bool             hint_shown[Quest_hints::tier_total] = {false, false, false};    // Revealed by the player.
};

namespace {
	using Row = Mui_quest_window::Row;

	// The face of a giver, or a disc with an initial.
	void paint_portrait(Mui_painter& p, const Row& r, const TileRect& box, bool on_accent) {
		TileRect f = box;
		f.enlarge(1);
		if (r.face >= 0) {
			ShapeID      sid(r.face, 0, SF_FACES_VGA);
			Shape_frame* fr = sid.get_shape();
			if (fr && fr->get_width() > 0 && fr->get_height() > 0) {
				p.frame_rect(f, 1, p.col(Mui_colour::frame_dark));
				const int fw = fr->get_width();
				const int fh = fr->get_height();
				const int s  = std::min(box.w / fw, box.h / fh);
				if (s < 1) {
					p.blit_shape(fr, box, true);
				} else {
					const int w = fw * s;
					const int h = fh * s;
					p.blit_shape(fr, TileRect(box.x + (box.w - w) / 2, box.y + (box.h - h) / 2, w, h), false);
				}
				return;
			}
		}
		const uint8    fill = p.col(on_accent ? Mui_colour::text_on_accent : Mui_colour::accent);
		const uint8    ink  = p.col(on_accent ? Mui_colour::accent : Mui_colour::text_on_accent);
		const int      d    = std::min(box.w, box.h);
		const TileRect c(box.x + (box.w - d) / 2, box.y + (box.h - d) / 2, d, d);
		p.rounded_fill(c, d / 2, fill);
		const std::string letter(1, initial(r.giver.empty() ? r.def->title : r.giver));
		p.text_in_idx(letter, c, d >= p.px(60) ? Mui_font_role::title : Mui_font_role::body, ink, fill, Mui_align::centre);
	}

	/*
	 *  The whole body: filters on top, the list on the left and the details
	 *  on the right, sized to the visible area so the list and the details
	 *  scroll by themselves. Children: 0 filters, 1 count line, 2 list (or
	 *  an empty-state label), 3 details.
	 */
	class Journal_body : public Mui_box {
	public:
		Journal_body() : Mui_box(Dir::vertical, "quests.body") {}

		// The journey page: one pane over the whole width instead of the list and the details.
		bool single_pane = false;

		void measure(Mui_painter& p, int avail_w, int& w, int& h) override {
			w = avail_w;
			h = viewport(p);
		}

		void layout(Mui_painter& p) override {
			// The last two children are the list and the details (or the one page); those before are rows.
			const size_t panes = single_pane ? 1 : 2;
			if (children.size() < panes + 1) {
				return;
			}
			const size_t rows = children.size() - panes;
			const int    g    = gap_px(p);
			int          y    = rect.y;
			for (size_t i = 0; i < rows; i++) {
				int cw = 0;
				int ch = 0;
				children[i]->measure(p, rect.w, cw, ch);
				children[i]->rect = TileRect(rect.x, y, rect.w, ch);
				children[i]->layout(p);
				y += ch + g;
			}
			const int ph     = std::max(1, rect.y + rect.h - y);
			int       tree_w = 0;
			int       lw     = 0;
			int       rw     = 0;
			Mui_window::columns(rect.w, g, false, true, tree_w, lw, rw);
			for (size_t i = rows; i < children.size(); i++) {
				if (single_pane) {
					int cw = 0;
					int ch = 0;
					children[i]->measure(p, rect.w, cw, ch);
					children[i]->rect = TileRect(rect.x, y, rect.w, ph);
					children[i]->layout(p);
					continue;
				}
				const int cwant = i == rows ? lw : rw;
				int       cw    = 0;
				int       ch    = 0;
				children[i]->measure(p, cwant, cw, ch);
				children[i]->rect = TileRect(i == rows ? rect.x : rect.x + lw + g, y, cwant, ph);
				children[i]->layout(p);
			}
		}

	private:
		// The visible height of the window body, less the box padding the
		// shell adds around this widget.
		int viewport(Mui_painter& p) const {
			const Mui_widget* top = this;
			while (top->parent) {
				top = top->parent;
			}
			int pad = 0;
			if (const auto* box = dynamic_cast<const Mui_box*>(parent)) {
				pad = p.px(box->pad) * 2;
			}
			return top->rect.h > 0 ? std::max(p.px(200), top->rect.h - pad) : p.px(480);
		}
	};

	// A dropdown with a fixed least width, so a short choice still has room.
	class Wide_dropdown : public Mui_dropdown {
	public:
		Wide_dropdown(
				std::string id_, std::vector<std::string> options_, int index_, std::function<void(int)> change, float min_ref)
				: Mui_dropdown(std::move(id_), std::move(options_), index_, std::move(change)), min_w(min_ref) {}

		void measure(Mui_painter& p, int avail_w, int& w, int& h) override {
			Mui_dropdown::measure(p, avail_w, w, h);
			w = std::min(std::max(w, p.px(min_w)), avail_w);
		}

	private:
		float min_w;
	};

	// Text for an empty list.
	class Empty_note : public Mui_label {
	public:
		Empty_note(std::string text_) : Mui_label(std::move(text_), Mui_font_role::body, Mui_colour::text_dim, true) {
			id = "quests.empty";
		}
	};
}    // namespace

/*
 *  One hint of the details pane: hidden until the player clicks it (or
 *  activates it with Enter, Space or the pad), then the text.
 */
namespace {
	class Hint_entry : public Mui_widget {
	public:
		Hint_entry(std::string id_, int tier_) : Mui_widget(std::move(id_)), tier(tier_) {
			focusable = true;
			visible   = false;
		}

		int                   tier;
		std::string           text;
		bool                  shown  = false;    // Revealed.
		bool                  locked = false;    // An earlier hint is still hidden.
		std::function<void()> on_reveal;

		void measure(Mui_painter& p, int avail_w, int& w, int& h) override {
			w = avail_w;
			h = p.px(8) * 2 + p.line_height(Mui_font_role::body);
			if (shown) {
				const int tw = std::max(1, avail_w - 2 * p.px(10));
				h += p.px(4) + int(p.font(Mui_font_role::body)->wrap(text, tw).size()) * p.line_height(Mui_font_role::body);
			}
		}

		void paint(Mui_painter& p) override {
			const bool  hot  = is_live() && is_hover() && !shown && !locked;
			const uint8 bg   = hot ? Mui_theme::blend_index(p.col(Mui_colour::panel), p.col(Mui_colour::accent), 1, 4)
								   : p.col(Mui_colour::panel);
			const uint8 ink  = p.col(locked ? Mui_colour::text_dim : Mui_colour::text);
			const uint8 dim  = p.col(Mui_colour::text_dim);
			const int   pad  = p.px(10);
			const int   vpad = p.px(8);
			const int   lh   = p.line_height(Mui_font_role::body);
			if (p.get_theme().panel_parchment) {
				p.fill_rect(rect, bg);
				p.bevel(rect, std::max(1, p.px(1)), p.col(Mui_colour::frame_light), p.col(Mui_colour::frame_dark));
			} else {
				p.rounded_fill(rect, p.px(p.get_theme().metrics.radius), bg);
			}
			const std::string label = Strings::HintLabel(tier);
			p.text_in_idx(
					label, TileRect(rect.x + pad, rect.y + vpad, rect.w - 2 * pad, lh), Mui_font_role::body, ink, bg,
					Mui_align::left);
			if (!shown) {
				p.text_in_idx(
						locked ? Strings::RevealFirst() : Strings::ClickToReveal(),
						TileRect(rect.x + pad, rect.y + vpad, rect.w - 2 * pad, lh), Mui_font_role::small, dim, bg,
						Mui_align::right);
			} else {
				int y = rect.y + vpad + lh + p.px(4);
				for (const auto& line : p.font(Mui_font_role::body)->wrap(text, std::max(1, rect.w - 2 * pad))) {
					p.text_in_idx(
							line, TileRect(rect.x + pad, y, rect.w - 2 * pad, lh), Mui_font_role::body, p.col(Mui_colour::hint), bg,
							Mui_align::left);
					y += lh;
				}
			}
			if (is_focus()) {
				p.focus_ring(rect, p.get_theme().panel_parchment ? 0 : p.px(p.get_theme().metrics.radius));
			}
		}

		bool on_mouse_down(int x, int y, int button) override {
			ignore_unused(x, y);
			return button == 1;
		}

		bool on_mouse_up(int x, int y, int button, bool inside) override {
			ignore_unused(x, y);
			if (button == 1 && inside) {
				activate();
			}
			return true;
		}

		bool activate() override {
			if (!is_live() || shown || locked || !on_reveal) {
				return false;
			}
			auto cb = on_reveal;
			cb();
			return true;
		}

		void on_focus() override {
			for (Mui_widget* a = parent; a; a = a->parent) {
				if (auto* sv = dynamic_cast<Mui_scroll_view*>(a)) {
					sv->ensure_visible(rect);
					break;
				}
			}
		}

		// For the test driver: hidden, locked or the text.
		std::string value_text() const override {
			return shown ? text : locked ? "<locked>" : "<hidden>";
		}
	};
}    // namespace

/*
 *  The details of the selected quest, painted directly.
 */

namespace {
	class Quest_details : public Mui_widget {
	public:
		explicit Quest_details(Mui_quest_window& w) : Mui_widget("quests.details"), owner(w) {
			static const char* ids[] = {"quests.hint1", "quests.hint2", "quests.hint3"};
			for (int t = 0; t < Quest_hints::tier_total; t++) {
				hint_w[t]            = std::make_unique<Hint_entry>(ids[t], t);
				hint_w[t]->parent    = this;
				hint_w[t]->on_reveal = [this, t] {
					owner.reveal_hint(t);
				};
			}
		}

		void layout(Mui_painter& p) override {
			run(p, nullptr, rect.w);    // Places the hint entries.
		}

		Mui_widget* hit(int x, int y) override {
			if (!visible || !rect.has_point(x, y)) {
				return nullptr;
			}
			for (auto& h : hint_w) {
				if (Mui_widget* w = h->hit(x, y)) {
					return w;
				}
			}
			return this;
		}

		void collect(std::vector<Mui_widget*>& out) override {
			if (!visible) {
				return;
			}
			out.push_back(this);
			for (auto& h : hint_w) {
				h->collect(out);
			}
		}

		Mui_widget* find(const std::string& want) override {
			if (Mui_widget* w = Mui_widget::find(want)) {
				return w;
			}
			for (auto& h : hint_w) {
				if (Mui_widget* w = h->find(want)) {
					return w;
				}
			}
			return nullptr;
		}

		void attach(Mui_window* w) override {
			win = w;
			for (auto& h : hint_w) {
				h->attach(w);
			}
		}

		void measure(Mui_painter& p, int avail_w, int& w, int& h) override {
			w = avail_w;
			h = run(p, nullptr, avail_w);
		}

		void paint(Mui_painter& p) override {
			if (p.get_theme().panel_parchment) {
				p.fill_rect(rect, p.col(Mui_colour::panel_alt));
				p.bevel(rect, std::max(1, p.px(2)), p.col(Mui_colour::frame_light), p.col(Mui_colour::frame_dark));
			} else {
				p.rounded_fill(rect, p.px(p.get_theme().metrics.radius), p.col(Mui_colour::panel_alt));
			}
			run(p, &p, rect.w);
			for (auto& h : hint_w) {
				if (h->visible) {
					h->paint(p);
				}
			}
		}

		uint8 surface(const Mui_painter& p) const override {
			return p.col(Mui_colour::panel_alt);
		}

		// The id of the selected quest, for the test driver.
		std::string value_text() const override {
			const Row* r = owner.selected_row();
			return r ? r->def->id : std::string("<none>");
		}

	private:
		Mui_quest_window&           owner;
		std::unique_ptr<Hint_entry> hint_w[Quest_hints::tier_total];

		// Lay out (and paint when out is set); returns the height.
		int run(Mui_painter& p, Mui_painter* out, int width) {
			const Row*  r   = owner.selected_row();
			const int   pad = p.px(14);
			const int   x   = rect.x + pad;
			const int   w   = std::max(1, width - 2 * pad);
			int         y   = (out ? rect.y : 0) + pad;
			const uint8 bg  = p.col(Mui_colour::panel_alt);
			const uint8 ink = p.col(Mui_colour::text);
			const uint8 dim = p.col(Mui_colour::text_dim);
			const int   bd  = p.line_height(Mui_font_role::body);
			const int   hd  = p.line_height(Mui_font_role::heading);
			const int   gap = p.px(8);
			if (!r) {
				return 2 * pad + bd;
			}
			auto para = [&](const std::string& text, Mui_font_role role, uint8 colour, int px, int pw) {
				const int lh = p.line_height(role);
				for (const auto& line : p.font(role)->wrap(text, pw)) {
					if (out) {
						out->text_in_idx(line, TileRect(px, y, pw, lh), role, colour, bg, Mui_align::left);
					}
					y += lh;
				}
			};
			auto heading = [&](const std::string& text) {
				y += gap;
				if (out) {
					out->text_in_idx(text, TileRect(x, y, w, hd), Mui_font_role::heading, ink, bg, Mui_align::left);
					out->divider(x, y + hd, w);
				}
				y += hd + p.px(6);
			};
			// Portrait beside the title block.
			const int      ps = p.px(portrait_ref);
			const TileRect pr(x, y, ps, ps);
			if (out) {
				paint_portrait(*out, *r, pr, false);
			}
			const int tx = x + ps + p.px(14);
			const int tw = std::max(1, w - ps - p.px(14));
			const int y0 = y;
			para(r->def->title, Mui_font_role::title, ink, tx, tw);
			y += p.px(2);
			if (!r->giver.empty()) {
				para(std::string(Strings::GivenBy()) + " " + r->giver, Mui_font_role::small, dim, tx, tw);
			}
			y += p.px(4);
			if (out) {
				paint_state(*out, r->status, tx, y, Mui_font_role::body, p.col(state_colour(r->status)), bg, tw);
			}
			y += bd;
			if (r->day >= 0) {
				para(std::string(Strings::Changed()) + " " + day_text(r->day), Mui_font_role::small, dim, tx, tw);
			}
			y = std::max(y, y0 + ps) + gap;
			// The tale for this state.
			const std::string& tale = r->def->text_for(r->status);
			if (!tale.empty()) {
				heading(Strings::Tale());
				para(tale, Mui_font_role::body, ink, x, w);
			}
			if (r->status == Quest_status::started && r->cur_step >= 0) {
				heading(Strings::CurrentStep());
				para(r->def->steps[size_t(r->cur_step)].text, Mui_font_role::body, ink, x, w);
			}
			const std::string& fin = r->status == Quest_status::completed ? r->def->final_completed
									 : r->status == Quest_status::failed  ? r->def->final_failed
																		  : std::string();
			if (!fin.empty()) {
				y += gap;
				const std::string lead = r->status == Quest_status::completed ? Strings::Done() : Strings::FailedLine();
				para(lead + " " + fin, Mui_font_role::body, ink, x, w);
			}
			if (r->status == Quest_status::started && r->cur_step > 0) {
				heading(Strings::StepsSoFar());
				const int ic = std::max(p.px(10), bd * 7 / 10);
				for (int i = 0; i < r->cur_step; i++) {
					if (out) {
						out->icon(Mui_icon::check, TileRect(x, y + (bd - ic) / 2, ic, ic), p.col(Mui_colour::success));
					}
					para(r->def->steps[size_t(i)].text, Mui_font_role::body, ink, x + ic + p.px(8), w - ic - p.px(8));
					y += p.px(2);
				}
			}
			// Hints for the stage the quest is in: each hidden until the player reveals it, in order.
			for (auto& h : hint_w) {
				h->visible = false;
			}
			if (r->hint_rank >= 0) {
				heading(Strings::Hints());
				bool prev_open = true;
				for (int t = 0; t < Quest_hints::tier_total; t++) {
					if (r->hint[t].empty()) {
						continue;
					}
					Hint_entry& e = *hint_w[t];
					e.visible     = true;
					e.text        = r->hint[t];
					e.shown       = r->hint_shown[t];
					e.locked      = !e.shown && !prev_open;
					prev_open     = e.shown;
					int ew        = 0;
					int eh        = 0;
					e.measure(p, w, ew, eh);
					e.rect = TileRect(x, rect.y + y - (out ? rect.y : 0), w, eh);
					y += eh + p.px(6);
				}
			}
			y += pad;
			return y - (out ? rect.y : 0);
		}
	};
}    // namespace

/*
 *  Window.
 */

Mui_quest_window::Mui_quest_window() : Mui_window(Strings::Title(), "journal") {
	const Memory& m = memory();
	selected        = m.selected;
	if (Codex_log::active() || Codex_log::no_data()) {
		Mui_codex_section::Services svc;
		svc.post = [this](std::function<void()> fn) {
			post(std::move(fn));
		};
		svc.rebuild = [this](const std::string& focus) {
			rebuild(focus);
		};
		svc.relayout = [this] {
			relayout();
		};
		codex = std::make_unique<Mui_codex_section>(std::move(svc));
		codex->load();
		if (!Quest_log::get_instance().available() && Codex_log::active() && memory().section == 0) {
			memory().section = 1;    // No quests.txt: the codex is all there is to show.
		}
	}
	load_rows();
	apply_filters();
	if (shown_index(selected) < 0) {
		select_default();
	}
	Memory& mm = memory();
	if (!mm.tree_set) {
		// Main quest first and open; Side quests below, closed.
		mm.tree.set_open("main", true);
		mm.tree_set = true;
	}
	reveal_selected();
	if (section() != 0) {
		rebuild(section() <= 2 ? Mui_codex_section::tree_id() : "quests.section");
	} else {
		rebuild(shown.empty() ? "quests.search" : "quests.tree");
	}
}

int Mui_quest_window::section() const {
	// Without the codex there is only the quest list.
	return codex ? std::clamp(memory().section, 0, 3) : 0;
}

void Mui_quest_window::set_section(int s) {
	if (!codex) {
		return;
	}
	memory().section = std::clamp(s, 0, 3);
	codex->load();
	rebuild("quests.section");
}

int Mui_quest_window::codex_shown_count() const {
	return codex ? codex->shown_count() : -1;
}

std::string Mui_quest_window::codex_selected_id() const {
	return codex ? codex->selected_id() : std::string("<no codex>");
}

bool Mui_quest_window::codex_select(const std::string& id) {
	if (!codex || !codex->select(id)) {
		return false;
	}
	rebuild(Mui_codex_section::tree_id());
	return true;
}

std::string Mui_quest_window::codex_dump() const {
	return codex ? codex->selected_dump(section()) : std::string("<no codex>");
}

Mui_quest_window::~Mui_quest_window() = default;

bool Mui_quest_window::is_main(const std::string& id) const {
	for (const Row& r : all) {
		if (r.def->id == id) {
			return r.def->main;
		}
	}
	return false;
}

// Open the group of the selected quest so it shows.
void Mui_quest_window::reveal_selected() {
	if (!selected.empty()) {
		memory().tree.set_open(is_main(selected) ? "main" : "side", true);
	}
}

int Mui_quest_window::group_count(bool main) const {
	int n = 0;
	for (const Row* r : shown) {
		n += r->def->main == main ? 1 : 0;
	}
	return n;
}

void Mui_quest_window::preferred_size(float& w, float& h) const {
	// The reference size of the UI Standard.
	w = main_w_ref;
	h = main_h_ref;
}

std::string Mui_quest_window::default_help() const {
	return Strings::DefaultHelp();
}

/*
 *  Model.
 */

void Mui_quest_window::load_rows() {
	all.clear();
	Quest_log&   log   = Quest_log::get_instance();
	const bool   spoil = Quest_log::show_all();
	Game_window* gwin  = Game_window::get_instance();
	size_t       order = 0;
	for (const Quest_def& d : log.get_defs().quests()) {
		const Quest_status st = log.get_state().status(d.id);
		order++;
		if (st == Quest_status::unknown && !spoil) {
			continue;
		}
		Row r;
		r.def    = &d;
		r.status = st == Quest_status::unknown ? Quest_status::known : st;
		r.order  = order;
		if (const Quest_entry* e = log.get_state().find(d.id)) {
			r.day = e->day;
			r.seq = e->seq;
		}
		r.region = d.region.empty() ? std::string(Strings::Elsewhere()) : d.region;
		if (d.giver >= 0) {
			if (const Actor* npc = gwin->get_npc(d.giver)) {
				r.giver        = npc->get_npc_name();
				const int face = npc->get_face_shapenum();
				if (face >= 0) {
					ShapeID      sid(face, 0, SF_FACES_VGA);
					Shape_frame* fr = sid.get_shape();
					if (fr && fr->get_width() > 0 && fr->get_height() > 0) {
						r.face = face;
					}
				}
			}
		}
		if (r.status == Quest_status::started) {
			r.cur_step = d.current_step(log.world());
		}
		r.hint_rank = log.hints_for(d, r.hint);
		for (int t = 0; t < Quest_hints::tier_total; t++) {
			r.hint_shown[t] = r.hint_rank >= 0 && !r.hint[t].empty() && log.hint_revealed(d, r.hint_rank, t);
		}
		// What the Avatar can read for this state: the search looks at no more.
		std::string hay = d.title + " " + r.giver + " " + r.region + " " + d.text_for(r.status);
		if (r.status == Quest_status::started) {
			for (int i = 0; i <= r.cur_step; i++) {
				hay += " " + d.steps[size_t(i)].text;
			}
		} else if (r.status == Quest_status::completed) {
			hay += " " + d.final_completed;
		} else if (r.status == Quest_status::failed) {
			hay += " " + d.final_failed;
		}
		r.hay = lower(hay);
		all.push_back(std::move(r));
	}
	// Region choices, alphabetical with "Elsewhere" last.
	regions.clear();
	bool elsewhere = false;
	for (const Row& r : all) {
		if (r.region == Strings::Elsewhere()) {
			elsewhere = true;
		} else if (std::find(regions.begin(), regions.end(), r.region) == regions.end()) {
			regions.push_back(r.region);
		}
	}
	std::sort(regions.begin(), regions.end(), [](const std::string& a, const std::string& b) {
		return lower(a) < lower(b);
	});
	if (elsewhere) {
		regions.emplace_back(Strings::Elsewhere());
	}
}

void Mui_quest_window::apply_filters() {
	Memory& m = memory();
	if (!m.region.empty() && std::find(regions.begin(), regions.end(), m.region) == regions.end()) {
		m.region.clear();
	}
	const std::string needle = lower(search);
	for (int& c : counts) {
		c = 0;
	}
	shown.clear();
	for (Row& r : all) {
		if (!m.region.empty() && r.region != m.region) {
			continue;
		}
		if (!needle.empty() && r.hay.find(needle) == std::string::npos) {
			continue;
		}
		counts[0]++;
		counts[1 + state_slot(r.status)]++;
		if (m.state == 0 || m.state - 1 == state_slot(r.status)) {
			shown.push_back(&r);
		}
	}
	const Sort sort = Sort(std::clamp(m.sort, 0, 4));
	std::stable_sort(shown.begin(), shown.end(), [sort](const Row* a, const Row* b) {
		const std::string ta = lower(a->def->title);
		const std::string tb = lower(b->def->title);
		switch (sort) {
		case Sort::title:
			return ta != tb ? ta < tb : a->order < b->order;
		case Sort::npc: {
			const std::string ga = lower(a->giver);
			const std::string gb = lower(b->giver);
			if (ga.empty() != gb.empty()) {
				return gb.empty();    // Quests with a giver first.
			}
			return ga != gb ? ga < gb : ta != tb ? ta < tb : a->order < b->order;
		}
		case Sort::region: {
			const std::string ra = lower(a->region);
			const std::string rb = lower(b->region);
			return ra != rb ? ra < rb : ta != tb ? ta < tb : a->order < b->order;
		}
		case Sort::state: {
			// Started, Not started, Completed, Failed.
			static const int rank[] = {1, 0, 2, 3};
			const int        sa     = rank[state_slot(a->status)];
			const int        sb     = rank[state_slot(b->status)];
			return sa != sb ? sa < sb : ta != tb ? ta < tb : a->order < b->order;
		}
		case Sort::recent:
		default:
			return a->seq != b->seq ? a->seq > b->seq : a->order < b->order;
		}
	});
	// The Main quest group comes first; the sort orders each group.
	std::stable_partition(shown.begin(), shown.end(), [](const Row* r) {
		return r->def->main;
	});
}

int Mui_quest_window::shown_index(const std::string& id) const {
	for (size_t i = 0; i < shown.size(); i++) {
		if (shown[i]->def->id == id) {
			return int(i);
		}
	}
	return -1;
}

void Mui_quest_window::select_default() {
	selected          = shown.empty() ? std::string() : shown.front()->def->id;
	memory().selected = selected;
}

const Mui_quest_window::Row* Mui_quest_window::selected_row() const {
	const int i = shown_index(selected);
	return i >= 0 ? shown[size_t(i)] : nullptr;
}

void Mui_quest_window::choose(const std::string& id) {
	selected          = id;
	memory().selected = id;
	if (details_view) {
		details_view->set_scroll(0);
	}
	update_track_button();
	relayout();
	set_dirty();
}

// "Track on map" / "Stop tracking" for the selected quest. The button exists only while the world map is on.
void Mui_quest_window::update_track_button(Mui_button* b) {
	if (!b) {
		b = dynamic_cast<Mui_button*>(find("quests.track"));
	}
	if (!b) {
		return;
	}
	b->enabled = !selected.empty();
	b->text    = World_map::get().tracked() == selected && !selected.empty() ? Mui_window::message_or(0x11E8, "Stop tracking")
																			 : Mui_window::message_or(0x11E7, "Track on map");
}

void Mui_quest_window::toggle_track() {
	World_map& wm = World_map::get();
	if (!World_map::enabled() || selected.empty()) {
		return;
	}
	wm.set_tracked(wm.tracked() == selected ? std::string() : selected);
	update_track_button();
	relayout();
	set_dirty();
}

void Mui_quest_window::reset_filters() {
	Memory& m = memory();
	m.state   = 0;
	m.sort    = 0;
	m.region.clear();
	search.clear();
	apply_filters();
	if (shown_index(selected) < 0) {
		select_default();
	}
	reveal_selected();
	rebuild(shown.empty() ? "quests.search" : "quests.tree");
}

int Mui_quest_window::shown_count() const {
	return int(shown.size());
}

std::string Mui_quest_window::shown_id(int index) const {
	return index >= 0 && index < int(shown.size()) ? shown[size_t(index)]->def->id : std::string("<none>");
}

std::string Mui_quest_window::selected_id() const {
	return selected;
}

std::string Mui_quest_window::selected_hint(int tier) const {
	// <none> no such hint, <hidden> a hint waiting to be revealed, <locked> an earlier one is still hidden, else its text.
	const Row* r = selected_row();
	if (!r || tier < 0 || tier >= Quest_hints::tier_total || r->hint[tier].empty()) {
		return "<none>";
	}
	if (r->hint_shown[tier]) {
		return r->hint[tier];
	}
	const Mui_widget* w = const_cast<Mui_quest_window*>(this)->find(std::string("quests.hint") + char('1' + tier));
	return w ? w->value_text() : "<hidden>";
}

void Mui_quest_window::reveal_hint(int tier) {
	Row* r = const_cast<Row*>(selected_row());
	if (!r || r->hint_rank < 0 || r->hint[tier].empty() || r->hint_shown[tier]) {
		return;
	}
	Quest_log::get_instance().reveal_hint(*r->def, r->hint_rank, tier);
	r->hint_shown[tier] = true;
	relayout();
	if (details_view) {
		if (Mui_widget* e = find(std::string("quests.hint") + char('1' + tier))) {
			details_view->ensure_visible(e->rect);
		}
	}
	set_dirty();
}

bool Mui_quest_window::select_by_title(const std::string& title) {
	for (size_t i = 0; i < shown.size(); i++) {
		if (shown[i]->def->title == title) {
			selected          = shown[i]->def->id;
			memory().selected = selected;
			update_track_button();
			reveal_selected();
			if (auto* t = dynamic_cast<Mui_tree*>(find("quests.tree"))) {
				t->state = memory().tree;
				t->select(selected, false);
				t->invalidate();
			}
			if (details_view) {
				details_view->set_scroll(0);
			}
			relayout();
			set_dirty();
			return true;
		}
	}
	return false;
}

/*
 *  Widgets.
 */

void Mui_quest_window::build_title(Mui_box& bar) {
	auto* field        = bar.add<Mui_text_field>("quests.search", search, Strings::Search());
	field->search_icon = true;
	field->stretch     = true;
	field->help        = Strings::SearchHelp();
	field->on_change   = [this](const std::string& s) {
        post([this, s] {
            search = s;
            if (codex) {
                codex->set_search(s);
            }
            apply_filters();
            if (shown_index(selected) < 0) {
                select_default();
            }
            // A search opens the groups it found something in.
            if (!search.empty()) {
                for (const bool main : {true, false}) {
                    if (group_count(main) > 0) {
                        memory().tree.set_open(main ? "main" : "side", true);
                    }
                }
            }
            reveal_selected();
            rebuild("quests.search");
        });
	};
	field->on_submit = [this](const std::string&) {
		post([this] {
			set_focus(find("quests.tree"));
		});
	};
}

void Mui_quest_window::build(Mui_box& body) {
	details_view = nullptr;
	Memory& m    = memory();
	auto*   jb   = body.add<Journal_body>();
	jb->gap      = 10;
	// The section switch: Quests, Bestiary, Library and Journey (only while the codex is on).
	if (codex) {
		std::vector<std::string> names{
				message_or(0x12DF, "Quests"), message_or(0x12C0, "Bestiary"), message_or(0x12E8, "Library"),
				message_or(0x12C4, "Journey")};
		auto* seg = jb->add<Mui_segmented>("quests.section", names, section(), [this](int i) {
			post([this, i] {
				set_section(i);
			});
		});
		seg->keys = {"quests", "bestiary", "library", "journey"};
		seg->help = message_or(
				0x12E0,
				"Switch between your quests, the creatures you have met, the books you have read, and the record of your journey.");
		if (section() != 0) {
			codex->build(*jb, section());
			jb->single_pane = section() == 3;
			return;
		}
	}

	// Filters: state, region, sort.
	auto* filters   = jb->add<Mui_box>(Mui_box::Dir::vertical, "quests.filters");
	filters->gap    = 6;
	Mui_box* second = nullptr;
	auto     group  = [filters, &second](const std::string& label, bool top = false) {
        if (!top && !second) {
            second      = filters->add<Mui_box>(Mui_box::Dir::horizontal);
            second->gap = 12;
        }
        auto* g = (top ? filters : second)->add<Mui_box>(Mui_box::Dir::vertical);
        g->gap  = 2;
        g->add<Mui_label>(label, Mui_font_role::small, Mui_colour::text_dim);
        return g;
	};
	{
		auto*                    g = group(Strings::State(), true);
		std::vector<std::string> opts;
		opts.push_back(std::string(Strings::All()) + " (" + std::to_string(counts[0]) + ")");
		for (int i = 0; i < 4; i++) {
			opts.push_back(std::string(Strings::StateName(i)) + " (" + std::to_string(counts[1 + i]) + ")");
		}
		auto* seg = g->add<Mui_segmented>("quests.state", opts, std::clamp(m.state, 0, 4), [this](int i) {
			post([this, i] {
				memory().state = i;
				apply_filters();
				if (shown_index(selected) < 0) {
					select_default();
				}
				rebuild("quests.state");
			});
		});
		seg->keys = {"all", "notstarted", "started", "completed", "failed"};
		seg->help = Strings::StateHelp();
	}
	{
		auto*                    g = group(Strings::Region());
		std::vector<std::string> opts{Strings::AllRegions()};
		int                      idx = 0;
		for (size_t i = 0; i < regions.size(); i++) {
			opts.push_back(regions[i]);
			if (regions[i] == m.region) {
				idx = int(i) + 1;
			}
		}
		auto* dd = g->add<Wide_dropdown>(
				"quests.region", opts, idx,
				[this](int i) {
					post([this, i] {
						memory().region = i <= 0 ? std::string() : regions[size_t(i) - 1];
						apply_filters();
						if (shown_index(selected) < 0) {
							select_default();
						}
						rebuild("quests.region");
					});
				},
				170);
		dd->help = Strings::RegionHelp();
	}
	{
		auto*                    g = group(Strings::Sort());
		std::vector<std::string> opts;
		for (int i = 0; i < 5; i++) {
			opts.emplace_back(Strings::SortName(i));
		}
		auto* dd = g->add<Wide_dropdown>(
				"quests.sort", opts, std::clamp(m.sort, 0, 4),
				[this](int i) {
					post([this, i] {
						memory().sort = i;
						apply_filters();
						rebuild("quests.sort");
					});
				},
				180);
		dd->help = Strings::SortHelp();
	}

	// Count line.
	auto* count = jb->add<Mui_label>(format_shown(int(shown.size()), int(all.size())), Mui_font_role::small, Mui_colour::text_dim);
	count->id   = "quests.count";

	// List, or a note when there is nothing to list.
	if (shown.empty()) {
		jb->add<Empty_note>(
				all.empty()
						? (Quest_log::get_instance().available() ? std::string(Strings::Nothing())
																 : message_or(0x13C0, "This game or mod has no quest data yet."))
						: std::string(Strings::NoMatch()));
	} else {
		// Main quest and Side quests on the shared +/- tree; the quests are its leaves.
		std::vector<Mui_tree_node> groups(2);
		groups[0].id    = "main";
		groups[0].label = Strings::MainQuest();
		groups[1].id    = "side";
		groups[1].label = Strings::SideQuests();
		for (const Row* r : shown) {
			Mui_tree_node leaf;
			leaf.id    = r->def->id;
			leaf.label = r->def->title;
			groups[r->def->main ? 0 : 1].children.push_back(leaf);
		}
		for (auto& g : groups) {
			g.count   = int(g.children.size());
			g.enabled = !g.children.empty();
		}
		auto* tree  = new Mui_tree("quests.tree", std::move(groups));
		tree->state = memory().tree;
		tree->state.set_selected(selected);
		tree->help      = Strings::ListHelp();
		tree->on_select = [this](const std::string& id) {
			if (id == "main" || id == "side") {
				return;
			}
			post([this, id] {
				choose(id);
			});
		};
		tree->on_toggle = [this, tree] {
			memory().tree = tree->state;
			// The tree changed height: lay the scroll view out again, or the rows that
			// appeared are outside the tree's old rectangle and take no mouse click.
			relayout();
		};
		// A quest row: its title, and its state at the right in the state's colour.
		tree->paint_label = [this](Mui_painter& p, const Mui_tree_node& n, const TileRect& rr, uint8 fill, bool is_sel) {
			ignore_unused_variable_warning(is_sel);
			const int i = shown_index(n.id);
			if (i < 0) {
				return false;
			}
			const Row& r  = *shown[size_t(i)];
			const int  rc = std::min(p.px(118), rr.w * 2 / 5);
			const int  sm = p.line_height(Mui_font_role::small);
			p.text_in_idx(
					r.def->title, TileRect(rr.x, rr.y, std::max(1, rr.w - rc - p.px(6)), rr.h), Mui_font_role::body,
					p.col(Mui_colour::text), fill, Mui_align::left);
			paint_state(
					p, r.status, rr.x + rr.w - rc, rr.y + (rr.h - sm) / 2, Mui_font_role::small, p.col(state_colour(r.status)),
					fill, rc);
			return true;
		};
		jb->add_widget(std::make_unique<Mui_scroll_view>(std::unique_ptr<Mui_widget>(tree), "quests.tree.scroll"));
	}
	// Details of the selected quest.
	auto* det    = new Quest_details(*this);
	auto  scroll = std::make_unique<Mui_scroll_view>(std::unique_ptr<Mui_widget>(det), "quests.details.scroll");
	details_view = static_cast<Mui_scroll_view*>(jb->add_widget(std::move(scroll)));
}

void Mui_quest_window::build_footer(Mui_box& footer) {
	// Link-style button at the left, then the standard Close (mui.btn.close).
	auto* reset = new Mui_button("quests.reset", Strings::Reset(), Mui_button::Style::flat, [this] {
		post([this] {
			reset_filters();
		});
	});
	reset->help = Strings::ResetHelp();
	footer.insert_widget(0, std::unique_ptr<Mui_widget>(reset));
	if (World_map::enabled()) {
		// Follow the quest on the world map (only while the map is on).
		auto* track = new Mui_button("quests.track", std::string(), Mui_button::Style::secondary, [this] {
			post([this] {
				toggle_track();
			});
		});
		track->help = Mui_window::message_or(0x11E7, "Track on map");
		footer.insert_widget(1, std::unique_ptr<Mui_widget>(track));
		update_track_button(track);
	}
	add_standard_buttons(footer, Footer_kind::action);
}

bool Mui_quest_window::key_down(SDL_Keycode chr, SDL_Keycode unicode) {
	Mui_widget* f      = get_focus();
	const bool  typing = f && f->wants_text();
	if (!has_overlay() && chr == SDLK_F && (SDL_GetModState() & SDL_KMOD_CTRL)) {
		post([this] {
			set_focus(find("quests.search"));
		});
		set_dirty();
		return true;
	}
	if (!has_overlay() && !typing && chr != SDLK_UNKNOWN) {
		switch (chr) {
		case SDLK_J:
			post([this] {
				finish();
			});
			set_dirty();
			return true;
		case SDLK_T:
			if (World_map::enabled() && !(SDL_GetModState() & (SDL_KMOD_CTRL | SDL_KMOD_ALT))) {
				post([this] {
					toggle_track();
				});
				set_dirty();
				return true;
			}
			break;
		case SDLK_SLASH:
			post([this] {
				set_focus(find("quests.search"));
			});
			set_dirty();
			return true;
		case SDLK_UP:
		case SDLK_DOWN:
		case SDLK_HOME:
		case SDLK_END:
		case SDLK_PAGEUP:
		case SDLK_PAGEDOWN: {
			// Choose a quest from wherever the focus is, unless it is a
			// control that uses these keys itself.
			Mui_widget* list = find("quests.tree");
			if (!list) {
				list = find(Mui_codex_section::tree_id());
			}
			if (list && f != list && !dynamic_cast<Mui_dropdown*>(f) && !dynamic_cast<Mui_segmented*>(f)) {
				list->on_key(chr, int(unicode));
				set_dirty();
				return true;
			}
			break;
		}
		default:
			break;
		}
	}
	return Mui_window::key_down(chr, unicode);
}
