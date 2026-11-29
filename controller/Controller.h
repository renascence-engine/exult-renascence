/*
 *  Copyright (C) 2026  The Exult Team
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA 02111-1307, USA.
 */
#ifndef CONTROLLER_H
#define CONTROLLER_H
#include "Controller_map.h"
#include "common_types.h"

#include <SDL3/SDL.h>

#include <string>

/*
 *  Gamepad play. exult.cc already opens every SDL3 gamepad and reads the
 *  left stick; this adds the rest on the same events:
 *    - every button becomes a key event with a private key code ("PAD_A"),
 *      so it is bound to a key action in the key binder, like any key
 *      (the left trigger counts as Shift);
 *    - the right stick moves the cursor (or snaps it to the nearest object
 *      while PAD_CURSOR_SNAP is held);
 *    - the right trigger is a button; the left trigger is the modifier.
 *  With config/input/controller/enabled = no, or with no pad, none of it
 *  runs. Documentation: docs/controller.md.
 */
namespace Controller {
	// Key code of a pad button in the key binder (first of Pad_button::Count
	// consecutive codes; far from any SDL key code).
	constexpr SDL_Keycode pad_key_base = 0x2F000000;
	// Mouse id on the mouse events made here, so they are not mistaken for
	// a real mouse (and do not switch hints back to the keyboard).
	constexpr SDL_MouseID pad_mouse_id = 0x70AD;
	// True if config/input/controller/enabled is not "no".
	bool enabled();
	// Read the configuration and the map again and rebuild the key bindings
	// (after the Options page changed config/input/controller/enabled).
	void reload();
	// The keys-file lines that bind the pad's default buttons (the map's
	// world lines), or an empty string if the pad is turned off. Read by the
	// key binder when it loads the defaults.
	std::string default_keys_text();
	// Every SDL event, first, from Handle_event (exult.cc). dragging: an
	// item is being dragged with the mouse or the pad.
	void observe(const SDL_Event& ev, bool dragging);
	// A gamepad event inside a wait for a click (Get_click: the map, target
	// mode, "use on..."). Returns 1 for a click where the cursor is (A, X),
	// 2 for cancel (B), 0 for anything else. Buttons are not key actions
	// there; the cursor still moves with the right stick (tick).
	int click_event(const SDL_Event& ev, int& x, int& y);
	// Once per main-loop pass: moves the cursor with the right stick, and
	// runs the auto-target. Does nothing when the stick is at rest.
	void tick(uint32 ticks);
	// True when the last input was from a pad (for hints).
	bool last_input_was_pad();
	// Name of a button for hints and the Options page: "A", "LB", "Cross",
	// "L1"... in the style of the pad in use (Xbox when none).
	std::string glyph(Pad_button::Id button);
	// Id (address) of the last actor chosen by the target-cycle button, or -1.
	long last_target();
	// Key actions (the key table in keys.cc points at these).
	void ActionPadClick(const int* params);
	void ActionPadClickRelease(const int* params);
	void ActionPadDoubleClick(const int* params);
	void ActionPadSnap(const int* params);
	void ActionPadSnapRelease(const int* params);
	void ActionPadRadial(const int* params);
	void ActionPadRadialRelease(const int* params);
	void ActionPadPartyNext(const int* params);
	void ActionPadPartyPrev(const int* params);
	void ActionPadTargetNext(const int* params);
	void ActionPadAutoTarget(const int* params);

	// Test hooks for the headless driver (Mui_selftest "pad ..." commands):
	// a virtual SDL gamepad of the Xbox type.
	namespace Test {
		bool        attach();
		bool        detach();
		bool        attached();
		double      bench_tick(int passes);                        // Mean microseconds per tick() with the pad as it is.
		bool        button(const std::string& name, bool down);    // "A", "LB"... as in the map.
		bool        axis(const std::string& name, int value);      // "LEFTX", "RIGHTY", "LT"... (-32768..32767; triggers 0..32767).
		std::string state();                                       // One line: cursor, flags, for logs.
		bool        cursor_on_last_target();
		// World set-up and checks for the scripts. dx, dy are tiles from the avatar.
		bool give(int shape, int frame);    // Put an item in the avatar's pack.
		bool spawn_object(int shape, int frame, int dx, int dy);
		bool spawn_object_clear(int shape, int frame);    // Where it can be picked up.
		bool spawn_monster(int dx, int dy);               // A chaotic monster; remembered in order.
		bool cursor_to_avatar();
		bool object_in_pack();
		bool cursor_to_object();    // Cursor onto the last spawned object.
		void mark_cursor();
		void mark_avatar();
		bool cursor_moved();
		bool avatar_moved();
		bool object_moved();
		bool waiting_for_click();    // In a Get_click wait (the map, target mode).
		long target_index();         // Index (spawn order) of the last target, or -1.
		void set_enabled(bool on);
	}    // namespace Test
}    // namespace Controller
#endif
