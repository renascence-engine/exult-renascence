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

#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif

#include "Mui_font.h"

#include "Configuration.h"
#include "U7obj.h"
#include "databuf.h"
#include "exult_flx.h"
#include "fnames.h"
#include "font.h"
#include "font_map.h"
#include "gamewin.h"
#include "ibuf8.h"
#include "utils.h"
#include "vgafile.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iostream>
#include <unordered_map>

namespace {
	constexpr std::array<int, 7> font_sizes = {13, 16, 20, 24, 30, 36, 48};
	constexpr int                num_levels = 4;

	// Face names as in <PATCH>/fonts/ui_<name>.ttf, in Mui_face order.
	constexpr std::array<const char*, 4> face_names = {"sans", "sans_bold", "serif", "serif_bold"};

	struct Unicode_tables {
		std::array<uint32, 256>           to_uni{};
		std::unordered_map<uint32, uint8> from_uni;
	};

	const Unicode_tables& unicode_tables() {
		static Unicode_tables t = [] {
			Unicode_tables out;
			for (int b = 0; b < 256; b++) {
				char         buf[FONT_MAP_MAX_UTF8_BYTES + 1];
				const size_t n        = translate_font_hex_to_utf8(static_cast<unsigned char>(b), buf);
				size_t       i        = 0;
				bool         bad      = false;
				const uint32 cp       = Mui_utf8::decode(buf, n, i, &bad);
				out.to_uni[size_t(b)] = bad ? uint32(b) : cp;
			}
			// Bytes with a font_map entry win over the plain Latin-1 byte of the same character.
			for (int b = 1; b < 256; b++) {
				if (out.to_uni[size_t(b)] != uint32(b)) {
					out.from_uni.emplace(out.to_uni[size_t(b)], uint8(b));
				}
			}
			for (int b = 32; b < 256; b++) {
				if (b < 127 || b >= 160) {
					out.from_uni.emplace(uint32(b), uint8(b));
				}
			}
			return out;
		}();
		return t;
	}

	// The next character of a string for a TrueType font. Strict: UTF-8 only (bad bytes give
	// U+FFFD, controls are skipped by the caller). Lenient: a byte that is not part of valid
	// UTF-8, and any byte below 0x20, is a game font byte.
	uint32 next_char(const char* text, size_t len, size_t& i, bool strict) {
		const auto c = static_cast<unsigned char>(text[i]);
		if (!strict && c < 0x20) {
			i++;
			return Font_map::to_unicode(c);
		}
		bool         bad = false;
		const size_t at  = i;
		const uint32 cp  = Mui_utf8::decode(text, len, i, &bad);
		if (bad && !strict) {
			return Font_map::to_unicode(static_cast<unsigned char>(text[at]));
		}
		return cp;
	}

	inline bool is_control(uint32 cp) {
		return cp < 0x20 || (cp >= 0x7F && cp < 0xA0);
	}

	// Start of the character that ends at byte `last` of text (a valid UTF-8 sequence, else the byte itself).
	size_t unit_start(const std::string& text, size_t last) {
		const size_t start = Mui_utf8::back_to_start(text.data(), last);
		if (start < last) {
			size_t i = start;
			Mui_utf8::decode(text.data(), text.size(), i);
			if (i == last + 1) {
				return start;
			}
		}
		return last;
	}

	// Largest boundary <= n that does not split a UTF-8 sequence.
	size_t floor_boundary(const std::string& text, size_t n) {
		if (n == 0 || n >= text.size()) {
			return n;
		}
		const size_t start = Mui_utf8::back_to_start(text.data(), n);
		if (start < n) {
			size_t i   = start;
			bool   bad = false;
			Mui_utf8::decode(text.data(), text.size(), i, &bad);
			if (!bad && i > n) {
				return start;
			}
		}
		return n;
	}

	size_t first_unit_size(const std::string& text) {
		size_t i = 0;
		if (!text.empty()) {
			Mui_utf8::decode(text.data(), text.size(), i);
		}
		return std::max<size_t>(i, 1);
	}
}    // namespace

uint32 Font_map::to_unicode(uint8 font_byte) {
	return unicode_tables().to_uni[font_byte];
}

uint8 Font_map::from_unicode(uint32 cp) {
	const auto& m  = unicode_tables().from_uni;
	const auto  it = m.find(cp);
	return it == m.end() ? uint8(0) : it->second;
}

Mui_text_font::Mui_text_font(std::unique_ptr<Shape_file> shp, int size) : shapes(std::move(shp)), px(size) {
	int above = 0;
	int below = 0;
	for (int i = 0; i < shapes->get_num_frames(); i++) {
		Shape_frame* f = shapes->get_frame(i);
		if (f && f->is_rle()) {
			above = std::max(above, f->get_yabove());
			below = std::max(below, f->get_ybelow());
		}
	}
	base   = above;
	line_h = above + below + 1;
}

Mui_text_font::Mui_text_font(std::shared_ptr<Mui_ttf_face> face, int size) : ttf(std::move(face)), px(size) {
	base   = ttf->ascent(px);
	line_h = std::max(ttf->line_height(px), base + 1);
}

Mui_text_font::Mui_text_font(std::shared_ptr<Font> font) : classic(std::move(font)) {
	if (classic) {
		line_h = classic->get_text_height();
		base   = classic->get_text_baseline();
		px     = line_h;
	}
}

Mui_text_font::~Mui_text_font() = default;

int Mui_text_font::ttf_width(const char* text, size_t len, bool strict) const {
	int    w    = 0;
	uint32 prev = 0;
	size_t i    = 0;
	while (i < len) {
		const uint32 cp = next_char(text, len, i, strict);
		if (is_control(cp)) {
			continue;
		}
		if (prev) {
			w += ttf->kern(prev, cp, px);
		}
		w += ttf->advance(cp, px);
		prev = cp;
	}
	return w;
}

int Mui_text_font::width(const char* text, size_t len) const {
	if (ttf) {
		return ttf_width(text, len, false);
	}
	if (classic) {
		return classic->get_text_width(text, int(len));
	}
	if (!shapes) {
		return 0;
	}
	int w = 0;
	for (size_t i = 0; i < len; i++) {
		Shape_frame* f = shapes->get_frame(static_cast<unsigned char>(text[i]));
		if (f && f->is_rle()) {
			w += f->get_width();
		}
	}
	return w;
}

int Mui_text_font::width(const std::string& text) const {
	return width(text.data(), text.size());
}

const unsigned char* Mui_text_font::trans_for(uint8 fg, uint8 bg) const {
	const uint16 key = uint16((fg << 8) | bg);
	auto         it  = trans_cache.find(key);
	if (it != trans_cache.end()) {
		return it->second.data();
	}
	std::array<unsigned char, 256> table;
	for (int i = 0; i < 256; i++) {
		table[i] = static_cast<unsigned char>(i);
	}
	for (int lvl = 1; lvl <= num_levels; lvl++) {
		table[lvl] = Mui_theme::blend_index(bg, fg, lvl, num_levels);
	}
	return trans_cache.emplace(key, table).first->second.data();
}

int Mui_text_font::ttf_draw(Image_buffer8* buf, const std::string& text, int x, int y, uint8 fg, uint8 bg, bool strict) const {
	const unsigned char* trans    = trans_for(fg, bg);
	const int            baseline = y + base;
	int                  pen      = x;
	uint32               prev     = 0;
	size_t               i        = 0;
	while (i < text.size()) {
		const uint32 cp = next_char(text.data(), text.size(), i, strict);
		if (is_control(cp)) {
			continue;
		}
		if (prev) {
			pen += ttf->kern(prev, cp, px);
		}
		prev               = cp;
		const Mui_glyph* g = ttf->glyph(cp, px);    // Valid until the next glyph() call.
		if (!g) {
			continue;
		}
		const int gx = pen + g->xoff;
		const int gy = baseline + g->yoff;
		for (int row = 0; row < g->h; row++) {
			const uint8* line = g->levels.data() + size_t(row) * size_t(g->w);
			for (int col = 0; col < g->w; col++) {
				if (line[col]) {
					buf->put_pixel8(trans[line[col]], gx + col, gy + row);
				}
			}
		}
		pen += g->advance;
	}
	return pen - x;
}

int Mui_text_font::draw(Image_buffer8* buf, const std::string& text, int x, int y, uint8 fg, uint8 bg) const {
	if (ttf) {
		return ttf_draw(buf, text, x, y, fg, bg, false);
	}
	if (classic) {
		// The classic font draws black (0) pixels; remap them to the text colour.
		std::array<unsigned char, 256> table;
		for (int i = 0; i < 256; i++) {
			table[i] = static_cast<unsigned char>(i);
		}
		table[0]             = fg;
		Game_window*   gwin  = Game_window::get_instance();
		Image_buffer8* prev  = gwin->push_render_target(buf);
		const int      drawn = classic->paint_text(buf, text.c_str(), x, y, table.data());
		gwin->pop_render_target(prev);
		return drawn;
	}
	if (!shapes) {
		return 0;
	}
	const unsigned char* trans = trans_for(fg, bg);
	int                  cx    = x;
	const int            by    = y + base;
	for (const char ch : text) {
		Shape_frame* f = shapes->get_frame(static_cast<unsigned char>(ch));
		if (!f || !f->is_rle()) {
			continue;
		}
		if (f->get_width() > 0) {
			f->paint_rle_remapped(buf, cx, by, trans);
		}
		cx += f->get_width();
	}
	return cx - x;
}

int Mui_text_font::measure(const char* text, size_t len, bool utf8) const {
	if (ttf) {
		return ttf_width(text, len, utf8);
	}
	if (utf8) {
		std::string t(text, len);
		translate_utf8_to_font_hex(t, true);
		return width(t.data(), t.size());
	}
	return width(text, len);
}

// With utf8 (or a TrueType font) the text is cut only between characters.
std::string Mui_text_font::elide_impl(const std::string& text, int max_w, bool utf8) const {
	if (measure(text.data(), text.size(), utf8) <= max_w) {
		return text;
	}
	const bool        aware = utf8 || ttf;
	const std::string dots  = "...";
	const int         dw    = measure(dots.data(), dots.size(), utf8);
	std::string       out   = text;
	while (!out.empty() && measure(out.data(), out.size(), utf8) + dw > max_w) {
		out.resize(aware ? unit_start(out, out.size() - 1) : out.size() - 1);
	}
	while (!out.empty() && out.back() == ' ') {
		out.pop_back();
	}
	return out + dots;
}

std::vector<std::string> Mui_text_font::wrap_impl(const std::string& text, int max_w, bool utf8) const {
	const bool aware = utf8 || ttf;
	auto       wid   = [&](const std::string& t, size_t n) {
        return measure(t.data(), n, utf8);
	};
	std::vector<std::string> lines;
	std::string              line;
	size_t                   i = 0;
	while (i <= text.size()) {
		if (i == text.size() || text[i] == '\n') {
			lines.push_back(line);
			line.clear();
			i++;
			continue;
		}
		// Next word (with its leading spaces).
		size_t j = i;
		while (j < text.size() && text[j] == ' ') {
			j++;
		}
		while (j < text.size() && text[j] != ' ' && text[j] != '\n') {
			j++;
		}
		std::string word = text.substr(i, j - i);
		if (!line.empty() && wid(line + word, line.size() + word.size()) > max_w) {
			lines.push_back(line);
			const auto b = word.find_first_not_of(' ');
			line         = b == std::string::npos ? std::string() : word.substr(b);
		} else {
			line += word;
		}
		// A single word wider than the line: hard-break it.
		while (wid(line, line.size()) > max_w && line.size() > 1) {
			size_t n = line.size();
			while (n > 1 && wid(line, n) > max_w) {
				n--;
			}
			if (aware) {
				n = floor_boundary(line, n);
				if (n == 0) {
					n = first_unit_size(line);
				}
				if (n >= line.size()) {
					break;    // One character wider than the line: nothing left to cut.
				}
			}
			lines.push_back(line.substr(0, n));
			line = line.substr(n);
		}
		i = j;
	}
	while (lines.size() > 1 && lines.back().empty()) {
		lines.pop_back();
	}
	return lines;
}

std::string Mui_text_font::elide(const std::string& text, int max_w) const {
	return elide_impl(text, max_w, false);
}

std::vector<std::string> Mui_text_font::wrap(const std::string& text, int max_w) const {
	return wrap_impl(text, max_w, false);
}

int Mui_text_font::width_utf8(const std::string& text) const {
	return measure(text.data(), text.size(), true);
}

int Mui_text_font::draw_utf8(Image_buffer8* buf, const std::string& text, int x, int y, uint8 fg, uint8 bg) const {
	if (ttf) {
		return ttf_draw(buf, text, x, y, fg, bg, true);
	}
	std::string t = text;
	translate_utf8_to_font_hex(t, true);
	return draw(buf, t, x, y, fg, bg);
}

std::string Mui_text_font::elide_utf8(const std::string& text, int max_w) const {
	return elide_impl(text, max_w, true);
}

std::vector<std::string> Mui_text_font::wrap_utf8(const std::string& text, int max_w) const {
	return wrap_impl(text, max_w, true);
}

Mui_fonts& Mui_fonts::get() {
	static Mui_fonts instance;
	return instance;
}

Mui_fonts::Mui_fonts() {
	const std::string flx   = BUNDLE_CHECK(BUNDLE_EXULT_FLX, EXULT_FLX);
	const int         total = int(Mui_face::count) * int(font_sizes.size());
	try {
		IExultDataSource ds(File_spec(flx), EXULT_FLX_MUI_FONTS_VGA);
		if (ds.good() && ds.getSize() > 0) {
			// mui_fonts.vga is itself a Flex of font shapes.
			const auto*                                 data = ds.getPtr();
			IBufferDataView                             flex(data, ds.getSize());
			const size_t                                size = ds.getSize();
			std::vector<std::unique_ptr<Mui_text_font>> loaded;
			flex.seek(0x50);
			const uint32 magic = flex.read4();
			const uint32 count = flex.read4();
			if (magic == 0xFFFF1A00u && count >= uint32(total)) {
				for (int i = 0; i < total; i++) {
					flex.seek(0x80 + 8 * i);
					const uint32 off = flex.read4();
					const uint32 len = flex.read4();
					if (off == 0 || len == 0 || size_t(off) + len > size) {
						break;
					}
					IBufferDataView glyphs(data + off, len);
					auto            shp = std::make_unique<Shape_file>(&glyphs);
					loaded.push_back(std::make_unique<Mui_text_font>(std::move(shp), font_sizes[i % font_sizes.size()]));
				}
			}
			if (int(loaded.size()) == total) {
				fonts = std::move(loaded);
			}
		}
	} catch (const std::exception& e) {
		std::cerr << "Mui_fonts: " << e.what() << std::endl;
	}
	if (fonts.empty()) {
		std::cerr << "Mui_fonts: mui_fonts.vga missing from exult.flx; using SMALL_BLACK_FONT" << std::endl;
		fallback = std::make_unique<Mui_text_font>(fontManager.get_font("SMALL_BLACK_FONT"));
	}
	std::string enabled;
	config->value("config/video/ttf/enabled", enabled, "no");
	std::transform(enabled.begin(), enabled.end(), enabled.begin(), [](unsigned char c) {
		return char(std::tolower(c));
	});
	ttf_on = enabled == "yes" || enabled == "true" || enabled == "1";
}

namespace {
	std::vector<uint8> read_bytes(IDataSource& ds) {
		std::vector<uint8> bytes;
		const size_t       n = ds.getSize();
		if (ds.good() && n > 0 && n <= Mui_ttf_face::max_file) {
			bytes.resize(n);
			ds.seek(0);
			ds.read(bytes.data(), n);
		}
		return bytes;
	}

	std::vector<uint8> read_file_bytes(const std::string& path) {
		if (path.empty() || !U7exists(path)) {
			return {};
		}
		IFileDataSource ds{File_spec(path)};
		return read_bytes(ds);
	}

	int bundled_index(int face) {
		switch (face) {
		case 0:
			return EXULT_FLX_UI_SANS_TTF;
		case 1:
			return EXULT_FLX_UI_SANS_BOLD_TTF;
		case 2:
			return EXULT_FLX_UI_SERIF_TTF;
		default:
			return EXULT_FLX_UI_SERIF_BOLD_TTF;
		}
	}
}    // namespace

std::shared_ptr<Mui_ttf_face> Mui_fonts::ttf_face(Mui_face face) {
	const int f = std::clamp(int(face), 0, int(Mui_face::count) - 1);
	if (faces_tried[size_t(f)]) {
		return faces[size_t(f)];
	}
	faces_tried[size_t(f)] = true;
	// 1. config/video/ttf/sans or serif (regular faces only), 2. <PATCH>/fonts/ui_<face>.ttf, 3. exult.flx.
	std::vector<std::pair<std::string, std::vector<uint8>>> candidates;
	if (f == int(Mui_face::sans) || f == int(Mui_face::serif)) {
		std::string path;
		if (f == int(Mui_face::sans)) {
			config->value("config/video/ttf/sans", path, "");
		} else {
			config->value("config/video/ttf/serif", path, "");
		}
		if (!path.empty()) {
			candidates.emplace_back(path, read_file_bytes(path));
		}
	}
	if (is_system_path_defined("<PATCH>")) {
		const std::string path = get_system_path(std::string("<PATCH>/fonts/ui_") + face_names[size_t(f)] + ".ttf");
		candidates.emplace_back(path, read_file_bytes(path));
	}
	for (auto& [path, bytes] : candidates) {
		if (bytes.empty()) {
			continue;
		}
		faces[size_t(f)] = Mui_ttf_face::load(std::move(bytes));
		if (faces[size_t(f)]) {
			return faces[size_t(f)];
		}
		std::cerr << "Mui_fonts: " << path << " is not a usable TrueType font" << '\n';
	}
	try {
		IExultDataSource ds(File_spec(BUNDLE_CHECK(BUNDLE_EXULT_FLX, EXULT_FLX)), bundled_index(f));
		faces[size_t(f)] = Mui_ttf_face::load(read_bytes(ds));
	} catch (const std::exception& e) {
		std::cerr << "Mui_fonts: " << e.what() << '\n';
	}
	if (!faces[size_t(f)]) {
		std::cerr << "Mui_fonts: no TrueType face " << face_names[size_t(f)] << "; using the bitmap font" << '\n';
	}
	return faces[size_t(f)];
}

bool Mui_fonts::ttf_available(Mui_face face) {
	return ttf_face(face) != nullptr;
}

const Mui_text_font* Mui_fonts::pick(Mui_face face, int want_px) {
	// A text size other than 100% always uses the TrueType fonts (exact sizes); 100% keeps the bitmap fonts.
	if (ttf_on || Mui_theme::text_percent() != 100) {
		const int f = std::clamp(int(face), 0, int(Mui_face::count) - 1);
		if (auto tf = ttf_face(Mui_face(f))) {
			const int px  = std::clamp(want_px, 1, Mui_ttf_face::max_px);
			auto&     ent = ttf_fonts[f * 1024 + px];
			if (!ent) {
				ent = std::make_unique<Mui_text_font>(std::move(tf), px);
			}
			return ent.get();
		}
	}
	if (fonts.empty()) {
		return fallback.get();
	}
	int best = 0;
	for (size_t i = 1; i < font_sizes.size(); i++) {
		if (std::abs(font_sizes[i] - want_px) < std::abs(font_sizes[best] - want_px)) {
			best = int(i);
		}
	}
	const int f = std::clamp(int(face), 0, int(Mui_face::count) - 1);
	return fonts[size_t(f) * font_sizes.size() + size_t(best)].get();
}
