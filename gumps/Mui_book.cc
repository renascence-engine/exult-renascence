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
#include "Mui_book.h"

#include "Book_gump.h"
#include "Configuration.h"
#include "Gump_manager.h"
#include "Mui_painter.h"
#include "Mui_selftest.h"
#include "Pad_logic.h"
#include "Scroll_gump.h"
#include "Sign_gump.h"
#include "Text_gump.h"
#include "exult.h"
#include "font_map.h"
#include "gamewin.h"
#include "mouse.h"
#include "ucinternal.h"

#include <SDL3/SDL_keyboard.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <sstream>

namespace {
	// Reference size of the reading text at the normal setting (the conversation text size).
	constexpr float base_text_px = 20;

	struct Book_test_state {
		int                                      sessions    = 0;
		bool                                     last_themed = false;
		int                                      last_pages  = 0;
		int                                      last_plain  = 0;
		std::string                              last_title;
		std::string                              last_plain_text;
		bool                                     log_callbacks = false;
		std::vector<std::pair<int, std::string>> callbacks;
	};

	Book_test_state& tstate() {
		static Book_test_state s;
		return s;
	}

	std::string fill(std::string text, int a, int b = -1, int c = -1) {
		auto sub = [&text](const char* tag, int v) {
			const auto at = text.find(tag);
			if (v >= 0 && at != std::string::npos) {
				text.replace(at, 2, std::to_string(v));
			}
		};
		sub("%1", a);
		sub("%2", b);
		sub("%3", c);
		return text;
	}
}    // namespace

/*
 *  The widget that draws the text: the page or the spread of a book, or
 *  the whole of a scroll (which the window's scroll view moves).
 */
class Mui_book_page : public Mui_widget {
public:
	Mui_book_page(Mui_book_window* owner_) : Mui_widget("book.page"), owner(owner_) {}

	void measure(Mui_painter& p, int avail_w, int& w, int& h) override {
		const TileRect& b = owner->get_body_rect();
		// The body box keeps 4 reference pixels round its child; a pixel or two spare keeps a scroll bar away.
		const int view_h = std::max(1, b.h - 2 * p.px(4) - 2);
		w                = avail_w;
		owner->flow_for(p, avail_w, view_h, h);
	}

	void paint(Mui_painter& p) override {
		const Mui_text_font* f = owner->font;
		if (!f || owner->lines.empty()) {
			return;
		}
		p.push_clip(rect);
		const uint8 fg      = p.col(Mui_colour::text);
		const uint8 bg      = surface(p);
		const auto& L       = owner->lines;
		const auto& S       = owner->starts;
		const int   columns = owner->two ? 2 : 1;
		for (int c = 0; c < columns; c++) {
			const size_t pg = size_t(owner->page + c);
			if (pg >= S.size()) {
				break;
			}
			const size_t from = S[pg];
			size_t       to   = pg + 1 < S.size() ? S[pg + 1] : L.size();
			if (!owner->scroll) {
				to = std::min(to, from + size_t(owner->per_page));
			}
			const int x = rect.x + c * (owner->col_w + owner->gutter) + owner->margin;
			int       y = rect.y + owner->margin;
			for (size_t i = from; i < to; i++, y += owner->line_h) {
				if (!L[i].text.empty()) {
					f->draw_utf8(p.get_buf(), L[i].text, x, y, fg, bg);
				}
			}
		}
		if (owner->two) {
			const int gx = rect.x + owner->col_w + owner->gutter / 2;
			p.vline(gx, rect.y + owner->margin, std::max(0, rect.h - 2 * owner->margin), p.col(Mui_colour::frame_light));
		}
		p.pop_clip();
	}

	bool on_mouse_down(int x, int y, int button) override {
		ignore_unused(x, y);
		return !owner->scroll && button == int(Gump::MouseButton::Left);
	}

	bool on_mouse_up(int x, int y, int button, bool inside) override {
		ignore_unused(x, y);
		if (inside && !owner->scroll && button == int(Gump::MouseButton::Left)) {
			owner->post([o = owner] {
				o->turn(1, true);
			});
		}
		return true;
	}

	bool on_wheel(int x, int y, int dy) override {
		ignore_unused(x, y);
		if (owner->scroll) {
			return false;    // The scroll view takes it.
		}
		owner->turn(dy > 0 ? -1 : 1, false);
		return true;
	}

private:
	Mui_book_window* owner;
};

std::string Mui_book_window::title_for(const Text_gump* g) {
	if (!g->get_title().empty()) {
		return g->get_title();
	}
	return g->is_scroll() ? message_or(0xF55, "Scroll") : message_or(0xF54, "Book");
}

Mui_book_window::Mui_book_window(Text_gump* source_) : Mui_window(title_for(source_), "books"), source(source_) {
	scroll         = source->is_scroll();
	const int from = std::clamp(source->get_themed_from(), 0, source->get_text_len());
	plain          = Book_layout::to_plain(source->get_text() + from, size_t(source->get_text_len() - from), Font_map::to_unicode);
	apply_settings();
	if (Mui_selftest::active() && tstate().log_callbacks) {
		shown_cb = [](int pg, const std::string& text) {
			tstate().callbacks.emplace_back(pg, text);
		};
	}
}

// The reader's settings: text size (the conversation text size unless books/text_size says otherwise), face and pages.
void Mui_book_window::apply_settings() {
	std::string size;
	config->value("config/gameplay/dialogue_text_size", size, "normal");
	config->value("config/gameplay/books/text_size", size, size);
	size_factor = Book_layout::text_factor(size);
	std::string f;
	config->value("config/gameplay/books/face", f, "serif");
	face = f == "sans" ? Mui_face::sans : Mui_face::serif;
	std::string pages;
	config->value("config/gameplay/books/pages", pages, "auto");
	pages_mode = pages == "one" ? 1 : pages == "two" ? 2 : 0;
	key_w      = -1;    // Lay the text out again.
	relayout();
}

std::string Mui_book_window::page_text(int index) const {
	return Book_layout::page_text(lines, starts, index);
}

std::string Mui_book_window::shown_text() const {
	std::string out = page_text(page);
	if (two && page + 1 < page_count()) {
		out += "\n" + page_text(page + 1);
	}
	return out;
}

void Mui_book_window::notify_shown() {
	if (page == notified && two == notified_two) {
		return;
	}
	notified     = page;
	notified_two = two;
	if (shown_cb) {
		shown_cb(page, shown_text());
	}
}

void Mui_book_window::flow_for(Mui_painter& p, int avail_w, int view_h, int& out_h) {
	const int px = std::max(8, int(std::lround(base_text_px * get_scale() * size_factor * Mui_theme::text_mul())));
	font         = Mui_fonts::get().pick(face, px);
	out_h        = view_h;
	if (!font) {
		return;
	}
	line_h = font->height() + std::max(1, font->height() / 5);
	margin = p.px(12);
	gutter = p.px(28);
	two    = !scroll && Book_layout::use_two_pages(pages_mode, avail_w, font->get_px());
	col_w  = two ? (avail_w - gutter) / 2 : avail_w;
	if (avail_w != key_w || view_h != key_h || font != key_font || two != key_two) {
		key_w            = avail_w;
		key_h            = view_h;
		key_font         = font;
		key_two          = two;
		const int text_w = std::max(font->get_px(), col_w - 2 * margin);

		lines = Book_layout::flow(plain, text_w, [this](const std::string& s, int w) {
			return font->wrap_utf8(s, w);
		});
		if (scroll) {
			starts   = {0};
			per_page = std::max(1, int(lines.size()));
		} else {
			per_page = std::max(1, (view_h - 2 * margin) / line_h);
			starts   = Book_layout::page_starts(lines, per_page);
		}
		// Keep the reading position: the page that holds the first line that was showing.
		page = Book_layout::page_of(starts, lines, anchor);
		if (two) {
			page &= ~1;
		}
	}
	if (scroll) {
		out_h = std::max(view_h, int(lines.size()) * line_h + 2 * margin);
	}
	notify_shown();
	update_nav();
}

void Mui_book_window::update_nav() {
	const bool turning = !scroll;
	const int  step    = two ? 2 : 1;
	if (auto* prev = find("book.prev")) {
		prev->enabled = turning && page > 0;
	}
	if (auto* next = find("book.next")) {
		next->enabled = turning && page + step < page_count();
	}
	if (auto* l = dynamic_cast<Mui_label*>(find("book.pages"))) {
		const int total = page_count();
		l->text         = two && page + 1 < total ? fill(message_or(0xF53, "Pages %1-%2 of %3"), page + 1, page + 2, total)
												  : fill(message_or(0xF52, "Page %1 of %2"), page + 1, total);
	}
}

bool Mui_book_window::go_to(int index) {
	if (scroll || lines.empty()) {
		return false;
	}
	int target = std::clamp(index, 0, page_count() - 1);
	if (two) {
		target &= ~1;
	}
	if (target == page) {
		return false;
	}
	const int dir = target > page ? 1 : -1;
	page          = target;
	anchor        = lines[starts[size_t(page)]].offset;
	source->play_page_turn(dir);
	notify_shown();
	update_nav();
	set_dirty();
	return true;
}

bool Mui_book_window::turn(int dir, bool close_at_end) {
	if (scroll) {
		return false;
	}
	const int step = two ? 2 : 1;
	if (dir > 0 && page + step >= page_count()) {
		if (close_at_end) {
			post([this] {
				finish();
			});
		}
		return false;
	}
	return go_to(page + dir * step);
}

void Mui_book_window::build(Mui_box& body) {
	key_w = -1;    // The widgets are new: lay the text out again.
	body.add<Mui_book_page>(this);
}

void Mui_book_window::build_footer(Mui_box& footer) {
	if (scroll) {
		return;
	}
	const auto turn_by = [this](int dir) {
		return [this, dir] {
			post([this, dir] {
				turn(dir);
			});
		};
	};

	auto* prev  = footer.add<Mui_button>("book.prev", message_or(0xF50, "Previous"), Mui_button::Style::secondary, turn_by(-1));
	prev->help  = message_or(0xF57, "Turn back one page.");
	auto* label = footer.add<Mui_label>(std::string(), Mui_font_role::small, Mui_colour::text_dim);
	label->id   = "book.pages";
	auto* next  = footer.add<Mui_button>("book.next", message_or(0xF51, "Next"), Mui_button::Style::secondary, turn_by(1));
	next->help  = message_or(0xF58, "Turn to the next page.");
}

std::string Mui_book_window::default_help() const {
	return scroll ? message_or(0xF56, "Up and Down or the wheel: scroll   Esc: close")
				  : message_or(0xF59, "Left and Right or Page Up and Down: turn pages   Home and End: first and last   Esc: close");
}

// Paging keys. Enter and Space turn the page when no button has the focus, and close the book after the last page.
bool Mui_book_window::nav_key(SDL_Keycode key) {
	Mui_widget* f         = get_focus();
	const bool  on_button = f && f->is_live() && dynamic_cast<Mui_button*>(f) != nullptr;
	const bool  confirm   = key == SDLK_RETURN || key == SDLK_KP_ENTER || key == SDLK_SPACE;
	if (scroll) {
		auto* sv = dynamic_cast<Mui_scroll_view*>(find("mui.body"));
		if (!sv) {
			return false;
		}
		const int line    = std::max(1, line_h);
		const int page_px = std::max(line, sv->rect.h - line);
		const int end     = std::max(0, int(lines.size()) * line_h + 2 * margin - sv->rect.h);
		switch (key) {
		case SDLK_UP:
			sv->set_scroll(sv->scroll - line);
			return true;
		case SDLK_DOWN:
			sv->set_scroll(sv->scroll + line);
			return true;
		case SDLK_PAGEUP:
			sv->set_scroll(sv->scroll - page_px);
			return true;
		case SDLK_PAGEDOWN:
			sv->set_scroll(sv->scroll + page_px);
			return true;
		case SDLK_HOME:
			sv->set_scroll(0);
			return true;
		case SDLK_END:
			sv->set_scroll(end);
			return true;
		default:
			break;
		}
		if (confirm && !on_button) {
			if (sv->scroll >= end) {
				post([this] {
					finish();
				});
			} else {
				sv->set_scroll(sv->scroll + page_px);
			}
			return true;
		}
		return false;
	}
	switch (key) {
	case SDLK_RIGHT:
	case SDLK_PAGEDOWN:
		turn(1);
		return true;
	case SDLK_LEFT:
	case SDLK_PAGEUP:
		turn(-1);
		return true;
	case SDLK_HOME:
		go_to(0);
		return true;
	case SDLK_END:
		go_to(page_count() - 1);
		return true;
	default:
		break;
	}
	if (confirm && !on_button) {
		turn(1, true);
		return true;
	}
	return false;
}

bool Mui_book_window::key_down(SDL_Keycode chr, SDL_Keycode unicode) {
	if (!has_overlay() && chr != SDLK_UNKNOWN && nav_key(chr)) {
		set_dirty();
		return true;
	}
	return Mui_window::key_down(chr, unicode);
}

bool Mui_book_window::pad_action(Pad_logic::Win_action a) {
	using Pad_logic::Win_action;
	if (!scroll && !has_overlay()) {
		// The shoulder and trigger buttons turn the page; the directions keep walking the focus.
		if (a == Win_action::tab_next || a == Win_action::page_down) {
			turn(1);
			return true;
		}
		if (a == Win_action::tab_prev || a == Win_action::page_up) {
			turn(-1);
			return true;
		}
	}
	return Mui_window::pad_action(a);
}

void Mui_book_window::read(Text_gump* source) {
	Mui_book_window win(source);
	Game_window*    gwin = Game_window::get_instance();
	if (!win.plain.empty()) {
		gwin->get_gump_man()->do_modal_gump(&win, Mouse::hand);
		if (Mui_selftest::active()) {
			tstate().last_pages = win.page_count();
			tstate().last_plain = int(win.plain.size());
		}
	}
	source->mark_themed_read();
	gwin->set_all_dirty();
}

/*
 *  Self-test commands (tools/mui/tests/book.mui).
 *    book-read book|scroll TEXT [FONT]   run the usecode path (set_book, show_pending_text) on a sample text
 *    sign-read SHAPE LINE|LINE...        show a Sign_gump the way display_runes does (waits for a click)
 *    book-callbacks                      log the page-shown callback of the next window
 *    expect-book WHAT VALUE              see the code below
 */
namespace {
	// Sample texts in the game's markup: '~' ends a line, '*' a page.
	std::vector<std::string> sample_text(const std::string& name) {
		if (name == "empty") {
			return {};
		}
		if (name == "short") {
			return {"The Book of Tides~~By Elar the Wanderer",
					"A short note on the tides at Monitor.~The sea rises twice a day and falls twice a day."};
		}
		if (name == "markup") {
			// Tilde line ends, a page break, @ quotes, a tab, and font bytes above 127.
			return {"Notes\tof a @traveller@~~First line~Second line*After the page break~~~~Four tildes above",
					"Caf\xe9 and na\xefve"};
		}
		std::vector<std::string> out;
		const int                paragraphs = name == "huge" ? 600 : 40;
		for (int i = 0; i < paragraphs; i++) {
			std::string t = "Chapter " + std::to_string(i + 1) + "~~";
			t += "In the days after the Banes were bound, the Order kept its records in many hands, and each hand "
				 "wrote what it believed to be true. The scribes of Moonshade set down the names of the lost, "
				 "while those of Fawn kept the tally of the harvest and the weather of the coast. ";
			t += "Where the accounts agree, the matter is plain. Where they differ, the reader is asked to weigh "
				 "them with care and to remember that memory is a poor ledger.";
			out.push_back(t);
		}
		return out;
	}
}    // namespace

bool Mui_book_window::run_command(const std::string& cmd, const std::string& rest, Mui_window* win) {
	if (cmd != "book-read" && cmd != "sign-read" && cmd != "book-callbacks" && cmd != "book-settings" && cmd != "expect-book") {
		return false;
	}
	auto&              st = tstate();
	std::istringstream args(rest);
	auto*              bw = dynamic_cast<Mui_book_window*>(win);
	if (cmd == "book-callbacks") {
		st.log_callbacks = true;
		st.callbacks.clear();
	} else if (cmd == "book-settings") {
		// Read the text size, face and pages settings again, as a live change of them would.
		if (bw) {
			bw->apply_settings();
		}
	} else if (cmd == "book-read") {
		std::string kind;
		std::string text;
		int         font = 4;
		args >> kind >> text >> font;
		Text_gump* g = kind == "scroll" ? static_cast<Text_gump*>(new Scroll_gump(font)) : new Book_gump(font);
		for (const auto& piece : sample_text(text)) {
			g->add_text(piece.c_str());
		}
		g->set_title("Test " + kind);
		auto* uc = dynamic_cast<Usecode_internal*>(Game_window::get_instance()->get_usecode());
		if (!uc) {
			Mui_selftest::report(false, cmd + " " + rest, "no usecode machine");
			delete g;
			return true;
		}
		st.last_themed = uc->selftest_read_book(g);
		st.sessions++;
		std::cout << "MUI-TEST info book session " << st.sessions << " ended" << std::endl;
	} else if (cmd == "sign-read") {
		// The usecode path of display_runes (intrinsics.cc): a Sign_gump with the lines, then a wait for a click.
		int shape = 0;
		args >> shape;
		std::string lines;
		std::getline(args, lines);
		const auto b = lines.find_first_not_of(' ');
		lines        = b == std::string::npos ? std::string() : lines.substr(b);
		std::vector<std::string> parts;
		std::string              cur;
		for (char c : lines) {
			if (c == '|') {
				parts.push_back(cur);
				cur.clear();
			} else {
				cur += c;
			}
		}
		parts.push_back(cur);
		Sign_gump sign(shape, int(parts.size()));
		for (size_t i = 0; i < parts.size(); i++) {
			translate_usecode_text(parts[i]);    // as display_runes does
			sign.add_text(int(i), parts[i]);
		}
		int x = 0;
		int y = 0;
		Get_click(x, y, Mouse::hand, nullptr, false, &sign);
		Game_window::get_instance()->paint();
		std::cout << "MUI-TEST info sign session ended" << std::endl;
	} else if (cmd == "expect-book") {
		std::string what;
		args >> what;
		std::string want;
		std::getline(args, want);
		const auto b = want.find_first_not_of(' ');
		want         = b == std::string::npos ? std::string() : want.substr(b);

		auto check = [&](bool ok, const std::string& got) {
			Mui_selftest::report(ok, "book " + what + " " + want, got);
		};
		if (what == "sessions") {
			check(std::to_string(st.sessions) == want, std::to_string(st.sessions));
		} else if (what == "last-themed") {
			check((st.last_themed ? "yes" : "no") == want, st.last_themed ? "yes" : "no");
		} else if (what == "last-pages") {
			check(std::to_string(st.last_pages) == want, std::to_string(st.last_pages));
		} else if (what == "callbacks-atleast") {
			check(int(st.callbacks.size()) >= std::atoi(want.c_str()), std::to_string(st.callbacks.size()));
		} else if (what == "callbacks") {
			check(std::to_string(st.callbacks.size()) == want, std::to_string(st.callbacks.size()));
		} else if (what == "last-callback-page") {
			const std::string got = st.callbacks.empty() ? "none" : std::to_string(st.callbacks.back().first);
			check(got == want, got);
		} else if (what == "last-callback-has") {
			const std::string got = st.callbacks.empty() ? "none" : st.callbacks.back().second;
			check(got.find(want) != std::string::npos, got.substr(0, 80));
		} else if (!bw) {
			check(false, "no reading window");
		} else if (what == "title") {
			check(bw->get_title_text() == want, bw->get_title_text());
		} else if (what == "page") {
			check(std::to_string(bw->current_page() + 1) == want, std::to_string(bw->current_page() + 1));
		} else if (what == "pages") {
			check(std::to_string(bw->page_count()) == want, std::to_string(bw->page_count()));
		} else if (what == "pages-atleast") {
			check(bw->page_count() >= std::atoi(want.c_str()), std::to_string(bw->page_count()));
		} else if (what == "at-end") {
			const bool end = bw->current_page() + (bw->is_spread() ? 2 : 1) >= bw->page_count();
			check((end ? "yes" : "no") == want, end ? "yes" : "no");
		} else if (what == "spread") {
			check((bw->is_spread() ? "yes" : "no") == want, bw->is_spread() ? "yes" : "no");
		} else if (what == "kind") {
			check((bw->is_scroll_kind() ? "scroll" : "book") == want, bw->is_scroll_kind() ? "scroll" : "book");
		} else if (what == "plain-len") {
			check(std::to_string(bw->plain_text().size()) == want, std::to_string(bw->plain_text().size()));
		} else if (what == "plain-has") {
			check(bw->plain_text().find(want) != std::string::npos, bw->plain_text().substr(0, 80));
		} else if (what == "page-has") {
			const std::string t = bw->page_text(bw->current_page());
			check(t.find(want) != std::string::npos, t.substr(0, 80));
		} else if (what == "scroll") {
			auto*             sv  = dynamic_cast<Mui_scroll_view*>(bw->find("mui.body"));
			const std::string got = sv ? std::to_string(sv->scroll > 0 ? 1 : 0) : "none";
			check(got == want, got);
		} else {
			check(false, "unknown expectation");
		}
	}
	return true;
}
