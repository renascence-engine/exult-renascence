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
#include "Speech.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>

Speech_backend::~Speech_backend() = default;

#if !defined(_WIN32) && !defined(__APPLE__)
// The platform voice is speech_mac.mm (macOS) and speech_win.cc (Windows);
// elsewhere there is none and speech-dispatcher is the way in.
std::unique_ptr<Speech_backend> Make_system_speech_backend() {
	return nullptr;
}
#endif

namespace {
	void put_utf8(std::string& out, uint32_t cp) {
		if (cp < 0x80) {
			out += char(cp);
		} else if (cp < 0x800) {
			out += char(0xC0 | (cp >> 6));
			out += char(0x80 | (cp & 0x3F));
		} else if (cp < 0x10000) {
			out += char(0xE0 | (cp >> 12));
			out += char(0x80 | ((cp >> 6) & 0x3F));
			out += char(0x80 | (cp & 0x3F));
		} else {
			out += char(0xF0 | (cp >> 18));
			out += char(0x80 | ((cp >> 12) & 0x3F));
			out += char(0x80 | ((cp >> 6) & 0x3F));
			out += char(0x80 | (cp & 0x3F));
		}
	}

	// Decode one code point at text[i]. Returns its length in bytes, or 0
	// when the bytes there are not valid UTF-8 (overlong forms, surrogates
	// and values above U+10FFFF are invalid).
	size_t decode_utf8(const std::string& text, size_t i, uint32_t& cp) {
		const auto b0 = static_cast<unsigned char>(text[i]);
		size_t     len;
		uint32_t   min;
		if (b0 < 0x80) {
			cp = b0;
			return 1;
		} else if ((b0 & 0xE0) == 0xC0) {
			len = 2;
			cp  = b0 & 0x1F;
			min = 0x80;
		} else if ((b0 & 0xF0) == 0xE0) {
			len = 3;
			cp  = b0 & 0x0F;
			min = 0x800;
		} else if ((b0 & 0xF8) == 0xF0) {
			len = 4;
			cp  = b0 & 0x07;
			min = 0x10000;
		} else {
			return 0;
		}
		if (i + len > text.size()) {
			return 0;
		}
		for (size_t k = 1; k < len; k++) {
			const auto b = static_cast<unsigned char>(text[i + k]);
			if ((b & 0xC0) != 0x80) {
				return 0;
			}
			cp = (cp << 6) | (b & 0x3F);
		}
		if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
			return 0;
		}
		return len;
	}

	bool is_space_cp(uint32_t cp) {
		return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '~' || cp == 0xA0;
	}

	bool has_speakable(const std::string& s) {
		for (size_t i = 0; i < s.size();) {
			uint32_t     cp;
			const size_t n = decode_utf8(s, i, cp);
			if (n == 0) {
				i++;
				continue;
			}
			if (cp >= 0x80 || std::isalnum(int(cp))) {
				return true;
			}
			i += n;
		}
		return false;
	}

	// Replace "<avatar>" (any case) with the name.
	std::string substitute_avatar(const std::string& text, const std::string& name) {
		constexpr static char tag[] = "<avatar>";
		constexpr size_t      tlen  = sizeof(tag) - 1;
		std::string           out;
		out.reserve(text.size());
		for (size_t i = 0; i < text.size();) {
			if (text[i] == '<' && i + tlen <= text.size()) {
				bool same = true;
				for (size_t k = 0; k < tlen && same; k++) {
					same = std::tolower(static_cast<unsigned char>(text[i + k])) == tag[k];
				}
				if (same) {
					out += name;
					i += tlen;
					continue;
				}
			}
			out += text[i++];
		}
		return out;
	}
}    // namespace

bool Speech_text::is_rune(uint32_t cp) {
	return (cp >= 0x16A0 && cp <= 0x16FF) || (cp >= 0xE000 && cp <= 0xF8FF);
}

std::string Speech_text::clean(const std::string& game_text, const Options& opt) {
	if (opt.rune_font) {
		return std::string();
	}
	const std::string text = substitute_avatar(game_text, opt.avatar_name);
	std::string       out;
	out.reserve(std::min(text.size(), opt.max_bytes) + 8);
	bool pending_space = false;
	bool word_space    = false;    // After an ellipsis: a space before the next word.
	bool line_break    = false;    // A line break or '~' since the last character.
	bool upper_next    = false;
	auto emit_space    = [&] {
        pending_space = !out.empty();
	};
	// A sentence pause: a full stop unless the text already ends a clause.
	auto pause = [&] {
		size_t k = out.size();
		while (k > 0 && (out[k - 1] == '"' || out[k - 1] == '\'' || out[k - 1] == ')')) {
			k--;
		}
		if (k > 0 && std::strchr(".!?,;:", out[k - 1]) == nullptr) {
			out += '.';
		}
	};
	auto emit = [&](uint32_t cp) {
		const bool word = cp >= 0x80 || std::isalnum(int(cp));
		if (line_break && !out.empty() && word) {
			if (opt.structured) {    // The builder decides how long: a paragraph or a short pause.
				while (!out.empty() && out.back() == ' ') {
					out.pop_back();
				}
				out += '\n';
				pending_space = false;
			} else {
				pause();
			}
		}
		line_break = false;
		if (pending_space || (word_space && word)) {
			out += ' ';
		}
		pending_space = false;
		word_space    = false;
		if (upper_next) {
			if (cp < 0x80) {
				cp = uint32_t(std::toupper(int(cp)));
			}
			upper_next = false;
		}
		put_utf8(out, cp);
	};
	for (size_t i = 0; i < text.size() && out.size() < opt.max_bytes;) {
		uint32_t    cp;
		size_t      n = decode_utf8(text, i, cp);
		const auto  b = static_cast<unsigned char>(text[i]);
		std::string mapped;
		if (n == 0) {    // A game font byte.
			n = 1;
			if (opt.byte_to_utf8) {
				mapped = opt.byte_to_utf8(b);
			} else {
				put_utf8(mapped, b);
			}
			// Take the first code point of the mapping.
			size_t m = decode_utf8(mapped, 0, cp);
			if (mapped.empty() || m == 0) {
				cp = b;
			}
		}
		i += n;
		if (cp == 0 || (cp < 0x20 && !is_space_cp(cp))) {
			continue;
		}
		if (cp == '*' || cp == '\r') {    // Click marker; carriage return.
			continue;
		}
		if (cp == '^') {    // Upper-case the next letter.
			upper_next = true;
			continue;
		}
		if (cp == '@') {
			cp = '"';
		}
		if (cp == '\n' || cp == '~') {
			line_break = true;
		}
		if (is_space_cp(cp)) {
			emit_space();
			continue;
		}
		// An ellipsis ("..." or U+2026) is a sentence pause.
		size_t dots = 0;
		while (cp == '.' && i + dots < text.size() && text[i + dots] == '.') {
			dots++;
		}
		if (cp == 0x2026 || dots >= 2) {
			i += dots;
			while (!out.empty() && out.back() == ' ') {
				out.pop_back();
			}
			pending_space = false;
			line_break    = false;
			if (opt.structured) {
				if (!out.empty()) {
					put_utf8(out, 0x2026);
				}
				pending_space = !out.empty();
			} else {
				pause();
				word_space = !out.empty();
			}
			continue;
		}
		if (is_rune(cp) || (cp >= 0x80 && cp < 0xA0)) {    // Runes, C1 controls.
			continue;
		}
		emit(cp);
	}
	if (out.size() >= opt.max_bytes) {    // Cut at a space.
		const size_t sp = out.find_last_of(' ');
		if (sp != std::string::npos && sp > 0) {
			out.resize(sp);
		} else {
			// No space: back up to a code point boundary.
			while (!out.empty() && (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80) {
				out.pop_back();
			}
			if (!out.empty() && static_cast<unsigned char>(out.back()) >= 0xC0) {
				out.pop_back();
			}
		}
	}
	while (!out.empty() && out.back() == ' ') {
		out.pop_back();
	}
	if (!has_speakable(out)) {
		return std::string();
	}
	return opt.pronounce && !opt.structured ? opt.pronounce->apply(out, opt.mark_phonemes) : out;
}

/*
 *  Spoken forms.
 */

namespace {
	bool word_byte(unsigned char c) {
		return c >= 0x80 || std::isalnum(c);
	}

	std::string lower_ascii(std::string s) {
		for (char& c : s) {
			c = char(std::tolower(static_cast<unsigned char>(c)));
		}
		return s;
	}

	std::string trim(const std::string& s) {
		const size_t b = s.find_first_not_of(" \t\r\n");
		if (b == std::string::npos) {
			return std::string();
		}
		return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
	}
}    // namespace

namespace {
	// An ellipsis, en dash or em dash (UTF-8) at k: they split words.
	bool is_pause_mark(const std::string& t, size_t k) {
		return k + 2 < t.size() && t[k] == '\xE2' && t[k + 1] == '\x80'
			   && (t[k + 2] == '\xA6' || t[k + 2] == '\x93' || t[k + 2] == '\x94');
	}

	// The end of the word that starts at i: letters and digits, an apostrophe
	// inside the word ("o'er") and one in front of it ("'tis").
	size_t word_end(const std::string& t, size_t i) {
		size_t j = i;
		if (t[j] == '\'') {
			j++;
		}
		while (j < t.size()) {
			if (is_pause_mark(t, j)) {
				break;
			} else if (word_byte(static_cast<unsigned char>(t[j]))) {
				j++;
			} else if (
					t[j] == '\'' && j > i && word_byte(static_cast<unsigned char>(t[j - 1])) && j + 1 < t.size()
					&& word_byte(static_cast<unsigned char>(t[j + 1]))) {
				j++;
			} else {
				break;
			}
		}
		return j;
	}

	// "'Twas" said as "It was": the capital of the written word goes on the spoken form.
	std::string with_case(const std::string& written, std::string spoken) {
		for (const char c : written) {
			if (std::isalpha(static_cast<unsigned char>(c))) {
				if (std::isupper(static_cast<unsigned char>(c)) && !spoken.empty()
					&& std::islower(static_cast<unsigned char>(spoken[0]))) {
					spoken[0] = char(std::toupper(static_cast<unsigned char>(spoken[0])));
				}
				break;
			}
		}
		return spoken;
	}

}    // namespace

size_t Speech_text::Pronounce::parse(const std::string& file_text) {
	size_t count = 0;
	size_t start = 0;
	while (start < file_text.size()) {
		size_t end = file_text.find('\n', start);
		if (end == std::string::npos) {
			end = file_text.size();
		}
		std::string line  = file_text.substr(start, end - start);
		start             = end + 1;
		const size_t hash = line.find('#');
		if (hash != std::string::npos) {
			line.resize(hash);
		}
		const size_t eq = line.find('=');
		if (eq == std::string::npos) {
			continue;
		}
		const std::string word   = lower_ascii(trim(line.substr(0, eq)));
		const std::string spoken = trim(line.substr(eq + 1));
		if (word.empty() || spoken.empty()) {
			continue;
		}
		bool one_word = true;
		for (size_t k = 0; k < word.size(); k++) {
			const auto c = static_cast<unsigned char>(word[k]);
			one_word     = one_word && (word_byte(c) || c == '\'' || (c == '.' && k + 1 == word.size() && k > 0));
		}
		if (!one_word) {
			continue;
		}
		Entry e;
		if (lower_ascii(spoken.substr(0, 4)) == "ipa:") {
			const size_t bar = spoken.find('|');
			e.ipa            = trim(spoken.substr(4, bar == std::string::npos ? std::string::npos : bar - 4));
			if (e.ipa.size() >= 2 && e.ipa.front() == '/' && e.ipa.back() == '/') {    // "/phonemes/" as in a dictionary.
				e.ipa = trim(e.ipa.substr(1, e.ipa.size() - 2));
			}
			e.respelling     = bar == std::string::npos ? std::string() : trim(spoken.substr(bar + 1));
			if (e.ipa.empty() && e.respelling.empty()) {
				continue;
			}
			if (e.respelling.empty()) {
				e.respelling = word;    // The word as written, when the voice cannot take IPA.
			}
		} else {
			e.respelling = spoken;
		}
		words[word] = std::move(e);
		count++;
	}
	return count;
}

const Speech_text::Pronounce::Entry* Speech_text::Pronounce::find(const std::string& lower_word) const {
	const auto it = words.find(lower_word);
	return it == words.end() ? nullptr : &it->second;
}

const Speech_text::Pronounce::Entry* Speech_text::Pronounce::find_word(const std::string& word, size_t& lead, size_t& tail) const {
	lead = tail   = 0;
	std::string w = lower_ascii(word);
	if (const Entry* e = find(w)) {
		return e;
	}
	if (w.size() > 2 && w.compare(w.size() - 2, 2, "'s") == 0) {
		tail = 2;
		w.resize(w.size() - 2);
	}
	if (w.size() > 1 && w[0] == '\'') {
		lead = 1;
		w.erase(0, 1);
	}
	const Entry* e = (lead || tail) ? find(w) : nullptr;
	if (!e) {
		lead = tail = 0;
	}
	return e;
}
std::string Speech_text::Pronounce::apply(const std::string& text, bool mark_phonemes) const {
	if (words.empty()) {
		return text;
	}
	auto is_word = [&](size_t at) {
		return at < text.size() && word_byte(static_cast<unsigned char>(text[at]));
	};
	std::string out;
	out.reserve(text.size());
	for (size_t i = 0; i < text.size();) {
		// A word: letters and digits, with apostrophes between them; a leading apostrophe belongs to it
		// when it is not closing a quote.
		const bool lead_apostrophe = text[i] == '\'' && is_word(i + 1) && (i == 0 || !is_word(i - 1));
		if (!is_word(i) && !lead_apostrophe) {
			out += text[i++];
			continue;
		}
		size_t j = lead_apostrophe ? i + 1 : i;
		while (j < text.size() && (is_word(j) || (text[j] == '\'' && is_word(j + 1)))) {
			j++;
		}
		const std::string key = lower_ascii(text.substr(i, j - i));
		std::string       head;    // An apostrophe in front that is not part of the entry.
		std::string       tail;    // A possessive 's after the entry.
		size_t            end   = j;
		const Entry*      entry = nullptr;
		auto              look  = [&](const std::string& k) -> const Entry* {
            // An abbreviation entry ("dr.") takes the full stop that follows the word.
            if (end < text.size() && text[end] == '.') {
                if (const Entry* e = find(k + ".")) {
                    end++;
                    return e;
                }
            }
            return find(k);
		};
		auto possessive = [&](const std::string& k) {
			return k.size() > 2 && k.compare(k.size() - 2, 2, "'s") == 0;
		};
		entry = look(key);
		if (!entry && possessive(key)) {
			if ((entry = look(key.substr(0, key.size() - 2))) != nullptr) {
				tail = "'s";
			}
		}
		if (!entry && lead_apostrophe) {
			const std::string bare = key.substr(1);
			if ((entry = look(bare)) != nullptr) {
				head = "'";
			} else if (possessive(bare) && (entry = look(bare.substr(0, bare.size() - 2))) != nullptr) {
				head = "'";
				tail = "'s";
			}
		}
		if (!entry) {
			out.append(text, i, j - i);
			i = j;
			continue;
		}
		// An entry with IPA and no respelling of its own leaves the word as written for a voice that cannot take IPA.
		const std::string written = text.substr(i + head.size(), (j - i) - head.size() - tail.size());
		const std::string spoken
				= !entry->ipa.empty() && lower_ascii(entry->respelling) == lower_ascii(written) ? written : entry->respelling;
		out += head;
		if (mark_phonemes && !entry->ipa.empty() && tail.empty()) {
			out += '\x01';
			out += entry->ipa;
			out += '\x02';
			out += spoken;
			out += '\x03';
		} else {
			out += spoken + tail;
		}
		i = end;
	}
	return out;
}

/*
 *  Phoneme marks, SSML and sentences.
 */
std::string Speech_text::plain(const std::string& marked) {
	std::string out;
	out.reserve(marked.size());
	bool in_ipa = false;
	for (const char c : marked) {
		if (c == '\x01') {
			in_ipa = true;
		} else if (c == '\x02') {
			in_ipa = false;
		} else if (c != '\x03' && !in_ipa) {
			out += c;
		}
	}
	return out;
}

bool Speech_text::has_phonemes(const std::string& marked) {
	return marked.find('\x01') != std::string::npos;
}

namespace {
	void xml_escape_into(std::string& out, const char c) {
		switch (c) {
		case '&':
			out += "&amp;";
			break;
		case '<':
			out += "&lt;";
			break;
		case '>':
			out += "&gt;";
			break;
		case '"':
			out += "&quot;";
			break;
		case '\'':
			out += "&apos;";
			break;
		default:
			out += c;
		}
	}
}    // namespace

namespace {
	// The opening <prosody> of a voice's own pitch and rate factors (1 = unchanged), or nothing.
	// Calibrated by ear and by measuring the pitch and length of macOS 26 Premium renders (Lee, en-AU):
	// a percentage in <prosody> moves the pitch about two thirds as far as the factor and the rate half as far.
	// AVSpeech ignores the utterance's own pitch and rate once the utterance is made from SSML.
	std::string prosody_open(float pitch, float rate) {
		if (std::fabs(pitch - 1.0f) <= 0.005f && std::fabs(rate - 1.0f) <= 0.005f) {
			return std::string();
		}
		const int pitch_pct = std::clamp(int(std::lround((pitch - 1.0f) * 150.0f)), -50, 100);
		const int rate_pct  = std::clamp(int(std::lround(100.0f + (rate - 1.0f) * 200.0f)), 40, 250);
		return "<prosody pitch=\"" + std::string(pitch_pct >= 0 ? "+" : "") + std::to_string(pitch_pct) + "%\" rate=\""
			   + std::to_string(rate_pct) + "%\">";
	}
}    // namespace

std::string Speech_text::ssml(const std::string& marked, const std::string& language, float pitch, float rate) {
	std::string out = "<speak version=\"1.0\" xmlns=\"http://www.w3.org/2001/10/synthesis\"";
	if (!language.empty()) {
		out += " xml:lang=\"";
		for (const char c : language) {
			xml_escape_into(out, c);
		}
		out += '"';
	}
	out += '>';
	const std::string prosody = prosody_open(pitch, rate);
	out += prosody;
	bool in_ipa = false;
	for (const char c : marked) {
		if (c == '\x01') {
			out += "<phoneme alphabet=\"ipa\" ph=\"";
			in_ipa = true;
		} else if (c == '\x02') {
			out += "\">";
			in_ipa = false;
		} else if (c == '\x03') {
			out += "</phoneme>";
		} else {
			(void)in_ipa;
			xml_escape_into(out, c);
		}
	}
	if (!prosody.empty()) {
		out += "</prosody>";
	}
	out += "</speak>";
	return out;
}

std::vector<std::string> Speech_text::split_sentences(const std::string& marked) {
	std::vector<std::string> parts;
	size_t                   begin  = 0;
	bool                     in_ipa = false;
	for (size_t i = 0; i < marked.size(); i++) {
		const char c = marked[i];
		if (c == '\x01') {
			in_ipa = true;
		} else if (c == '\x02') {
			in_ipa = false;
		}
		if (in_ipa || (c != '.' && c != '!' && c != '?')) {
			continue;
		}
		size_t end = i + 1;
		while (end < marked.size() && (marked[end] == '.' || marked[end] == '!' || marked[end] == '?')) {
			end++;
		}
		if (c == '.' && end == i + 1) {    // A title or abbreviation ("Mr.") does not end a sentence.
			size_t w = i;
			while (w > begin && std::isalpha(static_cast<unsigned char>(marked[w - 1]))) {
				w--;
			}
			const std::string        word            = lower_ascii(marked.substr(w, i - w));
			static const char* const abbreviations[] = {"mr", "mrs", "ms", "dr", "st", "sr", "jr", "lt", "vs", "etc"};
			if (std::any_of(std::begin(abbreviations), std::end(abbreviations), [&](const char* a) {
					return word == a;
				})) {
				continue;
			}
		}
		while (end < marked.size() && (marked[end] == '"' || marked[end] == '\'' || marked[end] == ')')) {
			end++;
		}
		size_t after = end;
		while (after < marked.size() && marked[after] == ' ') {
			after++;
		}
		const bool at_end = after >= marked.size();
		if (!at_end && (after == end || std::islower(static_cast<unsigned char>(marked[after])))) {
			i = end - 1;
			continue;    // Not followed by a space, or by a lower case letter: the sentence goes on.
		}
		parts.push_back(marked.substr(begin, end - begin));
		begin = after;
		i     = after > 0 ? after - 1 : 0;
	}
	if (begin < marked.size()) {
		parts.push_back(marked.substr(begin));
	}
	// A piece with nothing to say (a lone quote mark) belongs to the one before it.
	std::vector<std::string> out;
	for (auto& part : parts) {
		if (!out.empty() && !has_speakable(plain(part))) {
			out.back() += ' ' + part;
		} else {
			out.push_back(std::move(part));
		}
	}
	return out;
}

/*
 *  Pacing.
 */
namespace {
	constexpr int silent_level = 100;    // |sample| below this is silence (the voices write exact zeros).

	bool frame_silent(const Speech_pcm& pcm, size_t frame) {
		for (int c = 0; c < pcm.channels; c++) {
			const int v = pcm.samples[frame * size_t(pcm.channels) + size_t(c)];
			if (v >= silent_level || v <= -silent_level) {
				return false;
			}
		}
		return true;
	}

	size_t ms_to_frames(const Speech_pcm& pcm, int ms) {
		return size_t(std::max(ms, 0)) * size_t(std::max(pcm.rate, 1)) / 1000;
	}
}    // namespace

Speech_pcm Speech_shape_sentence(const Speech_pcm& pcm, const Speech_pacing& pacing) {
	Speech_pcm out;
	out.rate            = pcm.rate;
	out.channels        = pcm.channels;
	const size_t frames = pcm.frames();
	size_t       first  = 0;
	while (first < frames && frame_silent(pcm, first)) {
		first++;
	}
	if (first == frames) {
		return out;    // Nothing but silence.
	}
	size_t last = frames;    // One past the last sound.
	while (last > first && frame_silent(pcm, last - 1)) {
		last--;
	}
	const size_t min_run  = ms_to_frames(pcm, pacing.clause_min_ms);
	const size_t keep_run = ms_to_frames(pcm, pacing.clause_pause_ms);
	const size_t ch       = size_t(pcm.channels);
	out.samples.reserve((last - first) * ch);
	size_t f = first;
	while (f < last) {
		if (!frame_silent(pcm, f)) {
			out.samples.insert(out.samples.end(), pcm.samples.begin() + long(f * ch), pcm.samples.begin() + long((f + 1) * ch));
			f++;
			continue;
		}
		size_t run_end = f;
		while (run_end < last && frame_silent(pcm, run_end)) {
			run_end++;
		}
		const size_t run  = run_end - f;
		const size_t keep = run >= min_run ? std::min(run, keep_run) : run;
		out.samples.insert(out.samples.end(), keep * ch, int16_t(0));
		f = run_end;
	}
	return out;
}

void Speech_append_silence(Speech_pcm& line, int ms) {
	if (line.samples.empty()) {
		return;
	}
	line.samples.insert(line.samples.end(), ms_to_frames(line, ms) * size_t(line.channels), int16_t(0));
}

void Speech_append_sentence(Speech_pcm& line, const Speech_pcm& sentence, const Speech_pacing& pacing) {
	if (sentence.samples.empty()) {
		return;
	}
	if (line.samples.empty()) {
		line = sentence;
		return;
	}
	if (line.rate != sentence.rate || line.channels != sentence.channels) {
		return;    // A voice that changes format in the middle of a line: keep what we have.
	}
	Speech_append_silence(line, pacing.sentence_pause_ms);
	line.samples.insert(line.samples.end(), sentence.samples.begin(), sentence.samples.end());
}

void Speech_renderer::start(
		Speech_backend& backend, const std::string& marked_text, const Speech_request& request, const Speech_pacing& pacing,
		const std::string& language) {
	const std::lock_guard<std::recursive_mutex> lock(mutex);
	req     = request;
	pace    = pacing;
	lang    = language;
	ssml_ok = backend.supports_ssml();
	line    = Speech_pcm();
	any     = false;
	next    = 0;
	sentences.clear();
	shaped = pacing.smooth && backend.cheap_restart();
	if (shaped) {
		sentences = Speech_text::split_sentences(marked_text);
	}
	if (sentences.empty()) {
		sentences.push_back(marked_text);
	}
	running = true;
	ask(backend);
}

void Speech_renderer::ask(Speech_backend& backend) {
	const std::string& piece = sentences[next++];
	Speech_request     r     = req;
	if (shaped || r.ssml.empty()) {    // A whole line may bring its own SSML (Tts, pacing off); a sentence is built here.
		r.ssml.clear();
		if (ssml_ok && Speech_text::has_phonemes(piece)) {
			r.ssml = Speech_text::ssml(piece, lang, req.pitch, req.rate);
		}
	}
	backend.speak(Speech_text::plain(piece), r);
}

bool Speech_renderer::on_done(uint64_t generation, const Speech_pcm& pcm, bool ok, Speech_backend& backend, Speech_pcm& out) {
	const std::lock_guard<std::recursive_mutex> lock(mutex);
	if (!running || generation != req.generation) {
		return false;
	}
	if (ok && !pcm.samples.empty()) {
		any = true;
		if (shaped) {
			Speech_append_sentence(line, Speech_shape_sentence(pcm, pace), pace);
		} else {
			line = pcm;    // A whole line is left as the voice made it.
		}
	}
	if (next < sentences.size()) {
		ask(backend);
		return false;
	}
	running = false;
	out     = any ? std::move(line) : Speech_pcm();
	line    = Speech_pcm();
	return true;
}

void Speech_renderer::cancel() {
	const std::lock_guard<std::recursive_mutex> lock(mutex);
	running = false;
}

bool Speech_renderer::active() const {
	const std::lock_guard<std::recursive_mutex> lock(mutex);
	return running;
}

Speech_voice_choice Speech_voice_for(
		Speech_kind kind, const std::vector<Speech_voice>& voices, const std::string& language, const std::string& voice_used,
		const std::string& avatar_voice_id, bool avatar_female) {
	Speech_voice_choice c;
	c.voice_id = voice_used;
	if (kind != Speech_kind::avatar) {
		return c;
	}
	if (!avatar_voice_id.empty() && avatar_voice_id != "auto") {
		c.voice_id = avatar_voice_id;
		return c;
	}
	const int pick = Speech_pick_avatar_voice(voices, language, voice_used, avatar_female);
	if (pick >= 0) {
		c.voice_id = voices[size_t(pick)].id;
	} else {
		c.pitch = avatar_female ? 1.2f : 0.85f;    // Only one voice installed: tell the two apart by pitch.
	}
	return c;
}

/*
 *  Voice choice.
 */

const char* Speech_quality_name(int quality) {
	return quality >= 2 ? "Premium" : quality == 1 ? "Enhanced" : "Standard";
}

static int pick_voice(
		const std::vector<Speech_voice>& voices, const std::string& language, const std::string& avoid_id, int want_gender) {
	const std::string lang       = lower_ascii(language.empty() ? std::string("en") : language.substr(0, language.find('-')));
	int               best       = -1;
	int               best_score = -1;
	for (size_t i = 0; i < voices.size(); i++) {
		const Speech_voice& v  = voices[i];
		const std::string   vl = lower_ascii(v.language);
		if ((!avoid_id.empty() && v.id == avoid_id) || v.novelty || vl.compare(0, lang.size(), lang) != 0
			|| (vl.size() > lang.size() && vl[lang.size()] != '-' && vl[lang.size()] != '_')) {
			continue;
		}
		const std::string region = vl.size() > lang.size() + 1 ? vl.substr(lang.size() + 1) : std::string();
		int               rank   = 0;
		if (lang == "en") {
			rank = region == "gb" ? 3 : region == "au" ? 2 : region == "us" ? 1 : 0;
		} else if (region == lang) {
			rank = 3;
		}
		const int match = want_gender == 0 ? 0 : v.gender == want_gender ? 200 : v.gender == 0 ? 100 : 0;
		const int score = match + v.quality * 10 + rank;
		if (score > best_score) {
			best_score = score;
			best       = int(i);
		}
	}
	return best;
}

int Speech_pick_voice(const std::vector<Speech_voice>& voices, const std::string& language) {
	return pick_voice(voices, language, std::string(), 0);
}

int Speech_pick_avatar_voice(
		const std::vector<Speech_voice>& voices, const std::string& language, const std::string& avoid_id, bool female) {
	return pick_voice(voices, language, avoid_id, female ? 2 : 1);
}

std::string Speech_text::clean_name(const std::string& label, const Options& opt) {
	Options o       = opt;
	o.max_bytes     = 256;
	o.mark_phonemes = false;
	return clean(label, o);
}

void Speech_queue::set_speaker_names(bool on) {
	const std::lock_guard<std::mutex> lock(mutex);
	names = on;
}

bool Speech_queue::submit(const std::string& text, Speech_kind kind, const std::string& speaker, Line& out) {
	if (text.empty()) {
		return false;
	}
	const std::lock_guard<std::mutex> lock(mutex);
	out         = Line();
	out.kind    = kind;
	out.speaker = speaker;
	out.text    = text;
	if (names && !speaker.empty() && kind == Speech_kind::conversation && (!spoke_speaker || speaker != last_speaker)) {
		out.text = speaker + ". " + text;
	}
	if (kind == Speech_kind::conversation) {
		last_speaker  = speaker;
		spoke_speaker = !speaker.empty();
	}
	out.generation = ++gen;
	live           = true;
	last_line      = out;
	has_last       = true;
	return true;
}

uint64_t Speech_queue::stop() {
	const std::lock_guard<std::mutex> lock(mutex);
	live = false;
	return ++gen;
}

void Speech_queue::reset() {
	const std::lock_guard<std::mutex> lock(mutex);
	live = false;
	++gen;
	has_last = false;
	last_speaker.clear();
	spoke_speaker = false;
}

bool Speech_queue::is_current(uint64_t generation) const {
	const std::lock_guard<std::mutex> lock(mutex);
	return live && generation == gen;
}

uint64_t Speech_queue::current() const {
	const std::lock_guard<std::mutex> lock(mutex);
	return gen;
}

bool Speech_queue::active() const {
	const std::lock_guard<std::mutex> lock(mutex);
	return live;
}

bool Speech_queue::last(Line& out) const {
	const std::lock_guard<std::mutex> lock(mutex);
	if (!has_last) {
		return false;
	}
	out = last_line;
	return true;
}

bool Speech_from_wav(const std::vector<uint8_t>& wav, Speech_pcm& pcm) {
	auto get32 = [&](size_t at) {
		return uint32_t(wav[at]) | (uint32_t(wav[at + 1]) << 8) | (uint32_t(wav[at + 2]) << 16) | (uint32_t(wav[at + 3]) << 24);
	};
	auto get16 = [&](size_t at) {
		return uint16_t(wav[at] | (wav[at + 1] << 8));
	};
	if (wav.size() < 12 || std::memcmp(wav.data(), "RIFF", 4) != 0 || std::memcmp(wav.data() + 8, "WAVE", 4) != 0) {
		return false;
	}
	int    channels = 0;
	int    rate     = 0;
	size_t at       = 12;
	while (at + 8 <= wav.size()) {
		const uint32_t len  = get32(at + 4);
		const size_t   body = at + 8;
		// A streamed WAV (Piper to a pipe) may give 0 or 0xFFFFFFFF as the data length.
		const size_t avail = wav.size() - body;
		const size_t size  = std::min<size_t>(len, avail);
		if (std::memcmp(&wav[at], "fmt ", 4) == 0 && size >= 16) {
			if (get16(body) != 1 || get16(body + 14) != 16) {
				return false;    // Only 16-bit PCM.
			}
			channels = get16(body + 2);
			rate     = int(get32(body + 4));
		} else if (std::memcmp(&wav[at], "data", 4) == 0) {
			if (channels < 1 || channels > 2 || rate < 1) {
				return false;
			}
			const size_t bytes = (len == 0 || len == 0xFFFFFFFFu) ? avail : size;
			pcm.channels       = channels;
			pcm.rate           = rate;
			pcm.samples.resize(bytes / 2);
			for (size_t k = 0; k < pcm.samples.size(); k++) {
				pcm.samples[k] = int16_t(get16(body + 2 * k));
			}
			return true;
		}
		at = body + size + (size & 1);
	}
	return false;
}

std::vector<uint8_t> Speech_to_wav(const Speech_pcm& pcm) {
	std::vector<uint8_t> wav;
	if (pcm.samples.empty() || pcm.channels < 1 || pcm.rate < 1) {
		return wav;
	}
	const uint32_t data_len = uint32_t(pcm.samples.size() * 2);
	wav.resize(44 + data_len);
	auto put32 = [&](size_t at, uint32_t v) {
		for (int k = 0; k < 4; k++) {
			wav[at + size_t(k)] = uint8_t(v >> (8 * k));
		}
	};
	auto put16 = [&](size_t at, uint16_t v) {
		wav[at]     = uint8_t(v);
		wav[at + 1] = uint8_t(v >> 8);
	};
	std::memcpy(&wav[0], "RIFF", 4);
	put32(4, 36 + data_len);
	std::memcpy(&wav[8], "WAVEfmt ", 8);
	put32(16, 16);
	put16(20, 1);    // PCM.
	put16(22, uint16_t(pcm.channels));
	put32(24, uint32_t(pcm.rate));
	put32(28, uint32_t(pcm.rate * pcm.channels * 2));
	put16(32, uint16_t(pcm.channels * 2));
	put16(34, 16);
	std::memcpy(&wav[36], "data", 4);
	put32(40, data_len);
	for (size_t k = 0; k < pcm.samples.size(); k++) {    // Little endian whatever the host.
		const auto v        = uint16_t(pcm.samples[k]);
		wav[44 + 2 * k]     = uint8_t(v);
		wav[44 + 2 * k + 1] = uint8_t(v >> 8);
	}
	return wav;
}

/*
 *  Voice per character.
 */
namespace {
	std::string first_word_lower(const std::string& name) {
		const size_t e = name.find_first_of(" (-");
		return lower_ascii(e == std::string::npos ? name : name.substr(0, e));
	}

	bool name_in(const std::string& n, const char* const* list, size_t count) {
		for (size_t i = 0; i < count; i++) {
			if (n == list[i]) {
				return true;
			}
		}
		return false;
	}

	// Language tag as lower case: "en-GB" -> language "en", region "gb".
	void split_language(const std::string& tag, std::string& lang, std::string& region) {
		std::string t = lower_ascii(tag);
		for (char& c : t) {
			if (c == '_') {
				c = '-';
			}
		}
		const size_t dash = t.find('-');
		lang              = dash == std::string::npos ? t : t.substr(0, dash);
		region            = dash == std::string::npos ? std::string() : t.substr(dash + 1);
	}

	bool language_matches(const Speech_voice& v, const std::string& lang) {
		std::string vl;
		std::string region;
		split_language(v.language, vl, region);
		return vl == lang;
	}

	// Accent order: en-GB, en-AU, en-US, the rest; other languages: the language's own country first.
	int accent_rank(const Speech_voice& v, const std::string& lang) {
		std::string vl;
		std::string region;
		split_language(v.language, vl, region);
		if (lang == "en") {
			return region == "gb" ? 0 : region == "au" ? 1 : region == "us" ? 2 : 3;
		}
		return region == lang ? 0 : 1;
	}

	uint32_t finalize_hash(uint32_t x) {
		x ^= x >> 16;
		x *= 0x85EBCA6BU;
		x ^= x >> 13;
		x *= 0xC2B2AE35U;
		x ^= x >> 16;
		return x;
	}

	// A voice by identifier or by name (any case), the best quality of that name.
	const Speech_voice* find_voice(const std::vector<Speech_voice>& voices, const std::string& wanted, const std::string& lang) {
		const Speech_voice* best = nullptr;
		const std::string   want = lower_ascii(wanted);
		for (const auto& v : voices) {
			if (v.id == wanted) {
				return &v;
			}
			const std::string n = lower_ascii(v.name);
			if (n != want && n.compare(0, want.size() + 2, want + " (") != 0) {
				continue;
			}
			const bool better = !best || (language_matches(v, lang) && !language_matches(*best, lang))
								|| (language_matches(v, lang) == language_matches(*best, lang) && v.quality > best->quality);
			if (better) {
				best = &v;
			}
		}
		return best;
	}
}    // namespace

int Speech_voice_gender(const Speech_voice& voice) {
	if (voice.gender == 1 || voice.gender == 2) {    // As the backend says (AVSpeech, macOS 14): 1 male, 2 female.
		return voice.gender - 1;
	}
	static const char* const male[]
			= {"alex",   "aaron",   "albert",  "arthur", "daniel", "david", "eddy", "evan",   "fred",   "george",
			   "gordon", "grandpa", "guy",     "james",  "jamie",  "lee",   "mark", "nathan", "oliver", "ralph",
			   "ravi",   "reed",    "richard", "rishi",  "rocko",  "ryan",  "sean", "thomas", "tom",    "gerard"};
	static const char* const female[] = {"allison",   "amelie",  "ava",   "catherine", "eva",      "fiona",    "flo",    "grandma",
										 "hazel",     "heera",   "isha",  "joelle",    "karen",    "kate",     "kathy",  "linda",
										 "martha",    "matilda", "moira", "nicky",     "samantha", "sandy",    "serena", "shelley",
										 "stephanie", "susan",   "tessa", "tracy",     "veena",    "victoria", "zira",   "zoe"};
	const std::string        n        = first_word_lower(voice.name);
	if (name_in(n, male, sizeof male / sizeof *male)) {
		return 0;
	}
	if (name_in(n, female, sizeof female / sizeof *female)) {
		return 1;
	}
	return -1;
}

size_t Speech_cast::parse(const std::string& file_text) {
	size_t start = 0;
	size_t count = 0;
	while (start < file_text.size()) {
		size_t end = file_text.find('\n', start);
		if (end == std::string::npos) {
			end = file_text.size();
		}
		std::string line  = file_text.substr(start, end - start);
		start             = end + 1;
		const size_t hash = line.find('#');
		if (hash != std::string::npos) {
			line.resize(hash);
		}
		if (trim(line).empty()) {
			continue;
		}
		const size_t eq = line.find('=');
		if (eq == std::string::npos) {
			bad++;
			continue;
		}
		std::string who  = trim(line.substr(0, eq));
		std::string rest = trim(line.substr(eq + 1));
		if (who.empty() || rest.empty()) {
			bad++;
			continue;
		}
		Speech_cast_entry e;
		size_t            at = 0;
		if (rest[0] == '"') {
			const size_t close = rest.find('"', 1);
			if (close == std::string::npos) {
				bad++;
				continue;
			}
			e.voice = rest.substr(1, close - 1);
			at      = close + 1;
		} else {
			at      = rest.find_first_of(" \t");
			e.voice = rest.substr(0, at);
			at      = at == std::string::npos ? rest.size() : at;
		}
		if (lower_ascii(e.voice) == "none") {
			e.silent = true;
			e.voice.clear();
		} else if (lower_ascii(e.voice) == "auto") {
			e.voice.clear();
		}
		bool ok = true;
		while (ok && at < rest.size()) {
			while (at < rest.size() && (rest[at] == ' ' || rest[at] == '\t')) {
				at++;
			}
			if (at >= rest.size()) {
				break;
			}
			size_t sp = rest.find_first_of(" \t", at);
			if (sp == std::string::npos) {
				sp = rest.size();
			}
			const std::string opt = lower_ascii(rest.substr(at, sp - at));
			at                    = sp;
			const size_t e2       = opt.find('=');
			if (e2 == std::string::npos) {
				ok = false;
				break;
			}
			const std::string key = opt.substr(0, e2);
			if (key == "sex") {
				const std::string v = opt.substr(e2 + 1);
				if (v == "f" || v == "female" || v == "w") {
					e.sex = 1;
				} else if (v == "m" || v == "male") {
					e.sex = 0;
				} else {
					ok = false;
				}
				continue;
			}
			char*       tail = nullptr;
			const float val  = std::strtof(opt.c_str() + e2 + 1, &tail);
			if (!tail || *tail != '\0' || tail == opt.c_str() + e2 + 1 || !(val >= 0.5f && val <= 2.0f)) {
				ok = false;
			} else if (key == "pitch") {
				e.pitch = val;
			} else if (key == "rate") {
				e.rate = val;
			} else {
				ok = false;
			}
		}
		if (!ok) {
			bad++;
			continue;
		}
		const bool numeric = who.find_first_not_of("0123456789") == std::string::npos && who.size() <= 6;
		if (numeric) {
			by_num.emplace_back(std::atoi(who.c_str()), e);
		} else {
			std::string pat;    // Lower case, one space between words.
			for (const char c : lower_ascii(who)) {
				if ((c == ' ' || c == '\t') && (pat.empty() || pat.back() == ' ')) {
					continue;
				}
				pat += c == '\t' ? ' ' : c;
			}
			by_name.emplace_back(pat, e);
		}
		count++;
	}
	return count;
}

const Speech_cast_entry* Speech_cast::find(int npc, const std::string& name) const {
	return find(npc, 0, name);
}

const Speech_cast_entry* Speech_cast::generic(int sex) const {
	return (sex == 0 || sex == 1) && generic_row[sex].first ? &generic_row[sex].second : nullptr;
}

size_t Speech_cast::parse_tsv(const std::string& file_text) {
	auto split = [](const std::string& line) {
		std::vector<std::string> out;
		size_t                   at = 0;
		for (;;) {
			const size_t tab = line.find('\t', at);
			out.push_back(trim(line.substr(at, tab == std::string::npos ? std::string::npos : tab - at)));
			if (tab == std::string::npos) {
				break;
			}
			at = tab + 1;
		}
		return out;
	};
	// A number from 1 to 99999, or -1 for an empty or bad field (-2 is "not a number": empty is fine, junk is not).
	auto number = [](const std::string& f) {
		if (f.empty()) {
			return -1;
		}
		if (f.size() > 5 || f.find_first_not_of("0123456789") != std::string::npos || std::atoi(f.c_str()) <= 0) {
			return -2;
		}
		return std::atoi(f.c_str());
	};
	// A factor 0.5 to 2: 0 for empty, -1 for a bad field.
	auto factor = [](const std::string& f) {
		if (f.empty()) {
			return 0.0f;
		}
		char*       tail = nullptr;
		const float v    = std::strtof(f.c_str(), &tail);
		return (tail && *tail == '\0' && v >= 0.5f && v <= 2.0f) ? v : -1.0f;
	};
	std::vector<std::string> head;
	size_t                   start = 0;
	size_t                   count = 0;
	while (start < file_text.size()) {
		size_t end = file_text.find('\n', start);
		if (end == std::string::npos) {
			end = file_text.size();
		}
		const std::string line = trim(file_text.substr(start, end - start));
		start                  = end + 1;
		if (line.empty() || line[0] == '#') {
			continue;
		}
		const std::vector<std::string> f = split(line);
		if (head.empty()) {    // The first line that is not a comment is the header.
			for (const auto& h : f) {
				head.push_back(lower_ascii(h));
			}
			auto has = [&](const char* n) {
				return std::find(head.begin(), head.end(), n) != head.end();
			};
			if (!has("id") || !(has("npc") || has("face"))) {
				bad++;
				return 0;
			}
			continue;
		}
		auto col = [&](const char* n) -> std::string {
			const auto   it = std::find(head.begin(), head.end(), n);
			const size_t i  = size_t(it - head.begin());
			return it != head.end() && i < f.size() ? f[i] : std::string();
		};
		const std::string id         = lower_ascii(col("id"));
		const int         npc        = number(col("npc"));
		const int         face       = number(col("face"));
		const float       pitch      = factor(col("tts_pitch"));
		const float       rate       = factor(col("tts_rate"));
		const bool        generic_id = id.compare(0, 8, "generic-") == 0;
		if (id.empty() || npc == -2 || face == -2 || pitch < 0 || rate < 0 || (!generic_id && npc < 0 && face < 0)) {
			bad++;
			continue;
		}
		Speech_cast_entry e;
		e.pitch              = pitch;
		e.rate               = rate;
		const std::string sx = lower_ascii(col("sex"));
		e.sex                = sx == "m" ? 0 : (sx == "f" ? 1 : -1);
		const std::string v  = lower_ascii(col("tts_voice"));
		if (v == "none") {
			e.silent = true;
		} else if (v == "auto-male") {
			e.sex = 0;
		} else if (v == "auto-female") {
			e.sex = 1;
		} else if (!v.empty() && v != "auto") {
			e.voice = col("tts_voice");    // A system voice id, as written.
		}
		if (generic_id) {    // generic-m0, generic-f0: the fallback of a sex; the first of each is used.
			const int gs = id.size() > 8 && id[8] == 'm' ? 0 : (id.size() > 8 && id[8] == 'f' ? 1 : -1);
			if (gs < 0) {
				bad++;
				continue;
			}
			e.sex = gs;
			if (!generic_row[gs].first) {
				generic_row[gs] = {true, e};
				count++;
			}
			continue;
		}
		if (npc > 0) {
			by_num.emplace_back(npc, e);
		}
		if (face > 0) {
			by_face.emplace_back(face, e);
		}
		count++;
	}
	return count;
}

const Speech_cast_entry* Speech_cast::find(int npc, int face, const std::string& name) const {
	if (npc > 0) {
		for (const auto& n : by_num) {
			if (n.first == npc) {
				return &n.second;
			}
		}
	}
	if (face > 0) {
		for (const auto& n : by_face) {
			if (n.first == face) {
				return &n.second;
			}
		}
	}
	if (name.empty()) {
		return nullptr;
	}
	std::string label;
	for (const char c : lower_ascii(name)) {
		if (c == ' ' && (label.empty() || label.back() == ' ')) {
			continue;
		}
		label += c;
	}
	while (!label.empty() && label.back() == ' ') {
		label.pop_back();
	}
	for (const auto& n : by_name) {
		std::string pat   = n.first;
		const bool  front = !pat.empty() && pat.front() == '*';
		const bool  back  = pat.size() > 1 && pat.back() == '*';
		if (front) {
			pat.erase(0, 1);
		}
		if (back) {
			pat.pop_back();
		}
		if (pat.empty()) {
			continue;
		}
		bool match;
		if (front && back) {
			match = label.find(pat) != std::string::npos;
		} else if (front) {
			match = label.size() >= pat.size() && label.compare(label.size() - pat.size(), pat.size(), pat) == 0;
		} else if (back) {
			match = label.compare(0, pat.size(), pat) == 0;
		} else {
			match = label == pat;
		}
		if (match) {
			return &n.second;
		}
	}
	return nullptr;
}

int Speech_guess_sex(const std::string& description) {
	static const char* const female[]
			= {"woman",    "women",   "wench",   "lady",   "girl",      "queen",       "priestess", "mistress", "maid",
			   "matron",   "wife",    "widow",   "mother", "sorceress", "enchantress", "witch",     "princess", "duchess",
			   "waitress", "barmaid", "hostess", "nun",    "goddess",   "grandmother", "daughter",  "sister",   "female"};
	static const char* const male[] = {"man",    "men",    "townsman",    "gentleman", "king",    "lord",      "boy",
									   "prince", "priest", "father",      "husband",   "brother", "son",       "duke",
									   "squire", "sir",    "grandfather", "waiter",    "barkeep", "gentlemen", "male"};
	std::string              word;
	int                      found = -1;
	auto                     flush = [&] {
        if (word.empty()) {
            return;
        }
        if (name_in(word, female, sizeof female / sizeof *female)) {
            found = 1;
        } else if (found < 0 && name_in(word, male, sizeof male / sizeof *male)) {
            found = 0;
        }
        word.clear();
	};
	for (const char c : description) {
		if (std::isalpha(static_cast<unsigned char>(c))) {
			word += char(std::tolower(static_cast<unsigned char>(c)));
		} else {
			flush();
		}
	}
	flush();
	return found;
}

uint32_t Speech_speaker_hash(const Speech_speaker& who) {
	if (who.npc > 0) {
		return finalize_hash(uint32_t(who.npc) * 0x9E3779B9U);
	}
	uint32_t h = 2166136261U;    // FNV-1a over the lower-case name.
	for (const char c : lower_ascii(who.name)) {
		h = (h ^ static_cast<unsigned char>(c)) * 16777619U;
	}
	return finalize_hash(h);
}

std::vector<Speech_voice> Speech_voice_pool(
		const std::vector<Speech_voice>& voices, const std::string& language, int sex, size_t min_size) {
	std::string lang;
	std::string region;
	split_language(language.empty() ? std::string("en") : language, lang, region);
	auto eligible = [&](int gender) {
		std::vector<Speech_voice> out;
		for (const auto& v : voices) {
			if (!v.novelty && language_matches(v, lang) && Speech_voice_gender(v) == gender) {
				out.push_back(v);
			}
		}
		return out;
	};
	std::vector<Speech_voice> elig = eligible(sex);
	if (elig.empty()) {    // The backend does not say who is male or female.
		elig = eligible(-1);
	}
	if (elig.empty()) {
		return elig;
	}
	int best = 0;
	for (const auto& v : elig) {
		best = std::max(best, v.quality);
	}
	elig.erase(
			std::remove_if(
					elig.begin(), elig.end(),
					[&](const Speech_voice& v) {
						return v.quality < std::max(best - 1, 0);
					}),
			elig.end());
	std::sort(elig.begin(), elig.end(), [&](const Speech_voice& a, const Speech_voice& b) {
		const int ra = accent_rank(a, lang);
		const int rb = accent_rank(b, lang);
		if (ra != rb) {
			return ra < rb;
		}
		if (a.quality != b.quality) {
			return a.quality > b.quality;
		}
		return a.name != b.name ? a.name < b.name : a.id < b.id;
	});
	// Widen by accent until the pool is big enough.
	std::vector<Speech_voice> pool;
	for (size_t i = 0; i < elig.size() && pool.size() < min_size;) {
		const int rank = accent_rank(elig[i], lang);
		while (i < elig.size() && accent_rank(elig[i], lang) == rank) {
			pool.push_back(elig[i++]);
		}
	}
	return pool;
}

Speech_voice_choice Speech_choose_voice(
		const std::vector<Speech_voice>& voices, const std::string& language, const Speech_speaker& who, const Speech_cast* cast,
		const Speech_cast_settings& settings) {
	Speech_voice_choice c;
	std::string         lang;
	std::string         region;
	split_language(language.empty() ? std::string("en") : language, lang, region);
	auto use = [&](const Speech_voice& v, const char* how) {
		c.voice_id   = v.id;
		c.voice_name = v.name;
		c.language   = v.language;
		c.how        = how;
	};
	const Speech_cast_entry* e = cast ? cast->find(who.npc, who.face, who.name) : nullptr;
	if (e && e->silent) {
		c.silent = true;
		c.how    = "cast";
		return c;
	}
	if (!e && who.creature && !settings.creatures) {
		c.silent = true;
		c.how    = "creature";
		return c;
	}
	const bool named_fixed = !settings.fixed_voice.empty() && settings.fixed_voice != "auto";
	auto       narrator    = [&](const char* how) {
        if (named_fixed) {
            if (const Speech_voice* v = find_voice(voices, settings.fixed_voice, lang)) {
                use(*v, how);
                return true;
            }
            c.voice_id = settings.fixed_voice;    // Not listed (the backend may know it).
            c.how      = how;
            return true;
        }
        const int pick = Speech_pick_voice(voices, lang);
        if (pick >= 0) {
            use(voices[size_t(pick)], how);
            return true;
        }
        c.how = how;
        return false;
	};
	if (e && !e->voice.empty()) {    // The cast file names a voice.
		const Speech_voice* v = find_voice(voices, e->voice, lang);
		if (v) {
			use(*v, "cast");
			c.pitch = e->pitch > 0 ? e->pitch : 1.0f;
			c.rate  = e->rate > 0 ? e->rate : 1.0f;
			return c;
		}
		// Missing on this machine: the pool, keeping its pitch and rate.
	}
	if (who.avatar) {    // The Avatar has the narrator's voice unless the cast file names one.
		narrator("avatar");
		return c;
	}
	const bool anonymous = who.npc <= 0 && who.face <= 0 && who.name.empty();
	// A row that names no voice does not override the narrator setting (everyone has a row in voice_cast.tsv).
	if ((!e || e->voice.empty()) && (anonymous || !settings.per_character || named_fixed)) {
		narrator(anonymous ? "narrator" : "fixed");
		return c;
	}
	const uint32_t h = Speech_speaker_hash(who);
	// The sex: the cast file, the game's data (female), a word in the shape's name, else half and half by the hash.
	int sex = e ? e->sex : -1;
	if (sex < 0 && (who.sex == 0 || who.sex == 1)) {
		sex = who.sex;
	}
	if (sex < 0) {
		sex = Speech_guess_sex(who.desc);
	}
	if (sex < 0) {
		// The game's data marks women only, and some women are unmarked: a numbered NPC with no sign of a woman is
		// read as a man (the cast file's sex=f fixes the rest). A speaker known by name only is split by the hash.
		sex = who.npc > 0 ? 0 : int((h >> 20) & 1);
	}
	// No row for this speaker: the generic row of its sex (voice_cast.tsv), if the file has one.
	const Speech_cast_entry* g = e ? nullptr : (cast ? cast->generic(sex) : nullptr);
	if (g && g->silent) {
		c.silent = true;
		c.how    = "cast";
		return c;
	}
	if (g && !g->voice.empty()) {
		if (const Speech_voice* v = find_voice(voices, g->voice, lang)) {
			use(*v, "cast");
			c.pitch = g->pitch > 0 ? g->pitch : 1.0f;
			c.rate  = g->rate > 0 ? g->rate : 1.0f;
			return c;
		}
	}
	const Speech_cast_entry* row  = e ? e : g;
	const auto               pool = Speech_voice_pool(voices, lang, sex);
	if (pool.empty()) {
		narrator("narrator");
		return c;
	}
	use(pool[h % pool.size()], e ? "cast-missing" : "pool");
	if (!e) {
		c.how = "pool";
	}
	c.pitch = 1.0f + float(int((h >> 8) % 9) - 4) * 0.02f;
	c.rate  = 1.0f + float(int((h >> 16) % 7) - 3) * 0.02f;
	if (row && row->pitch > 0) {
		c.pitch = row->pitch;
	}
	if (row && row->rate > 0) {
		c.rate = row->rate;
	}
	if (e && e->voice.empty()) {
		c.how = "pool";
	}
	return c;
}

/*
 *  SSML.
 */
namespace {
	void xml_escape(std::string& out, char c) {
		switch (c) {
		case '&':
			out += "&amp;";
			break;
		case '<':
			out += "&lt;";
			break;
		case '>':
			out += "&gt;";
			break;
		case '"':
			out += "&quot;";
			break;
		case '\'':
			out += "&apos;";
			break;
		default:
			out += c;
		}
	}

	std::string xml_escape(const std::string& s) {
		std::string out;
		for (const char c : s) {
			xml_escape(out, c);
		}
		return out;
	}

	bool is_closer(char c) {
		return c == '"' || c == '\'' || c == ')';
	}
}    // namespace

std::string Speech_ssml_build(
		const std::string& text, const Speech_text::Pronounce* pron, const Speech_ssml_pacing& pacing,
		const std::string& language) {
	std::string out = "<speak version=\"1.0\" xmlns=\"http://www.w3.org/2001/10/synthesis\"";
	if (!language.empty()) {
		out += " xml:lang=\"" + xml_escape(language) + "\"";
	}
	out += ">";
	const std::string prosody = prosody_open(pacing.pitch, pacing.rate);
	out += prosody;
	size_t last_break_end = std::string::npos;    // out.size() right after the last <break/>.
	size_t last_break_len = 0;
	int    last_break_ms  = 0;
	// A pause; right after another one it only lengthens it.
	auto pause = [&](int ms) {
		ms = std::max(0, int(float(ms) * pacing.scale + 0.5f));
		if (ms <= 0) {
			return;
		}
		if (last_break_end == out.size()) {
			if (ms <= last_break_ms) {
				return;
			}
			out.resize(out.size() - last_break_len);
		}
		const std::string tag = "<break time=\"" + std::to_string(ms) + "ms\"/>";
		out += tag;
		last_break_end = out.size();
		last_break_len = tag.size();
		last_break_ms  = ms;
	};
	auto trim_out_space = [&] {
		while (out.back() == ' ') {
			out.pop_back();
		}
	};
	char         prev_sig = 0;    // The last character that is not a space or a closing quote.
	const size_t n        = text.size();
	auto         at_end   = [&](size_t k) {    // A space, a line break or the end of the text.
        return k >= n || text[k] == ' ' || text[k] == '\n';
	};
	for (size_t i = 0; i < n;) {
		const char c = text[i];
		if (c == ' ') {
			if (out.back() != ' ') {
				out += ' ';
			}
			i++;
			continue;
		}
		if (c == '\n') {
			trim_out_space();
			pause(std::strchr(".!?:", prev_sig) && prev_sig ? pacing.paragraph_ms : pacing.colon_ms);
			i++;
			while (i < n && (text[i] == ' ' || text[i] == '\n')) {
				i++;
			}
			continue;
		}
		if (text.compare(i, 3, "\xE2\x80\xA6") == 0) {    // Ellipsis.
			trim_out_space();
			pause(pacing.ellipsis_ms);
			prev_sig = '.';
			i += 3;
			continue;
		}
		const bool uni_dash = text.compare(i, 3, "\xE2\x80\x94") == 0 || text.compare(i, 3, "\xE2\x80\x93") == 0;
		const bool ascii_dash
				= c == '-'
				  && ((i + 1 < n && text[i + 1] == '-') || (i > 0 && text[i - 1] == ' ' && i + 1 < n && text[i + 1] == ' '));
		if (uni_dash || ascii_dash) {
			trim_out_space();
			while (i < n
				   && (text[i] == '-' || text[i] == ' ' || text.compare(i, 3, "\xE2\x80\x94") == 0
					   || text.compare(i, 3, "\xE2\x80\x93") == 0)) {
				i += text[i] == '-' || text[i] == ' ' ? 1 : 3;
			}
			pause(pacing.dash_ms);
			prev_sig = '-';
			continue;
		}
		if (c == '.' || c == '!' || c == '?') {
			while (i < n && (text[i] == '.' || text[i] == '!' || text[i] == '?')) {
				out += text[i];
				prev_sig = text[i++];
			}
			while (i < n && is_closer(text[i])) {
				xml_escape(out, text[i++]);
			}
			if (at_end(i)) {
				pause(pacing.stop_ms);
			}
			continue;
		}
		if (c == ',' || c == ';' || c == ':') {
			out += c;
			prev_sig = c;
			i++;
			while (i < n && is_closer(text[i])) {
				xml_escape(out, text[i++]);
			}
			if (at_end(i)) {
				pause(c == ',' ? pacing.comma_ms : pacing.colon_ms);
			}
			continue;
		}
		const bool starts = (word_byte(static_cast<unsigned char>(c)) && !is_pause_mark(text, i))
							|| (c == '\'' && (i == 0 || !word_byte(static_cast<unsigned char>(text[i - 1]))) && i + 1 < n
								&& word_byte(static_cast<unsigned char>(text[i + 1])));
		if (starts) {
			const size_t                         j     = word_end(text, i);
			const std::string                    word  = text.substr(i, j - i);
			size_t                               lead  = 0;
			size_t                               tail  = 0;
			const Speech_text::Pronounce::Entry* e     = pron ? pron->find_word(word, lead, tail) : nullptr;
			const std::string                    shown = word.substr(lead, word.size() - lead - tail);
			out += xml_escape(word.substr(0, lead));
			if (e && !e->ipa.empty()) {
				out += "<phoneme alphabet=\"ipa\" ph=\"" + xml_escape(e->ipa) + "\">"
					   + xml_escape(e->respelling.empty() ? shown : with_case(shown, e->respelling)) + "</phoneme>";
			} else if (e && !e->respelling.empty()) {
				out += xml_escape(with_case(shown, e->respelling));
			} else {
				out += xml_escape(shown);
			}
			out += xml_escape(word.substr(word.size() - tail));
			prev_sig = 'w';
			i        = j;
			continue;
		}
		xml_escape(out, c);
		if (!is_closer(c)) {
			prev_sig = c;
		}
		i++;
	}
	if (!prosody.empty()) {
		out += "</prosody>";
	}
	out += "</speak>";
	return out;
}
