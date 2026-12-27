/*
 *  map_undo.cc - Undo and redo stack for map editing.
 *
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

#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif

#include "map_undo.h"

#include <algorithm>
#include <utility>

void Map_undo_stack::set_depth(size_t d) {
	depth = d;
	if (depth == 0) {
		clear();
		return;
	}
	while (done.size() > depth) {
		done.pop_front();
	}
	while (undone.size() > depth) {
		undone.pop_front();
	}
}

void Map_undo_stack::begin(const char* label) {
	if (open++ == 0) {
		pending.label = label ? label : "";
		pending.actions.clear();
	}
}

bool Map_undo_stack::end() {
	if (open == 0) {
		return false;
	}
	--open;
	if (open > 0) {
		return false;
	}
	Step step = std::move(pending);
	pending   = Step();
	for (auto& act : step.actions) {
		act->finish();
	}
	step.actions.erase(
			std::remove_if(
					step.actions.begin(), step.actions.end(),
					[](const Action_ptr& act) {
						return act->is_noop();
					}),
			step.actions.end());
	if (step.actions.empty() || depth == 0) {
		return false;
	}
	done.push_back(std::move(step));
	while (done.size() > depth) {
		done.pop_front();
	}
	undone.clear();
	return true;
}

void Map_undo_stack::add(Action_ptr action) {
	if (is_recording() && action) {
		pending.actions.push_back(std::move(action));
	}
}

bool Map_undo_stack::undo() {
	if (done.empty() || open > 0 || applying) {
		return false;
	}
	Step step = std::move(done.back());
	done.pop_back();
	applying = true;
	// Last change first.
	for (auto it = step.actions.rbegin(); it != step.actions.rend(); ++it) {
		(*it)->undo();
	}
	applying = false;
	undone.push_back(std::move(step));
	return true;
}

bool Map_undo_stack::redo() {
	if (undone.empty() || open > 0 || applying) {
		return false;
	}
	Step step = std::move(undone.back());
	undone.pop_back();
	applying = true;
	for (auto& act : step.actions) {
		act->redo();
	}
	applying = false;
	done.push_back(std::move(step));
	return true;
}

std::string Map_undo_stack::undo_label() const {
	return done.empty() ? std::string() : done.back().label;
}

std::string Map_undo_stack::redo_label() const {
	return undone.empty() ? std::string() : undone.back().label;
}

void Map_undo_stack::clear() {
	done.clear();
	undone.clear();
	pending.actions.clear();
	open = 0;
}
