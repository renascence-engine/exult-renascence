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
#ifndef VOICE_PACK_H
#define VOICE_PACK_H
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

/*
 *  Voice clip packs (docs/voice_pack.md, contract .agents/tasks/voice/pack-format.md, version 1).
 *  Pure code: text normalisation, the FNV-1a 64 key, the index, the lookup order, the folder
 *  search, and the gain and pan of a bark clip. No engine includes, no audio and no file access
 *  of its own (the caller passes a Voice_pack::Files), so voice_pack_test links it alone.
 */
namespace Voice_pack {
	// Distances in tiles (contract section 6). Constants, not config keys.
	constexpr double near_tiles = 4.0;      // Full gain up to here.
	constexpr double far_tiles  = 16.0;     // No clip beyond here; also the full pan.
	constexpr size_t max_barks  = 3;        // Clip barks playing at once.
	constexpr int    max_ms     = 60000;    // A clip is at most 60 s.

	// Step 1 to 4 of section 1. avatar_name may be empty. The text is UTF-8.
	std::string normalise(const std::string& utf8, const std::string& avatar_name);
	// FNV-1a 64 over the bytes, as 16 lower-case hex digits.
	std::string hash_hex(const std::string& normalised);
	// normalise() then hash_hex(); empty when nothing is left to say.
	std::string key_of(const std::string& utf8, const std::string& avatar_name);

	// Section 6. Gain 1 up to 4 tiles, 4/d to 16, 0 beyond (not heard).
	double distance(int dx, int dy);
	double bark_gain(double d);
	// p = clamp(dx / 16, -1, 1); equal power.
	void pan_gains(int dx, double& left, double& right);

	struct Entry {
		std::string hash;
		std::string speaker;    // n<N>, f<N> or -
		bool        bark = false;
		int         ms   = 0;
		std::string cast;
		std::string file;    // Relative to the pack folder, '/' separators, validated.
	};

	// Section 3. The index of one pack.
	class Index {
	public:
		// False when the header does not match what this player supports; why gets one line.
		bool parse(const std::string& tsv, std::string* why = nullptr);

		// Rows kept and rows skipped (malformed, or an unsafe file name).
		size_t size() const {
			return rows;
		}

		size_t skipped() const {
			return bad;
		}

		// Section 2. Order: n<npc>, f<face>, then "-". A speaker of 0 is skipped. A bark tries the
		// bark row of each speaker before its page row; a page takes either. usable() lets the caller
		// reject a row (its file is missing): the search goes on.
		const Entry* find(
				const std::string& hash, int npc, int face, bool bark,
				const std::function<bool(const Entry&)>& usable = nullptr) const;
		// The speakers tried, in order, for a (npc, face): "n12", "f3", "-".
		static std::vector<std::string> speakers(int npc, int face);

	private:
		std::unordered_map<std::string, Entry> map;    // hash, speaker, kind
		size_t                                 rows = 0;
		size_t                                 bad  = 0;
	};

	// File access the caller supplies (path is what Files gets, the folder joined with "/").
	struct Files {
		std::function<bool(const std::string&)>               exists;
		std::function<bool(const std::string&, std::string&)> read;
	};

	// Section 4: the first folder holding an index.tsv wins (packs are never merged). Empty: none.
	std::string choose_folder(const std::vector<std::string>& candidates, const Files& files);
	// The file name of a clip, "clips/10/<hash>.n1.ogg" ("any" for "-").
	std::string clip_name(const std::string& hash, const std::string& speaker);
}    // namespace Voice_pack
#endif
