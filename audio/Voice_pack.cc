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
#include "Voice_pack.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Voice_pack {
	namespace {
		bool is_digit(unsigned char c) {
			return c >= '0' && c <= '9';
		}

		// A letter or digit or apostrophe is part of a word. Bytes of a multi-byte character count as letters.
		bool word_char(unsigned char c) {
			return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || is_digit(c) || c == '\'' || c >= 0x80;
		}

		// Length of the whitespace character at s[i] (0: none). U+0009-000D, U+0020, U+0085, U+00A0.
		size_t space_len(const std::string& s, size_t i) {
			const unsigned char c = static_cast<unsigned char>(s[i]);
			if ((c >= 9 && c <= 13) || c == ' ') {
				return 1;
			}
			if (c == 0xC2 && i + 1 < s.size()) {
				const unsigned char d = static_cast<unsigned char>(s[i + 1]);
				if (d == 0x85 || d == 0xA0) {
					return 2;
				}
			}
			return 0;
		}

		std::string replace_name(const std::string& in, const std::string& name) {
			if (name.empty()) {
				return in;
			}
			std::string out;
			size_t      i = 0;
			while (i < in.size()) {
				const bool hit = in.compare(i, name.size(), name) == 0
								 && (i == 0 || !word_char(static_cast<unsigned char>(in[i - 1])))
								 && (i + name.size() >= in.size() || !word_char(static_cast<unsigned char>(in[i + name.size()])));
				if (hit) {
					out += "{avatar}";
					i += name.size();
				} else {
					out += in[i++];
				}
			}
			return out;
		}

		bool is_hex16(const std::string& s) {
			if (s.size() != 16) {
				return false;
			}
			return std::all_of(s.begin(), s.end(), [](char c) {
				return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
			});
		}

		bool speaker_ok(const std::string& s) {
			if (s == "-") {
				return true;
			}
			if (s.size() < 2 || (s[0] != 'n' && s[0] != 'f')) {
				return false;
			}
			return std::all_of(s.begin() + 1, s.end(), [](char c) {
				return is_digit(static_cast<unsigned char>(c));
			});
		}

		// The file stays inside the pack folder: relative, no "..", no backslash, no drive.
		bool file_ok(const std::string& f) {
			if (f.empty() || f[0] == '/' || f.find('\\') != std::string::npos || f.find(':') != std::string::npos) {
				return false;
			}
			size_t start = 0;
			while (start <= f.size()) {
				size_t end = f.find('/', start);
				if (end == std::string::npos) {
					end = f.size();
				}
				const std::string part = f.substr(start, end - start);
				if (part.empty() || part == "." || part == "..") {
					return false;
				}
				start = end + 1;
			}
			return true;
		}

		std::vector<std::string> split_tabs(const std::string& line) {
			std::vector<std::string> out;
			size_t                   start = 0;
			while (true) {
				const size_t t = line.find('\t', start);
				if (t == std::string::npos) {
					out.push_back(line.substr(start));
					return out;
				}
				out.push_back(line.substr(start, t - start));
				start = t + 1;
			}
		}

		std::string row_key(const std::string& hash, const std::string& speaker, bool bark) {
			return hash + ' ' + speaker + (bark ? " b" : " p");
		}
	}    // namespace

	std::string normalise(const std::string& utf8, const std::string& avatar_name) {
		std::string s = replace_name(utf8, avatar_name);
		std::replace(s.begin(), s.end(), '*', ' ');
		std::string out;
		bool        pending = false;
		for (size_t i = 0; i < s.size();) {
			const size_t n = space_len(s, i);
			if (n) {
				pending = !out.empty();    // Leading whitespace is dropped.
				i += n;
				continue;
			}
			if (pending) {
				out += ' ';
				pending = false;
			}
			out += s[i++];
		}
		return out;    // A trailing run stays pending, so it is trimmed.
	}

	std::string hash_hex(const std::string& normalised) {
		uint64_t h = 0xcbf29ce484222325ULL;
		for (const char c : normalised) {
			h ^= static_cast<unsigned char>(c);
			h *= 0x100000001b3ULL;
		}
		char buf[17];
		std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
		return buf;
	}

	std::string key_of(const std::string& utf8, const std::string& avatar_name) {
		const std::string n = normalise(utf8, avatar_name);
		return n.empty() ? std::string() : hash_hex(n);
	}

	double distance(int dx, int dy) {
		return std::sqrt(double(dx) * dx + double(dy) * dy);
	}

	double bark_gain(double d) {
		if (d <= near_tiles) {
			return 1.0;
		}
		return d <= far_tiles ? near_tiles / d : 0.0;
	}

	void pan_gains(int dx, double& left, double& right) {
		const double pi = 3.14159265358979323846;
		const double p  = std::clamp(double(dx) / far_tiles, -1.0, 1.0);
		left            = std::cos((p + 1.0) * pi / 4.0);
		right           = std::sin((p + 1.0) * pi / 4.0);
	}

	std::vector<std::string> Index::speakers(int npc, int face) {
		std::vector<std::string> out;
		if (npc > 0) {
			out.push_back("n" + std::to_string(npc));
		}
		if (face > 0) {
			out.push_back("f" + std::to_string(face));
		}
		out.push_back("-");
		return out;
	}

	bool Index::parse(const std::string& tsv, std::string* why) {
		map.clear();
		rows = bad = 0;
		auto fail  = [&](const std::string& m) {
            if (why) {
                *why = m;
            }
            return false;
		};
		size_t pos  = 0;
		bool   head = false;
		bool   cols = false;
		while (pos <= tsv.size()) {
			size_t end = tsv.find('\n', pos);
			if (end == std::string::npos) {
				end = tsv.size();
			}
			std::string line = tsv.substr(pos, end - pos);
			pos              = end + 1;
			if (!line.empty() && line.back() == '\r') {
				line.pop_back();
			}
			if (!head) {
				// "# sir-voice-pack 1 game=si lang=en hash=fnv1a64 norm=1 audio=ogg-mono-22050"
				if (line.compare(0, 2, "# ") != 0) {
					return fail("no header line");
				}
				std::vector<std::string> tok;
				size_t                   a = 2;
				while (a < line.size()) {
					size_t b = line.find(' ', a);
					if (b == std::string::npos) {
						b = line.size();
					}
					if (b > a) {
						tok.push_back(line.substr(a, b - a));
					}
					a = b + 1;
				}
				if (tok.size() < 2 || tok[0] != "sir-voice-pack" || tok[1] != "1") {
					return fail("not a sir-voice-pack 1 index");
				}
				bool hash_ok = false, norm_ok = false, audio_ok = false;
				for (size_t k = 2; k < tok.size(); k++) {
					hash_ok  = hash_ok || tok[k] == "hash=fnv1a64";
					norm_ok  = norm_ok || tok[k] == "norm=1";
					audio_ok = audio_ok || tok[k] == "audio=ogg-mono-22050";
				}
				if (!hash_ok || !norm_ok || !audio_ok) {
					return fail("header: hash, norm or audio not supported");
				}
				head = true;
				continue;
			}
			if (line.empty() || line[0] == '#') {
				continue;
			}
			if (!cols) {    // The column header line.
				cols = true;
				if (line.compare(0, 5, "hash\t") == 0) {
					continue;
				}
			}
			const std::vector<std::string> f = split_tabs(line);
			Entry                          e;
			const bool ok = f.size() == 6 && is_hex16(f[0]) && speaker_ok(f[1]) && (f[2] == "page" || f[2] == "bark")
							&& !f[3].empty()
							&& std::all_of(
									f[3].begin(), f[3].end(),
									[](char c) {
										return is_digit(static_cast<unsigned char>(c));
									})
							&& f[3].size() < 9 && file_ok(f[5]);
			if (!ok) {
				bad++;
				continue;
			}
			e.hash                                  = f[0];
			e.speaker                               = f[1];
			e.bark                                  = f[2] == "bark";
			e.ms                                    = std::stoi(f[3]);
			e.cast                                  = f[4];
			e.file                                  = f[5];
			map[row_key(e.hash, e.speaker, e.bark)] = e;
			rows++;
		}
		if (!head) {
			return fail("empty index");
		}
		return true;
	}

	const Entry* Index::find(
			const std::string& hash, int npc, int face, bool bark, const std::function<bool(const Entry&)>& usable) const {
		for (const std::string& sp : speakers(npc, face)) {
			for (const bool want_bark : {bark, !bark}) {
				const auto it = map.find(row_key(hash, sp, want_bark));
				if (it != map.end() && (!usable || usable(it->second))) {
					return &it->second;
				}
			}
		}
		return nullptr;
	}

	std::string choose_folder(const std::vector<std::string>& candidates, const Files& files) {
		for (const std::string& c : candidates) {
			if (!c.empty() && files.exists && files.exists(c + "/index.tsv")) {
				return c;
			}
		}
		return std::string();
	}

	std::string clip_name(const std::string& hash, const std::string& speaker) {
		return "clips/" + hash.substr(0, 2) + "/" + hash + "." + (speaker == "-" ? std::string("any") : speaker) + ".ogg";
	}
}    // namespace Voice_pack
