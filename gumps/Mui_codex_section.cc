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
#include "Mui_codex_section.h"

#include "Mui_font.h"
#include "Mui_painter.h"
#include "Mui_window.h"
#include "codexlog.h"
#include "gamewin.h"
#include "items.h"
#include "monstinf.h"
#include "shapeid.h"
#include "vgafile.h"

#include <algorithm>
#include <cctype>

namespace {
	std::string msg(int id, const char* english) {
		return Mui_window::message_or(id, english);
	}

	std::string replace_arg(std::string s, const char* key, const std::string& value) {
		const auto at = s.find(key);
		if (at != std::string::npos) {
			s.replace(at, 2, value);
		}
		return s;
	}

	std::string lower(std::string s) {
		for (auto& c : s) {
			c = char(std::tolower(static_cast<unsigned char>(c)));
		}
		return s;
	}

	// 0 monsters, 1 books, 2 lore.
	int group_of(Codex_kind k) {
		return k == Codex_kind::monster ? 0 : k == Codex_kind::book ? 1 : 2;
	}

	const char* group_id(int g) {
		static const char* ids[] = {"monsters", "books", "lore"};
		return ids[g];
	}

	std::string group_label(int g) {
		switch (g) {
		case 0:
			return msg(0x12C1, "Monsters");
		case 1:
			return msg(0x12C2, "Books and scrolls");
		default:
			return msg(0x12C3, "Lore");
		}
	}

	// Damage type bits of a monster's vulnerable and immune bytes, as words.
	std::string damage_words(unsigned bits) {
		static const struct {
			int         id;
			const char* english;
		} names[] = {
				{0x12CC,              "weapons"},
                {0x12CD,                 "fire"},
                {0x12CE,                "magic"},
                {0x12CF, "poison and lightning"},
				{0x12D0,             "ethereal"},
                {0x12D1,                "sound"}
        };

		std::string out;
		for (int i = 0; i < 6; i++) {
			if (bits & (1u << i)) {
				out += out.empty() ? "" : ", ";
				out += msg(names[i].id, names[i].english);
			}
		}
		return out;
	}

	// The stat line of a monster shape: its numbers and what hurts or spares it. Empty if the game has no data.
	std::string stat_line(int shape) {
		const Shape_info&   inf = ShapeID::get_info(shape);
		const Monster_info* mi  = inf.get_monster_info();
		if (!mi) {
			return {};
		}
		std::string s          = msg(0x12C9, "Strength %1, dexterity %2, intelligence %3, combat %4, armour %5");
		s                      = replace_arg(s, "%1", std::to_string(mi->get_strength()));
		s                      = replace_arg(s, "%2", std::to_string(mi->get_dexterity()));
		s                      = replace_arg(s, "%3", std::to_string(mi->get_intelligence()));
		s                      = replace_arg(s, "%4", std::to_string(mi->get_combat()));
		s                      = replace_arg(s, "%5", std::to_string(mi->get_armor()));
		const std::string weak = damage_words(mi->get_vulnerable());
		const std::string safe = damage_words(mi->get_immune());
		if (!weak.empty()) {
			s += "\n" + replace_arg(msg(0x12CA, "Hurt by: %1"), "%1", weak);
		}
		if (!safe.empty()) {
			s += "\n" + replace_arg(msg(0x12CB, "Resists: %1"), "%1", safe);
		}
		return s;
	}
}    // namespace

// One entry as shown.
class Codex_entry_row {
public:
	const Codex_entry*       def = nullptr;
	std::string              name;
	std::vector<std::string> texts;    // The text of every true tier.
	std::string              stats;    // The stat line (empty = none or not yet).
	int                      killed = 0;
	bool                     met    = false;
	int                      opened = 0;
	std::string              hay;    // Lower case text the search looks at.
};

Mui_codex_section::Mui_codex_section(Services s) : svc(std::move(s)) {}

Mui_codex_section::~Mui_codex_section() = default;

void Mui_codex_section::load() {
	rows.clear();
	auto& log = Codex_log::get_instance();
	if (Codex_log::active()) {
		for (const Codex_entry& e : log.get_defs().entries()) {
			std::vector<const std::string*> texts;
			bool                            stat_ok = false;
			if (!e.resolve(log.world(), &texts, &stat_ok)) {
				continue;    // Not met or opened yet: absent, not a "???" slot.
			}
			Codex_entry_row r;
			r.def  = &e;
			r.name = e.title;
			if (r.name.empty() && e.shape >= 0) {
				const char* n = get_item_name(unsigned(e.shape));
				r.name        = n ? n : "";
			}
			if (r.name.empty()) {
				r.name = e.id;
			}
			for (const std::string* t : texts) {
				r.texts.push_back(*t);
			}
			if (e.kind == Codex_kind::monster) {
				r.killed = log.counters().killed(e.shape);
				r.met    = log.counters().met(e.shape);
				if (stat_ok && Codex_log::show_stats()) {
					r.stats = stat_line(e.shape);
				}
			} else if (e.kind == Codex_kind::book) {
				r.opened = log.counters().opened(e.shape, e.frame, e.quality);
			}
			r.hay = lower(r.name);
			for (const auto& t : r.texts) {
				r.hay += " " + lower(t);
			}
			rows.push_back(std::move(r));
		}
	}
	apply_filter();
}

void Mui_codex_section::set_view(int section) {
	if (section != view && (section == 1 || section == 2)) {
		view = section;
		apply_filter();
	}
}

void Mui_codex_section::set_search(const std::string& s) {
	search = s;
	apply_filter();
}

void Mui_codex_section::apply_filter() {
	shown.clear();
	const std::string needle = lower(search);
	for (size_t i = 0; i < rows.size(); i++) {
		const bool in_view = (group_of(rows[i].def->kind) == 0) == (view == 1);
		if (in_view && (needle.empty() || rows[i].hay.find(needle) != std::string::npos)) {
			shown.push_back(int(i));
		}
	}
	std::stable_sort(shown.begin(), shown.end(), [this](int a, int b) {
		const int ga = group_of(rows[size_t(a)].def->kind);
		const int gb = group_of(rows[size_t(b)].def->kind);
		if (ga != gb) {
			return ga < gb;
		}
		return lower(rows[size_t(a)].name) < lower(rows[size_t(b)].name);
	});
	if (!row_for(selected) || std::find_if(shown.begin(), shown.end(), [this](int i) {
								  return rows[size_t(i)].def->id == selected;
							  }) == shown.end()) {
		selected = shown.empty() ? std::string() : rows[size_t(shown.front())].def->id;
	}
}

const Codex_entry_row* Mui_codex_section::row_for(const std::string& id) const {
	for (const auto& r : rows) {
		if (r.def->id == id) {
			return &r;
		}
	}
	return nullptr;
}

int Mui_codex_section::shown_count() const {
	return int(shown.size());
}

int Mui_codex_section::total_count() const {
	return int(rows.size());
}

std::string Mui_codex_section::selected_id() const {
	return selected;
}

bool Mui_codex_section::select(const std::string& id) {
	if (!row_for(id)) {
		return false;
	}
	selected = id;
	return true;
}

std::vector<std::string> Mui_codex_section::shown_ids() const {
	std::vector<std::string> out;
	for (const int i : shown) {
		out.push_back(rows[size_t(i)].def->id);
	}
	return out;
}

std::string Mui_codex_section::selected_dump(int section) const {
	if (section == 3) {
		const auto j = Codex_log::get_instance().journey();
		return "days=" + std::to_string(j.days) + " kills=" + std::to_string(j.kills) + " gold=" + std::to_string(j.gold)
			   + " places=" + std::to_string(j.places);
	}
	const Codex_entry_row* r = selected_row();
	if (!r) {
		return "<none>";
	}
	std::string out = r->name;
	for (const auto& t : r->texts) {
		out += "|" + t;
	}
	if (!r->stats.empty()) {
		out += "|" + r->stats;
	}
	return out;
}

/*
 *  Widgets.
 */
namespace {
	constexpr float portrait_ref = 88;

	// The picture of an entry: its shape, or nothing for lore.
	void paint_picture(Mui_painter& p, const Codex_entry& e, const TileRect& box) {
		if (e.shape < 0) {
			return;
		}
		int          frame = e.kind == Codex_kind::book ? std::max(0, e.frame) : 16;    // Monsters: standing, facing south.
		ShapeID      sid(e.shape, frame, SF_SHAPES_VGA);
		Shape_frame* fr = sid.get_shape();
		if (!fr || fr->get_width() <= 0 || fr->get_height() <= 0) {
			ShapeID sid0(e.shape, 0, SF_SHAPES_VGA);
			fr = sid0.get_shape();
		}
		if (!fr || fr->get_width() <= 0 || fr->get_height() <= 0) {
			return;
		}
		p.frame_rect(box, 1, p.col(Mui_colour::frame_dark));
		const int s = std::min(box.w / fr->get_width(), box.h / fr->get_height());
		if (s < 1) {
			p.blit_shape(fr, box, true);
		} else {
			const int w = fr->get_width() * s;
			const int h = fr->get_height() * s;
			p.blit_shape(fr, TileRect(box.x + (box.w - w) / 2, box.y + (box.h - h) / 2, w, h), false);
		}
	}

	// Shared by the details and the journey page: lay out lines and paint them when 'out' is given.
	class Page_widget : public Mui_widget {
	public:
		using Mui_widget::Mui_widget;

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
		}

		uint8 surface(const Mui_painter& p) const override {
			return p.col(Mui_colour::panel_alt);
		}

	protected:
		virtual int run(Mui_painter& p, Mui_painter* out, int width) = 0;

		// A wrapped paragraph; returns the new y.
		static int para(
				Mui_painter& p, Mui_painter* out, const std::string& text, Mui_font_role role, uint8 colour, int x, int y, int w) {
			const int   lh   = p.line_height(role);
			const uint8 bg   = p.col(Mui_colour::panel_alt);
			size_t      from = 0;
			while (from <= text.size()) {
				// A newline in the text starts a new paragraph.
				const size_t      nl   = text.find('\n', from);
				const std::string part = text.substr(from, nl == std::string::npos ? std::string::npos : nl - from);
				for (const auto& line : p.font(role)->wrap(part, w)) {
					if (out) {
						out->text_in_idx(line, TileRect(x, y, w, lh), role, colour, bg, Mui_align::left);
					}
					y += lh;
				}
				if (nl == std::string::npos) {
					break;
				}
				from = nl + 1;
			}
			return y;
		}
	};
}    // namespace

class Codex_details : public Page_widget {
public:
	explicit Codex_details(const Mui_codex_section& s) : Page_widget("codex.details"), owner(s) {}

	std::string value_text() const override {
		return owner.selected_id().empty() ? std::string("<none>") : owner.selected_id();
	}

private:
	const Mui_codex_section& owner;

	int run(Mui_painter& p, Mui_painter* out, int width) override {
		const Codex_entry_row* r   = owner.selected_row();
		const int              pad = p.px(14);
		const int              x   = rect.x + pad;
		const int              w   = std::max(1, width - 2 * pad);
		int                    y   = (out ? rect.y : 0) + pad;
		const uint8            ink = p.col(Mui_colour::text);
		const uint8            dim = p.col(Mui_colour::text_dim);
		const int              gap = p.px(8);
		if (!r) {
			return 2 * pad + p.line_height(Mui_font_role::body);
		}
		const int ps = r->def->shape >= 0 ? p.px(portrait_ref) : 0;
		const int tx = x + (ps ? ps + p.px(14) : 0);
		const int tw = std::max(1, w - (ps ? ps + p.px(14) : 0));
		const int y0 = y;
		if (out && ps) {
			paint_picture(*out, *r->def, TileRect(x, y, ps, ps));
		}
		y = para(p, out, r->name, Mui_font_role::title, ink, tx, y, tw);
		y += p.px(2);
		y = para(p, out, group_label(group_of(r->def->kind)), Mui_font_role::small, dim, tx, y, tw);
		y += p.px(4);
		if (r->def->kind == Codex_kind::monster) {
			std::string counts = msg(0x12C6, "Met");
			if (r->killed > 0) {
				counts += "   " + replace_arg(msg(0x12C7, "Killed %1"), "%1", std::to_string(r->killed));
			}
			y = para(p, out, counts, Mui_font_role::body, dim, tx, y, tw);
		} else if (r->def->kind == Codex_kind::book && r->opened > 0) {
			y = para(p, out, msg(0x12C8, "Opened"), Mui_font_role::body, dim, tx, y, tw);
		}
		y = std::max(y, y0 + ps) + gap;
		for (const auto& t : r->texts) {
			y = para(p, out, t, Mui_font_role::body, ink, x, y, w);
			y += gap;
		}
		if (!r->stats.empty()) {
			if (out) {
				out->divider(x, y, w);
			}
			y += gap;
			y = para(p, out, r->stats, Mui_font_role::small, dim, x, y, w);
		}
		y += pad;
		return y - (out ? rect.y : 0);
	}
};

class Codex_journey_page : public Page_widget {
public:
	Codex_journey_page() : Page_widget("codex.journey") {}

	std::string value_text() const override {
		return "journey";
	}

private:
	int run(Mui_painter& p, Mui_painter* out, int width) override {
		const int   pad = p.px(14);
		const int   x   = rect.x + pad;
		const int   w   = std::max(1, width - 2 * pad);
		int         y   = (out ? rect.y : 0) + pad;
		const uint8 ink = p.col(Mui_colour::text);
		const uint8 dim = p.col(Mui_colour::text_dim);
		const uint8 bg  = p.col(Mui_colour::panel_alt);
		const auto  j   = Codex_log::get_instance().journey();
		y               = para(p, out, msg(0x12C4, "Journey"), Mui_font_role::title, ink, x, y, w);
		y += p.px(10);

		struct Line {
			std::string label;
			std::string value;
		};

		const Line lines[] = {
				{msg(0x12D2, "Days travelled"), std::to_string(j.days)},
				{msg(0x12D3, "Foes slain by the party"), std::to_string(j.kills)},
				{msg(0x12D4, "Gold spent"), std::to_string(j.gold)},
				{msg(0x12D5, "Places found"), j.places >= 0 ? std::to_string(j.places) : msg(0x12D7, "not tracked")}
        };
		const int lh = p.line_height(Mui_font_role::heading);
		for (const Line& l : lines) {
			if (out) {
				out->text_in_idx(l.label, TileRect(x, y, w, lh), Mui_font_role::body, dim, bg, Mui_align::left);
				out->text_in_idx(l.value, TileRect(x, y, w, lh), Mui_font_role::heading, ink, bg, Mui_align::right);
				out->divider(x, y + lh + p.px(2), w);
			}
			y += lh + p.px(10);
		}
		y += pad;
		return y - (out ? rect.y : 0);
	}
};

void Mui_codex_section::build(Mui_box& body, int section) {
	if (section == 3) {
		auto scroll = std::make_unique<Mui_scroll_view>(std::make_unique<Codex_journey_page>(), "codex.journey.scroll");
		body.add_widget(std::move(scroll));
		return;
	}
	set_view(section);
	// Count line.
	const std::string count_text = replace_arg(
			replace_arg(msg(0x12E4, "%1 of %2 entries shown"), "%1", std::to_string(shown.size())), "%2",
			std::to_string(rows.size()));
	if (!Codex_log::no_data()) {
		body.add<Mui_label>(count_text, Mui_font_role::small, Mui_colour::text_dim)->id = "codex.count";
	}
	if (shown.empty()) {
		auto* note = body.add<Mui_label>(
				Codex_log::no_data() && view == 1   ? msg(0x13E1, "No Bestiary data for this game yet.")
				: Codex_log::no_data() && view == 2 ? msg(0x13E2, "No Library data for this game yet.")
				: shown.empty() && !search.empty()  ? msg(0xE3F, "Nothing matches.")
				: view == 1                         ? msg(0x12C5, "Nothing is recorded yet. Meet creatures to fill the Bestiary.")
							: msg(0x12E7, "Nothing is recorded yet. Open books and scrolls to fill the Library."),
				Mui_font_role::body, Mui_colour::text_dim, true);
		note->id = "codex.empty";
	} else {
		std::vector<Mui_tree_node> groups(3);
		for (int g = 0; g < 3; g++) {
			groups[size_t(g)].id    = group_id(g);
			groups[size_t(g)].label = group_label(g);
		}
		for (const int i : shown) {
			const Codex_entry_row& r = rows[size_t(i)];
			Mui_tree_node          leaf;
			leaf.id    = r.def->id;
			leaf.label = r.name;
			groups[size_t(group_of(r.def->kind))].children.push_back(leaf);
		}
		std::vector<Mui_tree_node> used;
		int                        totals[3] = {0, 0, 0};
		for (const Codex_entry& e : Codex_log::get_instance().get_defs().entries()) {
			totals[group_of(e.kind)]++;
		}
		for (size_t gi = 0; gi < groups.size(); gi++) {
			auto& g = groups[gi];
			if (g.children.empty()) {
				continue;
			}
			g.count = int(g.children.size());
			if (Codex_log::show_total()) {
				g.label += " (" + std::to_string(g.count) + "/" + std::to_string(totals[gi]) + ")";
			}
			used.push_back(std::move(g));
		}
		auto* tree = new Mui_tree(tree_id(), std::move(used));
		// Groups start open: a codex has only a few.
		static Mui_tree_state memory;
		static bool           opened = false;
		if (!opened) {
			for (int g = 0; g < 3; g++) {
				memory.set_open(group_id(g), true);
			}
			opened = true;
		}
		tree->state = memory;
		tree->state.set_selected(selected);
		tree->help      = msg(0x12E5, "Choose an entry to read it. Only what you have met or opened is listed.");
		tree->on_select = [this](const std::string& id) {
			if (id == "monsters" || id == "books" || id == "lore") {
				return;
			}
			svc.post([this, id] {
				selected = id;
				svc.rebuild(tree_id());
			});
		};
		tree->on_toggle = [this, tree] {
			memory = tree->state;
			svc.relayout();
		};
		body.add_widget(std::make_unique<Mui_scroll_view>(std::unique_ptr<Mui_widget>(tree), "codex.tree.scroll"));
	}
	body.add_widget(std::make_unique<Mui_scroll_view>(std::make_unique<Codex_details>(*this), "codex.details.scroll"));
}
