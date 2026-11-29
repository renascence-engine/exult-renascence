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
#ifndef CONTROLLER_MAP_H
#define CONTROLLER_MAP_H
#include <string>
#include <vector>

/*
 *  The default gamepad map: which key action each pad button runs. No SDL
 *  and no game types, so it can be tested alone (Controller_map_test.cc).
 *
 *  Text format (data/controller_map.txt, <PATCH>/controller_map.txt):
 *      context [LT+]BUTTON = ACTION_NAME [numbers]    # comment
 *  context is world, window, conversation or radial. BUTTON is one of the
 *  names in Pad_button. "LT+" means the left trigger is held (it is a
 *  modifier, like Shift on a keyboard). ACTION_NAME is a key action of
 *  keys.cc (a new one or an existing one) and the numbers are its
 *  parameters, as in a keys file.
 *
 *  The game loads the "world" lines into the key binder as pad keys
 *  ("PAD_A", "Shift-PAD_LB"), so a button is rebound in the key bindings
 *  editor or a keys file like any key.
 */
struct Pad_button {
	// Standard SDL3 gamepad layout, named as on an Xbox pad. The left
	// trigger is not a button: it is the modifier "LT+".
	enum Id {
		A,
		B,
		X,
		Y,
		View,    // SDL "back"
		Menu,    // SDL "start"
		L3,      // Left stick click
		R3,      // Right stick click
		LB,      // Left shoulder
		RB,      // Right shoulder
		Up,      // D-pad
		Down,
		Left,
		Right,
		Share,    // SDL "misc 1" (Series X Share, Deck "...")
		RT,       // Right trigger, as a button
		Count
	};

	// Upper-case name used in the map ("A", "VIEW", "LB"...).
	static const char* name(Id id);
	// Key token used in a keys file ("PAD_A", "PAD_VIEW"...).
	static std::string key_token(Id id);
	// False if the name is not a button.
	static bool from_name(const std::string& name, Id& out);
};
enum class Pad_context {
	world,
	window,
	conversation,
	radial
};

class Controller_map {
public:
	struct Entry {
		Pad_context      context = Pad_context::world;
		Pad_button::Id   button  = Pad_button::A;
		bool             lt      = false;    // The left trigger is held.
		std::string      action;             // Upper case.
		std::vector<int> params;
		int              line = 0;
	};

	// Parse map text. A bad line is skipped and described in errors
	// ("line 3: unknown button 'Z'"); the rest still loads. A button listed
	// twice in one context keeps its last line (and is reported).
	static Controller_map load(const std::string& text, std::vector<std::string>& errors);
	// The action a button runs in a context, or null. lt: the left trigger
	// is held.
	const std::string* action_for(Pad_button::Id button, Pad_context ctx, bool lt = false) const;

	const std::vector<Entry>& entries() const {
		return list;
	}

	// The lines of one context as keys-file text ("PAD_A\tPAD_CLICK\t# ...").
	// Every line carries "#-", so none of them is listed in the help screen.
	std::string        to_keys_text(Pad_context ctx) const;
	static const char* context_name(Pad_context ctx);
	static bool        context_from_name(const std::string& name, Pad_context& out);

private:
	std::vector<Entry> list;
};
#endif
