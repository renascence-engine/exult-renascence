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
#ifndef BARK_FILTER_H
#define BARK_FILTER_H
#include <cstdint>
#include <string>
#include <vector>

/*
 *  Which barks are spoken (docs/tts.md, "Barks"). Pure decisions and a small pending list: no engine
 *  includes and no clock of its own, so Bark_filter_test links it alone. Tts::bark gathers the inputs.
 *  The numbers are the card's (tts-barks.md); change them here.
 */
namespace Bark_filter {
	constexpr int      max_tiles   = 16;       // A speaker further than this is not heard (15 and 16 are, 17 is not).
	constexpr int      stale_ms    = 3000;     // A waiting bark this old is dropped (2999 is spoken, 3000 is not).
	constexpr size_t   max_pending = 3;        // A fourth drops the farthest.
	constexpr uint32_t repeat_ms   = 10000;    // The same speaker's identical text within this is dropped.

	struct Input {
		bool is_person             = false;    // A numbered NPC (party members included).
		bool is_avatar             = false;    // The Avatar's own bark text.
		bool on_screen             = false;    // The speaker is inside the game window.
		int  distance              = 0;        // Tiles from the Avatar.
		int  age_ms                = 0;        // Since the bark appeared.
		bool conversation_speaking = false;    // A conversation line is being spoken or waits to be.
		bool non_speaking          = false;    // An animal or other creature that makes sounds, not speech (Silent_shapes).
	};
	enum class Verdict {
		speak,    // Say it now (when nothing else is being spoken).
		wait,     // Keep it, ask again.
		drop
	};
	Verdict decide(const Input& in);

	// The shapes that never speak a bark (animals), from data/tts_bark_silent.txt and <PATCH>/tts_bark_silent.txt.
	// One line per game: "bg 0x1A4 0x1A5" or "si 495 496" or "all 12"; a number is decimal or 0x hex, '#' starts a
	// comment. Only the lines for the running game (or "all") are kept. Several parse() calls add up.
	class Silent_shapes {
	public:
		// Returns how many shapes were added by this text.
		size_t parse(const std::string& text, const std::string& game);
		bool   contains(int shape) const;

		bool empty() const {
			return shapes.empty();
		}

		void clear() {
			shapes.clear();
		}

	private:
		std::vector<int> shapes;
	};

	struct Bark {
		uint64_t    speaker = 0;    // Any stable key for the speaker (the NPC number).
		std::string text;           // Game text.
		int         distance  = 0;
		uint32_t    queued_ms = 0;
	};

	// The barks waiting to be spoken. Not thread safe (main thread only).
	class Pending {
	public:
		// False when the bark is dropped on arrival: the same speaker said the same text less than repeat_ms
		// ago (kept even when the first was not spoken, so a looping bark does not pile up). When the list is
		// over max_pending, the farthest goes (it may be this one: then true is still returned, dropped_far set).
		bool add(const Bark& bark, bool* dropped_far = nullptr);
		// Remove barks that are stale at now_ms; the count is returned.
		size_t drop_stale(uint32_t now_ms);
		// Take the nearest waiting bark (the earliest of equals). False when none.
		bool take(Bark& out);

		bool empty() const {
			return list.empty();
		}

		size_t size() const {
			return list.size();
		}

		void clear() {
			list.clear();
		}

	private:
		struct Seen {
			uint64_t    speaker;
			std::string text;
			uint32_t    at_ms;
		};

		std::vector<Bark> list;
		std::vector<Seen> seen;
	};
}    // namespace Bark_filter
#endif
