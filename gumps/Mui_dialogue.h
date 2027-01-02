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

#ifndef MUI_DIALOGUE_H
#define MUI_DIALOGUE_H

#include "Gump.h"
#include "Mui_theme.h"
#include "rect.h"

#include <array>
#include <memory>
#include <string>
#include <vector>

struct Speech_speaker;

class Mui_painter;
class Mui_text_font;

/*
 *  The themed conversation view. Not a gump: Conversation owns it (null in
 *  the classic style) and pushes copies of its state (faces, answers,
 *  text) into it. It paints one standard window (the Quest Journal's
 *  frame, title bar with the speaker's name, X and opacity) into two
 *  full-display layers below every gump (frame, text and answers at z 0;
 *  the speaker's portrait at z 1 with translucency), a narrow window down
 *  one side that the title bar drags. It runs its own wait loops for
 *  "continue" and for answer choices.
 */
class Mui_dialogue {
public:
	struct Face {
		int         shape    = -1;
		int         frame    = 0;
		bool        used     = false;
		bool        drawable = false;    // Has a face frame and is not hidden.
		bool        large    = false;    // Guardian, serpents.
		std::string name;                // Speaker label, may be empty.
		int         npc_num = -1;        // The speaking NPC (for placing the window), -1 if none.
		// For read-aloud (the voice of the speaker); not drawn.
		int         face_num = 0;        // Face (portrait) number, 0 when not known.
		int         sex      = -1;       // 1 female by the engine's data, else -1 (the data never says male).
		std::string desc;                // The shape's own name (woman, wench, man).
		bool        creature = false;    // Monster shape class.
		bool        avatar   = false;    // The Avatar.
	};

	enum class Wait {
		none,
		page,    // Between pages of one text.
		cont,    // Click to continue after the last page.
		choice
	};

	// One line of the scroll-back history: a said text or a chosen answer.
	struct Entry {
		std::string speaker;    // Label, may be empty.
		std::string text;
		bool        choice = false;
	};

	// Resolve config/gameplay/dialogue_style (follow -> menu_style). Sets
	// theme to the theme name, or "classic"; false for the classic view.
	static bool resolve_style(std::string& theme);

	explicit Mui_dialogue(std::shared_ptr<Mui_theme> theme);
	~Mui_dialogue();
	Mui_dialogue(const Mui_dialogue&)            = delete;
	Mui_dialogue& operator=(const Mui_dialogue&) = delete;

	void set_faces(const std::array<Face, 2>& faces, int active);
	void set_answers(const std::vector<std::string>& list);
	void show_choices(bool on);
	// Page the text into the panel, waiting between pages; the last page
	// stays shown.
	void say(const std::string& text, bool large);
	void wait_continue();
	// Index of the chosen answer, or -2 for Escape / right click.
	int  choose();
	void hide();
	void paint();
	// History of the session: Conversation adds the chosen answers.
	void add_choice(const std::string& speaker, const std::string& text);
	void clear_history();

	// Test support.
	const std::string& theme_name() const {
		return theme->name;
	}

	const std::string& current_page() const {
		return page_text;
	}

	const std::vector<std::string>& page_log() const {
		return log;
	}

	Wait waiting() const {
		return wait;
	}

	const std::vector<Entry>& get_history() const {
		return history;
	}

	bool history_open() const {
		return hist_open;
	}

	// Scroll offset of the open history and its largest value.
	int history_scroll() const {
		return hist_scroll;
	}

	int history_scroll_max() const {
		return hist_max_scroll();
	}

	// Label of the speaker of the shown text (may be empty).
	std::string speaker() const;

	// The title bar text: the speaker's label.
	std::string title_text() const {
		return speaker();
	}

	// The focused answer.
	int focus_index() const {
		return focus;
	}

	// The window sits on the right-hand side by default (the left had the
	// Avatar or the speaker under it).
	bool on_right() const {
		return side_right;
	}

	// The window was placed by the player (dragged or restored from config).
	bool user_placed() const {
		return user_pos;
	}

	// Who speaks, for read-aloud: the number, sex and kind as well as the name.
	Speech_speaker speaker_info() const;

	// Layer rectangle of "answer.N", "continue", "text", "face.0", "face.1"
	// (the speaker's portrait, in its slot), "face", "panel", "title",
	// "close", "answers", "footer", "history.close", "history.thumb",
	// "history.track".
	bool part_rect(const std::string& part, TileRect& r);
	// The window's frame, title bar and X as a Mui_window lays them out.
	bool frame_metrics(Mui_frame_rects& out);
	// Layer rectangles of the Avatar and of every NPC shown in a face (the
	// ones the window must not cover by default); false if none is on screen.
	std::vector<TileRect> actor_rects() const;
	// Test support: rectangles that stand in for the actors (empty: the real ones).
	static std::vector<TileRect>& test_actors();
	// Move the window as a title bar drag does (clamped on screen); saves it.
	void move_by(int dx, int dy);
	// The config key and the position saved for the current display size.
	std::string position_key() const;
	bool        saved_position(int& x, int& y) const;

	int get_layer() const {
		return layer;
	}

	// The layer of the panel frame and fills when the window opacity is
	// below 100 (-1 otherwise), and that opacity in percent.
	int get_bg_layer() const {
		return bg_layer;
	}

	int get_opacity() const {
		return opacity_pct;
	}

	// A pixel (palette index) of the text layer or the background layer, -1 if none.
	int layer_pixel(bool background, int x, int y) const;

private:
	struct Layout {
		TileRect         panel;    // The window frame.
		Mui_frame_rects  fr;       // Its title bar and X.
		TileRect         inner;    // The page inside the frame, less padding.
		TileRect         cards[2];
		bool             card_shown[2] = {false, false};    // Only the speaker's slot, when it has a portrait.
		bool             body_card[2]  = {false, false};    // The card holds a full body (Hires_body.h), not a face.
		TileRect         portrait;                          // The speaker's portrait card (empty: none).
		TileRect         text;
		TileRect         answers;    // Visible answer area (when choosing), above the footer.
		TileRect         footer;
		TileRect         cue;
		int              line_h       = 1;
		int              lines        = 3;
		int              indent       = 0;    // The first narrow_lines lines of the text start this far in (beside the portrait).
		int              narrow_lines = 0;
		int              rows         = 0;    // One column: one row per answer.
		int              btn_h        = 1;    // The smallest button.
		int              gap          = 1;
		int              content_h    = 0;    // Height of all answer buttons.
		int              bar_w        = 0;
		int              top_off      = 0;    // The buttons sit at the bottom of the area when they are few.
		std::vector<int> btn_y;               // Top of each button, from the first.
		std::vector<int> btn_hh;
		std::vector<std::vector<std::string>> btn_lines;    // Wrapped text of each answer.
	};

	// History mode: the page of the window shows the history instead.
	struct Hist_line {
		std::string text;
		int         y      = 0;    // Top, relative to the content.
		bool        label  = false;
		bool        choice = false;
	};

	struct Hist_layout {
		TileRect               header;
		TileRect               close;
		TileRect               view;     // Visible entries.
		TileRect               track;    // Scrollbar.
		TileRect               thumb;
		TileRect               footer;
		int                    line_h    = 1;
		int                    label_h   = 1;
		int                    content_h = 0;
		std::vector<Hist_line> lines;
	};

	std::shared_ptr<Mui_theme> theme;
	int                        layer        = -1;
	int                        face_layer   = -1;
	int                        bg_layer     = -1;    // Panel frame and fills below 100% opacity.
	int                        opacity_pct  = 100;
	int                        layer_w      = 0;
	int                        layer_h      = 0;
	float                      scale        = 1;
	float                      text_size    = 1;      // Body text size factor.
	int                        size_percent = 100;    // Conversation size, percent.
	// The window: a side by default, or where the player put it.
	bool                     side_decided = false;
	bool                     side_right   = false;
	bool                     user_pos     = false;
	int                      user_x       = 0;
	int                      user_y       = 0;
	bool                     drag         = false;
	bool                     drag_moved   = false;
	int                      grab_x       = 0;    // Pointer offset into the window.
	int                      grab_y       = 0;
	bool                     close_press  = false;
	int                      pos_w        = 0;    // Layer size the saved position was read for.
	int                      pos_h        = 0;
	bool                     shown        = false;
	bool                     dirty        = true;
	std::array<Face, 2>      faces;
	int                      active = 0;
	std::vector<std::string> answers;
	bool                     choosing = false;
	int                      focus    = 0;
	int                      hover    = -1;
	int                      scroll   = 0;
	Wait                     wait     = Wait::none;
	// The shown text and who said it.
	std::vector<std::string> page_lines;
	std::string              page_text;
	bool                     text_large = false;
	int                      text_slot  = -1;
	int                      text_shape = -1;
	std::vector<std::string> log;    // Every page shown (test driver only).
	Layout                   lay;
	// Scroll-back history.
	std::vector<Entry> history;
	bool               hist_open   = false;
	int                hist_scroll = 0;
	bool               hist_drag   = false;
	int                hist_grab   = 0;    // Pointer offset into the thumb.
	Hist_layout        hl;
	Wheel_accum        wheel_acc;    // Trackpad swipe amounts not yet a whole notch.
	// Auto-advance: milliseconds of reading time per character, 0 = off.
	int advance_ms = 0;

	bool                                  ensure_layers();
	void                                  destroy_layers();
	const Mui_text_font*                  body_font() const;
	void                                  layout(Mui_painter& p);
	void                                  place_window(Layout& L, int margin);
	void                                  set_window_pos(int x, int y);
	void                                  load_position();
	void                                  save_position();
	void                                  paint_window(Mui_painter& p, Mui_painter* bg);
	std::vector<std::vector<std::string>> paginate(const std::string& text, const Mui_text_font* font) const;
	void                                  show_page(const std::vector<std::string>& lines);
	TileRect                              answer_rect(int i) const;
	int                                   answer_at(int x, int y) const;
	void                                  set_focus(int i);
	void                                  scroll_by(int dy);
	void                                  paint_panel(Mui_painter& p, Mui_painter* bg = nullptr);
	void                                  paint_card(Mui_painter& p, int slot, bool fill, bool label);
	void                                  paint_answers(Mui_painter& p);
	void                                  paint_faces(Mui_painter& p);
	void                                  layout_history(Mui_painter& p);
	void                                  paint_history(Mui_painter& p, Mui_painter* bg = nullptr);
	void                                  open_history();
	void                                  close_history();
	void                                  hist_scroll_to(int y);
	int                                   hist_max_scroll() const;
	// Handle an input while the history is open; true if it was used.
	bool hist_key(int key);
	int  wait_input(Wait mode);
	bool to_layer(int sx, int sy, int& lx, int& ly) const;
};

#endif
