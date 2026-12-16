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

#ifndef MUI_WINDOW_H
#define MUI_WINDOW_H

#include "Modal_gump.h"
#include "Mui_theme.h"
#include "Mui_widgets.h"

#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

class Shape_frame;

/*
 *  Shell of a themed menu screen: a modal gump that paints itself into its
 *  own display-resolution layer (UiLayerMenus) over a translucent scrim.
 *  It draws the frame, title bar, tabs (top or left, per theme), the body
 *  built by the subclass, and a footer with the help line, the Enhanced/Modern
 *  theme switch and the page buttons. Dropdown lists and dialogs are
 *  overlays inside the window, not new modal loops.
 */
class Mui_window : public Modal_gump {
public:
	// True while a checkmark tab is laid out (always false now; the self-test asserts it).
	bool has_tick_tab() const {
		return tick_rect.w > 0;
	}
	/*
	 *  What kind of screen a window is (docs/modern_ui.md, UI Standard).
	 *  standard: settings and lists with the full shell. dialog: a small
	 *  question centred over its parent, no help line. book: a page to read
	 *  (the planned books, scrolls and journal view): the page fill and frame
	 *  fade with the window opacity, the text stays solid, the page scrolls in
	 *  the shared scroll view, and it has the X, Esc and title bar dragging of
	 *  every window. No screen uses book yet.
	 */
	enum class Screen_kind {
		standard,
		dialog,
		book
	};

	virtual Screen_kind screen_kind() const {
		return Screen_kind::standard;
	}

	// window_key: the window's name for its own style (Mui::window_style()), null for the menu style.
	explicit Mui_window(std::string title_, const char* window_key = nullptr);
	~Mui_window() override;

	// Gump interface.
	bool uses_render_layer() const override {
		return false;
	}

	bool wants_display_coords() const override {
		return true;
	}

	bool     display_to_local(int sx, int sy, int& lx, int& ly) const override;
	void     set_layer_z_hint(int z) override;
	void     paint() override;
	bool     run() override;
	void     close() override;
	bool     has_point(int x, int y) const override;
	TileRect get_rect() const override;

	/*
	 *  Live mode (feature/live-windows): the window is a non-modal gump
	 *  that sits in the gump chain over the running game. Only the frame
	 *  takes the mouse, there is no scrim, and the main loop steps the
	 *  window through update_gump(). Off by default: every other window
	 *  runs its own modal loop as before.
	 */
	void set_live(bool on);

	bool is_live() const {
		return live_mode;
	}

	bool is_modal() const override {
		return !live_mode;
	}

	void update_gump() override;
	bool handle_kbd_event(void* ev) override;
	// True if a click at this display point lands on the window (frame or popup).
	bool live_hit(int sx, int sy) const;
	// A mouse, wheel or text event for a live window; true if it took it.
	bool live_event(SDL_Event& ev);
	// The live windows now open.
	static const std::vector<Mui_window*>& live_windows();
	bool                                   mouse_down(int mx, int my, MouseButton button) override;
	bool                                   mouse_up(int mx, int my, MouseButton button) override;
	bool                                   mouse_drag(int mx, int my) override;
	bool                                   mousewheel_up(int mx, int my) override;
	bool                                   mousewheel_down(int mx, int my) override;
	bool                                   precise_scroll(int mx, int my, float dx, float dy) override;
	bool                                   pinch(int mx, int my, float scale) override;
	bool                                   key_down(SDL_Keycode chr, SDL_Keycode unicode) override;

	// Gamepad: every themed window takes window actions.
	bool pad_navigable() const override {
		return true;
	}

	bool pad_action(Pad_logic::Win_action a) override;
	void raw_key_event(const SDL_Event& ev) override;
	bool text_input(const char* text) override;

	// The last key event as SDL delivered it (for key capture widgets).
	const SDL_Event& last_raw_key() const {
		return raw_key;
	}

	// Widget services.
	const Mui_theme& theme() const {
		return *theme_ptr;
	}

	float get_scale() const {
		return scale;
	}

	void set_dirty() {
		dirty = true;
	}

	bool is_hover(const Mui_widget* w) const {
		return w && w == hover;
	}

	bool is_focus(const Mui_widget* w) const {
		return w && w == focus;
	}

	bool is_pressed(const Mui_widget* w) const {
		return w && w == pressed;
	}

	void set_focus(Mui_widget* w);

	Mui_widget* get_focus() const {
		return focus;
	}

	std::string current_help() const;
	// Open a popup (e.g. a dropdown list) anchored below the owner.
	void open_popup(Mui_widget* owner, std::unique_ptr<Mui_widget> content, const TileRect& r);
	void close_overlay();

	bool has_overlay() const {
		return !overlays.empty();
	}

	// Confirmation and text prompt dialogs (overlays). Empty labels are
	// the standard Cancel and OK.
	void show_confirm(
			const std::string& msg, bool destructive, std::function<void(bool)> done, const std::string& ok_label = {},
			const std::string& cancel_label = {});
	void show_prompt(const std::string& msg, const std::string& initial, std::function<void(bool, const std::string&)> done);

	// Switch the menu style (writes config/gameplay/menu_style) and relayout.
	void switch_theme(const std::string& name, bool write_menu_style = true);
	// Close the window (returns from do_modal_gump).
	void finish();
	// Run fn at the next safe point (outside widget callbacks), e.g. to
	// rebuild the widget tree or close an overlay.
	void post(std::function<void()> fn);

	// Test driver access.
	Mui_widget* find(const std::string& id);

	const std::string& get_title_text() const {
		return title;
	}

	// A message of exultmsg.txt, or the English when the id is not there.
	static std::string message_or(int id, const char* english);

	// Every widget of the window (chrome, body, footer, overlays).
	std::vector<Mui_widget*> all_widgets() const;
	// Self-test: ids of the focusable controls the four directions do not
	// reach from the first one; count gets the number of controls.
	std::string pad_walk_missing(int& count) const;
	bool        widget_rect(const std::string& id, TileRect& r);

	int get_layer() const {
		return layer;
	}

	void force_paint();

	const TileRect& get_frame_rect() const {
		return frame_rect;
	}

	// Mouse capture for drags (scrollbars, sliders).
	Mui_widget* get_pressed() const {
		return pressed;
	}

	// The body area (layer pixels), for a screen that sizes its content to it (the reading window).
	const TileRect& get_body_rect() const {
		return body_rect;
	}

	const TileRect& get_title_rect() const {
		return title_rect;
	}

	// Window background and frame in percent (100 = one layer, as before).
	int get_opacity() const {
		return opacity_pct;
	}

	// The shell conventions a screen must meet (see check_standard()).
	struct Standard_report {
		std::vector<std::string> problems;

		bool ok() const {
			return problems.empty();
		}

		std::string text() const;
	};

	Standard_report check_standard();

	/*
	 *  The one window frame of the UI Standard (docs/modern_ui.md): the
	 *  title bar, the X and the search box of every themed window, a
	 *  Mui_window or a skinned gump (Inventory, list view, paperdoll), in
	 *  layer (display) pixels. Sizes are the Quest Journal's.
	 */
	constexpr static float main_w_ref   = 900;    // Main windows (the Quest Journal).
	constexpr static float main_h_ref   = 660;
	constexpr static float dialog_w_ref = 560;    // Dialogs and the game menu.
	constexpr static float search_w_ref = 320;    // The search box in the title bar.
	constexpr static float min_hit_ref  = 32;     // Smallest hit target.
	constexpr static float panel_w_ref  = 360;    // Side panels (the conversation window): the main height, this wide.
	constexpr static float margin_ref   = 16;     // Kept free at the display edges.
	constexpr static float button_w_ref = 160;    // Smallest command button in a settings row.

	// Give every command button (secondary, primary, destructive, with text)
	// under root the standard smallest width, so the buttons of a page line up.
	static void standard_buttons(Mui_widget& root);

	using Frame_rects = Mui_frame_rects;

	// The title bar of a window whose frame is `frame`; search_ref > 0 puts
	// a search box of that width (reference pixels) left of the X.
	static Frame_rects frame_layout(const Mui_theme& th, float scale, const TileRect& frame, float search_ref);
	// The size of a main window on a layer of lw x lh.
	static void main_size(int lw, int lh, float scale, int& w, int& h);
	// The size of a side panel (the conversation window): the main window's height and panel_w_ref : main_w_ref of its width.
	static void panel_size(int lw, int lh, float scale, int& w, int& h);
	/*
	 *  The column rule of every main window (UI Standard, "Proportions"): a
	 *  tree takes tree_pct percent of the body, and the list and the detail
	 *  share what is left after the gaps, list_pct to the rest. With no tree
	 *  (the Quest Journal) the list and detail share the body less one gap.
	 *  Widths in layer pixels; tree_w is 0 without a tree, detail_w 0 without detail.
	 */
	constexpr static int tree_pct = 22;
	constexpr static int list_pct = 46;
	static void          columns(
					 int body_w, int gap, bool with_tree, bool with_detail, int& tree_w, int& list_w, int& detail_w,
					 int list_share = list_pct);
	// The frame border width.
	static int frame_border(const Mui_theme& th, float scale);
	// Frame, title bar and the page round `page` as a Mui_window paints
	// them (for the skinned gumps; page is the body area, layer pixels).
	// with_page false: only the frame and the title bar (a bar over art, e.g. the paperdoll).
	static void paint_chrome(Mui_painter& p, const Frame_rects& fr, const TileRect& page, bool with_page = true);
	// The title text in the title bar.
	static void paint_title_text(Mui_painter& p, const Frame_rects& fr, const std::string& text, Mui_font_role role);

	// What a test measures of a window's frame (layer pixels).
	bool frame_metrics(Frame_rects& out) const override;

	// Test driver: pretend the pointer rests on a widget (for tooltips) and
	// the text of the tooltip showing, if any. A layer pixel (palette index)
	// of the foreground (fg) or background (bg) layer, -1 if none.
	bool        test_hover(const std::string& id);
	std::string tooltip_text() const;
	int         layer_pixel(bool background, int x, int y) const;
	// Move the window as a title bar drag would (clamped to the display).
	void move_by(int dx, int dy);
	bool title_on_screen() const;

protected:
	std::string title;
	// Build the body; called again whenever the theme or size changes.
	virtual void build(Mui_box& body) = 0;

	// Optional tabs. Tab change rebuilds the body.
	virtual std::vector<std::string> tab_labels() const {
		return {};
	}

	// Optional stable names of the tabs (test driver parts "mui.tabs.<key>").
	virtual std::vector<std::string> tab_keys() const {
		return {};
	}

	virtual void on_tab(int index) {
		tab_index = index;
	}

	// Optional sidebar at the left (a Mui_tree), used instead of tabs; it
	// scrolls by itself and keeps its scroll position across rebuilds.
	virtual std::unique_ptr<Mui_widget> build_sidebar() {
		return nullptr;
	}

	virtual float sidebar_width() const {
		return theme().sidebar_width;
	}

	// Type role of the title (small dialogs use the smaller heading).
	virtual Mui_font_role title_font() const {
		return Mui_font_role::title;
	}

	// Extra footer buttons (right side).
	virtual void build_footer(Mui_box& footer) {
		ignore_unused_variable_warning(footer);
	}

	// Optional widgets in the title bar, right-aligned before the close
	// button (e.g. a search field). Width in reference pixels.
	virtual void build_title(Mui_box& bar) {
		ignore_unused_variable_warning(bar);
	}

	virtual float title_bar_width() const {
		return search_w_ref;
	}

	// The id of the row of filters below the title bar, if the window has
	// one (R3: every window puts it in the same place).
	virtual std::string filter_row_id() const {
		return std::string();
	}

	// The X and Y pad buttons; most windows do not use them.
	virtual bool on_pad_secondary() {
		return false;
	}

	virtual bool on_pad_tertiary() {
		return false;
	}

	virtual void on_cancel() {
		finish();
	}

	virtual void on_apply() {}

	// True when the window holds changes that were not applied: Esc or the
	// X then ask "Discard changes?" first.
	virtual bool has_changes() const {
		return false;
	}

	// True when the last on_apply() left something unwritten; OK then keeps
	// the window open.
	virtual bool apply_failed() const {
		return false;
	}

	// The "Reset page" link of a settings footer.
	virtual void on_reset_page() {}

	// Windows that open centred over their parent (dialogs) do not keep the
	// place the user dragged them to.
	virtual bool remember_position() const {
		return true;
	}

	// Esc, the X and the checkmark tab: Cancel, after "Discard changes?"
	// when has_changes().
	void request_cancel();

	// The standard footers. Settings: "Reset page" link at the left, then
	// Cancel, Apply, OK. Live: "Reset page", then "Revert changes".
	// Choice: No/Yes, or Cancel/OK when ok_cancel. Action: only the verb
	// buttons the screen adds (the X and Esc close). The confirming button
	// is the primary one (the danger colour when destructive), always last.
	enum class Footer_kind {
		settings,
		live,    // Changes apply at once: Reset page, Revert changes (Options).
		yes_no,
		ok_cancel,
		action    // Only the screen's own verbs: the X and Esc close.
	};

	// The live footer's "Revert changes" and whether there is anything to revert.
	virtual void on_revert() {}

	virtual bool can_revert() const {
		return false;
	}

	void add_standard_buttons(Mui_box& footer, Footer_kind kind, bool destructive = false);

	// Preferred window size in reference pixels; height 0 = fit content.
	// Main windows: the Quest Journal's size (UI Standard).
	virtual void preferred_size(float& w, float& h) const {
		w = main_w_ref;
		h = main_h_ref;
	}

	// True for a window that takes the whole display (the world map): no
	// margin is kept free at the display edges.
	virtual bool fills_display() const {
		return false;
	}

	// Hint shown in the help line when nothing is hovered or focused.
	virtual std::string default_help() const;

	// Small dialogs have no help line.
	virtual bool show_help_line() const {
		return true;
	}

	// The checkmark tab of round 1 is gone in Enhanced and Modern: the X is the only
	// close control. Nothing overrides this; Classic gumps never use Mui_window.
	virtual bool show_tick_tab() const {
		return false;
	}

	// Adjust a private copy of the loaded theme (e.g. the cheat window's red
	// accent and sidebar tabs); called before each build after a theme load.
	virtual void adjust_theme(Mui_theme& t) const {
		ignore_unused_variable_warning(t);
	}

	int  tab_index = 0;
	void rebuild();    // Rebuild all widgets later (keeps tab and focus id).

	// Lay the widgets out again after a content size changed (keeps the
	// widgets, focus and scroll position).
	void relayout() {
		layout_all();
	}

	// Rebuild later and then focus the widget with this id.
	void rebuild(const std::string& focus_id);

	// Run a screen with its own loop (text-mode cheat menus, shape browser,
	// map) with this window hidden; it shows again on the next paint.
	void run_hidden(const std::function<void()>& fn);

private:
	std::shared_ptr<Mui_theme>       theme_ptr;
	float                            scale          = 1;
	int                              scale_percent  = 100;
	int                              text_percent   = 100;
	int                              layer          = -1;
	int                              scrim          = -1;
	int                              layer_w        = 0;
	int                              layer_h        = 0;
	int                              z_hint         = 0;
	bool                             dirty          = true;
	bool                             need_build     = true;
	bool                             theme_adjusted = false;
	int                              bg_layer       = -1;    // Frame and fills when opacity < 100.
	int                              opacity_pct    = 100;
	int                              drag_dx        = 0;    // Offset of the frame from the centred place.
	int                              drag_dy        = 0;
	bool                             drag_title     = false;
	int                              drag_from_x    = 0;
	int                              drag_from_y    = 0;
	int                              drag_base_x    = 0;
	int                              drag_base_y    = 0;
	uint32                           hover_since    = 0;
	bool                             hover_pinned   = false;    // Test driver: do not follow the pointer.
	bool                             tip_shown      = false;
	Mui_widget*                      tip_owner      = nullptr;
	bool                             pos_loaded     = false;
	TileRect                         frame_rect{0, 0, 0, 0};    // Whole window.
	Frame_rects                      frame_rects;               // Its title bar, X and search box.
	TileRect                         title_rect{0, 0, 0, 0};
	TileRect                         tabs_rect{0, 0, 0, 0};
	TileRect                         body_rect{0, 0, 0, 0};
	TileRect                         help_rect{0, 0, 0, 0};
	TileRect                         footer_rect{0, 0, 0, 0};
	TileRect                         tick_rect{0, 0, 0, 0};    // Checkmark tab (gump look).
	int                              tick_scale = 0;
	std::unique_ptr<Mui_button>      close_button;
	std::unique_ptr<Mui_tabs>        tabs;
	std::unique_ptr<Mui_scroll_view> body;
	std::unique_ptr<Mui_scroll_view> sidebar;
	int                              sidebar_scroll = 0;
	std::unique_ptr<Mui_help_line>   help_line;
	std::unique_ptr<Mui_box>         footer;
	std::unique_ptr<Mui_box>         title_bar;
	Mui_box*                         body_box = nullptr;

	struct Overlay {
		std::unique_ptr<Mui_widget> root;
		Mui_widget*                 owner  = nullptr;
		bool                        dialog = false;
		std::string                 prev_focus;
	};

	std::vector<Overlay> overlays;
	Mui_widget*          hover   = nullptr;
	Mui_widget*          focus   = nullptr;
	Mui_widget*          pressed = nullptr;
	SDL_Event            raw_key{};
	uint32               caret_ticks = 0;

	std::vector<std::function<void()>> pending;

	bool                live_mode    = false;    // Non-modal (see set_live).
	bool                live_capture = false;    // A press that began on the frame.
	void                process_pending();
	void                rebuild_now();
	bool                ensure_layers();
	void                destroy_layers();
	void                hide_layers();
	void                layout_all();
	void                paint_frame(Mui_painter& p);
	void                paint_title(Mui_painter& p);
	void                paint_tooltip(Mui_painter& p);
	std::string         tooltip_for(const Mui_widget* w) const;
	void                reset_position();
	void                paint_gump_box(Mui_painter& p, const TileRect& r);
	static void         paint_gump_box_on(Mui_painter& p, const Mui_theme& th, const TileRect& r);
	void                paint_tick_tab(Mui_painter& p);
	static Shape_frame* tick_tab_shape();
	void                paint_overlay(Mui_painter& p, Overlay& o);
	// Widget roots in hit order (topmost first).
	std::vector<Mui_widget*> roots() const;
	std::vector<Mui_widget*> focus_chain() const;
	Mui_widget*              hit_widget(int x, int y) const;
	void                     move_focus(int dir);
	// Directional focus: the nearest focusable control in a direction
	// (Pad_logic::focus_dir); stays put when there is none.
	void move_focus_dir(Pad_logic::Dir d);
	// The scroll view the focused widget sits in, or the body.
	Mui_scroll_view* scroll_target() const;
	void             pad_zone(int step);
	void             clear_pointers();
	void             update_text_input();
	void             sync_text_input();
	bool             wants_text_input() const;
	std::string      focus_id_for_rebuild;
	std::string      requested_focus;
};

/*
 *  A question in the menu style, shown instead of the classic Yes/No box,
 *  the "keep these settings?" countdown and the number slider while a
 *  themed window is open (Yesno_gump::ask, Countdown_gump::ask and
 *  Gump_manager::prompt_for_number call it through their themed hooks).
 *  Same answers and timing as the classic gumps: Yes/Enter/Y, No/Esc/N,
 *  and the countdown answers No when it runs out.
 */
class Mui_dialog_window : public Mui_window {
public:
	enum class Kind {
		yes_no,
		countdown,
		number
	};

	Mui_dialog_window(std::string text_, Kind kind_);

	// Yes/No; timeout in seconds counts down to No (< 0: no countdown).
	static bool ask(const std::string& text, int timeout);
	// A number in [minv, maxv]; false if escaped (when allowed).
	static bool ask_number(int minv, int maxv, int step, int defval, bool can_escape, int& value);

	bool get_answer() const {
		return answer;
	}

	bool run() override;
	bool key_down(SDL_Keycode chr, SDL_Keycode unicode) override;
	bool pad_action(Pad_logic::Win_action a) override;

protected:
	void build(Mui_box& body) override;
	void build_footer(Mui_box& footer) override;
	void on_cancel() override;
	void on_apply() override;

	Mui_font_role title_font() const override {
		return Mui_font_role::heading;
	}

	void preferred_size(float& w, float& h) const override {
		w = dialog_w_ref;
		h = 0;
	}

	bool show_help_line() const override {
		return false;
	}

public:
	Screen_kind screen_kind() const override {
		return Screen_kind::dialog;
	}

private:
	std::string text;
	Kind        kind;
	bool        answer     = false;
	int         timeout    = 0;    // Seconds.
	uint32      start_time = 0;
	int         shown_left = -1;    // Seconds shown in the countdown.
	int         minv = 0, maxv = 0, step = 1, value = 0;
	bool        can_escape = true;

	void        answer_with(bool yes);
	std::string countdown_text() const;
};

#endif
