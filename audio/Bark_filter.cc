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
#include "Bark_filter.h"

#include <algorithm>
#include <cstdlib>
#include <sstream>

namespace Bark_filter {
	Verdict decide(const Input& in) {
		if (in.non_speaking) {
			return Verdict::drop;
		}
		if (!in.is_person || in.is_avatar || !in.on_screen || in.distance > max_tiles) {
			return Verdict::drop;
		}
		if (in.age_ms >= stale_ms) {
			return Verdict::drop;
		}
		return in.conversation_speaking ? Verdict::wait : Verdict::speak;
	}

	size_t Silent_shapes::parse(const std::string& text, const std::string& game) {
		size_t             added = 0;
		std::istringstream lines(text);
		std::string        line;
		while (std::getline(lines, line)) {
			line = line.substr(0, line.find('#'));
			std::istringstream words(line);
			std::string        which;
			if (!(words >> which) || (which != "all" && which != game)) {
				continue;
			}
			std::string word;
			while (words >> word) {
				char*      end   = nullptr;
				const long shape = std::strtol(word.c_str(), &end, 0);
				if (end != word.c_str() && *end == '\0' && shape >= 0 && shape < 0x10000 && !contains(int(shape))) {
					shapes.push_back(int(shape));
					added++;
				}
			}
		}
		return added;
	}

	bool Silent_shapes::contains(int shape) const {
		return std::find(shapes.begin(), shapes.end(), shape) != shapes.end();
	}

	bool Pending::add(const Bark& bark, bool* dropped_far) {
		if (dropped_far) {
			*dropped_far = false;
		}
		seen.erase(
				std::remove_if(
						seen.begin(), seen.end(),
						[&](const Seen& s) {
							return bark.queued_ms - s.at_ms >= repeat_ms;
						}),
				seen.end());
		for (const Seen& s : seen) {
			if (s.speaker == bark.speaker && s.text == bark.text) {
				return false;
			}
		}
		seen.push_back({bark.speaker, bark.text, bark.queued_ms});
		list.push_back(bark);
		if (list.size() > max_pending) {
			// The farthest goes; of equals, the latest.
			auto farthest = list.begin();
			for (auto it = list.begin(); it != list.end(); ++it) {
				if (it->distance >= farthest->distance) {
					farthest = it;
				}
			}
			if (dropped_far) {
				*dropped_far = true;
			}
			list.erase(farthest);
		}
		return true;
	}

	size_t Pending::drop_stale(uint32_t now_ms) {
		const size_t before = list.size();
		list.erase(
				std::remove_if(
						list.begin(), list.end(),
						[&](const Bark& b) {
							return now_ms - b.queued_ms >= uint32_t(stale_ms);
						}),
				list.end());
		return before - list.size();
	}

	bool Pending::take(Bark& out) {
		if (list.empty()) {
			return false;
		}
		auto nearest = list.begin();
		for (auto it = list.begin(); it != list.end(); ++it) {
			if (it->distance < nearest->distance) {
				nearest = it;
			}
		}
		out = *nearest;
		list.erase(nearest);
		return true;
	}
}    // namespace Bark_filter
