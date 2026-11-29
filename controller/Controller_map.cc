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
#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif
#include "Controller_map.h"

#include <cctype>
#include <cstdlib>
#include <sstream>

namespace {
	const char* const button_names[Pad_button::Count]
			= {"A", "B", "X", "Y", "VIEW", "MENU", "L3", "R3", "LB", "RB", "UP", "DOWN", "LEFT", "RIGHT", "SHARE", "RT"};
	const char* const context_names[] = {"world", "window", "conversation", "radial"};

	std::string upper(std::string s) {
		for (auto& c : s) {
			c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
		}
		return s;
	}

	std::string trim(const std::string& s) {
		const auto b = s.find_first_not_of(" \t\r");
		if (b == std::string::npos) {
			return {};
		}
		return s.substr(b, s.find_last_not_of(" \t\r") - b + 1);
	}

	bool parse_int(const std::string& tok, int& out) {
		if (tok.empty()) {
			return false;
		}
		char*      end = nullptr;
		const long v   = std::strtol(tok.c_str(), &end, 0);
		if (*end != '\0' || v < -1000000 || v > 1000000) {
			return false;
		}
		out = static_cast<int>(v);
		return true;
	}
}    // namespace

const char* Pad_button::name(Id id) {
	return id >= 0 && id < Count ? button_names[id] : "";
}

std::string Pad_button::key_token(Id id) {
	return std::string("PAD_") + name(id);
}

bool Pad_button::from_name(const std::string& name, Id& out) {
	const std::string u = upper(name);
	for (int i = 0; i < Count; i++) {
		if (u == button_names[i]) {
			out = static_cast<Id>(i);
			return true;
		}
	}
	return false;
}

const char* Controller_map::context_name(Pad_context ctx) {
	return context_names[static_cast<int>(ctx)];
}

bool Controller_map::context_from_name(const std::string& name, Pad_context& out) {
	for (int i = 0; i < 4; i++) {
		if (name == context_names[i]) {
			out = static_cast<Pad_context>(i);
			return true;
		}
	}
	return false;
}

Controller_map Controller_map::load(const std::string& text, std::vector<std::string>& errors) {
	Controller_map     map;
	std::istringstream in(text);
	std::string        raw;
	int                num = 0;
	auto               bad = [&](const std::string& why) {
        errors.push_back("line " + std::to_string(num) + ": " + why);
	};
	while (std::getline(in, raw)) {
		num++;
		const auto        hash = raw.find('#');
		const std::string line = trim(hash == std::string::npos ? raw : raw.substr(0, hash));
		if (line.empty()) {
			continue;
		}
		const auto eq = line.find('=');
		if (eq == std::string::npos) {
			bad("expected 'context button = ACTION'");
			continue;
		}
		std::istringstream left(line.substr(0, eq));
		std::string        ctx_tok;
		std::string        btn_tok;
		std::string        extra;
		left >> ctx_tok >> btn_tok >> extra;
		if (ctx_tok.empty() || btn_tok.empty() || !extra.empty()) {
			bad("expected 'context button' before '='");
			continue;
		}
		Entry e;
		e.line = num;
		if (!context_from_name(ctx_tok, e.context)) {
			bad("unknown context '" + ctx_tok + "'");
			continue;
		}
		std::string b = upper(btn_tok);
		if (b.compare(0, 3, "LT+") == 0) {
			e.lt = true;
			b.erase(0, 3);
		}
		if (!Pad_button::from_name(b, e.button)) {
			bad("unknown button '" + btn_tok + "'");
			continue;
		}
		std::istringstream right(line.substr(eq + 1));
		std::string        act;
		right >> act;
		if (act.empty()) {
			bad("missing action");
			continue;
		}
		e.action       = upper(act);
		bool        ok = true;
		std::string tok;
		while (right >> tok) {
			int v = 0;
			if (!parse_int(tok, v)) {
				bad("parameter '" + tok + "' is not a number");
				ok = false;
				break;
			}
			if (e.params.size() >= 4) {
				bad("more than 4 parameters");
				ok = false;
				break;
			}
			e.params.push_back(v);
		}
		if (!ok) {
			continue;
		}
		bool replaced = false;
		for (auto& old : map.list) {
			if (old.context == e.context && old.button == e.button && old.lt == e.lt) {
				bad(std::string("duplicate ") + context_name(e.context) + " " + (e.lt ? "LT+" : "") + Pad_button::name(e.button)
					+ ", line " + std::to_string(old.line) + " replaced");
				old      = e;
				replaced = true;
				break;
			}
		}
		if (!replaced) {
			map.list.push_back(std::move(e));
		}
	}
	return map;
}

const std::string* Controller_map::action_for(Pad_button::Id button, Pad_context ctx, bool lt) const {
	for (const auto& e : list) {
		if (e.context == ctx && e.button == button && e.lt == lt) {
			return &e.action;
		}
	}
	return nullptr;
}

std::string Controller_map::to_keys_text(Pad_context ctx) const {
	std::string out;
	for (const auto& e : list) {
		if (e.context != ctx) {
			continue;
		}
		out += e.lt ? "Shift-" : "";
		out += Pad_button::key_token(e.button);
		out += '\t';
		out += e.action;
		for (const int p : e.params) {
			out += ' ';
			out += std::to_string(p);
		}
		out += "\t#-\n";
	}
	return out;
}
