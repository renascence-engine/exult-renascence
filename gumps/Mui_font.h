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

#ifndef MUI_FONT_H
#define MUI_FONT_H

#include "Mui_theme.h"
#include "Mui_ttf.h"
#include "common_types.h"

#include <array>
#include <map>
#include <memory>
#include <string>
#include <vector>

class Font;
class Image_buffer8;
class Shape_file;

/*
 *  Game font byte <-> Unicode, from the "builtin" section of data/fonts/font_map.txt (and its
 *  <PATCH> overlay). Bytes 32-126 are ASCII and bytes with no entry are Latin-1. The builtin
 *  special characters (frames 1-31 and 0x81-0x86 and others) map to their UTF-8 characters.
 */
namespace Font_map {
	uint32 to_unicode(uint8 font_byte);
	// The font byte for a code point, or 0 if the game fonts have none.
	uint8 from_unicode(uint32 codepoint);
}    // namespace Font_map

/*
 *  One anti-aliased font: a bitmap font from mui_fonts.vga, or a TrueType face
 *  rasterised at run time (Mui_ttf). Glyph pixels hold the coverage levels 1-4,
 *  remapped at draw time to a ramp from the background colour to the text
 *  colour. The byte-string methods take Exult font bytes (exultmsg.txt strings
 *  are already translated through data/fonts/font_map.txt). On a TrueType font
 *  they also accept UTF-8: a valid UTF-8 sequence is one character, any other
 *  byte is a font byte. The *_utf8 methods take UTF-8 only.
 */
class Mui_text_font {
public:
	Mui_text_font(std::unique_ptr<Shape_file> shapes, int px);
	// Fallback: an unscaled classic Exult font.
	explicit Mui_text_font(std::shared_ptr<Font> classic);
	// A TrueType face at exactly px pixels per em.
	Mui_text_font(std::shared_ptr<Mui_ttf_face> face, int px);
	~Mui_text_font();
	Mui_text_font(const Mui_text_font&)            = delete;
	Mui_text_font& operator=(const Mui_text_font&) = delete;

	int get_px() const {
		return px;
	}

	int height() const {    // Line height.
		return line_h;
	}

	int ascent() const {    // Baseline distance from the top.
		return base;
	}

	int width(const std::string& text) const;
	int width(const char* text, size_t len) const;
	// Draw text with its top-left at (x, y). Returns the width drawn.
	int draw(Image_buffer8* buf, const std::string& text, int x, int y, uint8 fg, uint8 bg) const;
	// Shorten text with an ellipsis so it fits max_w.
	std::string elide(const std::string& text, int max_w) const;
	// Word-wrap into lines no wider than max_w ('\n' forces a break).
	std::vector<std::string> wrap(const std::string& text, int max_w) const;

	bool is_ttf() const {
		return ttf != nullptr;
	}

	// The same four operations on UTF-8 text. On a bitmap font the text is first
	// mapped to font bytes (characters the font lacks are dropped or replaced as
	// for exultmsg strings). elide_utf8 and wrap_utf8 return UTF-8 and cut only
	// between characters.
	int                      width_utf8(const std::string& text) const;
	int                      draw_utf8(Image_buffer8* buf, const std::string& text, int x, int y, uint8 fg, uint8 bg) const;
	std::string              elide_utf8(const std::string& text, int max_w) const;
	std::vector<std::string> wrap_utf8(const std::string& text, int max_w) const;

private:
	std::unique_ptr<Shape_file>                              shapes;
	std::shared_ptr<Font>                                    classic;
	std::shared_ptr<Mui_ttf_face>                            ttf;
	int                                                      px     = 0;
	int                                                      line_h = 0;
	int                                                      base   = 0;
	mutable std::map<uint16, std::array<unsigned char, 256>> trans_cache;
	const unsigned char*                                     trans_for(uint8 fg, uint8 bg) const;
	int                                                      measure(const char* text, size_t len, bool utf8) const;
	int                                                      ttf_width(const char* text, size_t len, bool strict) const;
	int         ttf_draw(Image_buffer8* buf, const std::string& text, int x, int y, uint8 fg, uint8 bg, bool strict) const;
	std::string elide_impl(const std::string& text, int max_w, bool utf8) const;
	std::vector<std::string> wrap_impl(const std::string& text, int max_w, bool utf8) const;
};

/*
 *  The 28 themed menu fonts (4 faces x 7 sizes), and with the TrueType option on
 *  (config/video/ttf/enabled) a font at any pixel size for each face whose
 *  TrueType file loaded. A face that fails to load keeps the bitmap font.
 */
class Mui_fonts {
public:
	static Mui_fonts& get();
	// With TrueType on, or the text size not 100%: exactly px (1..Mui_ttf_face::max_px). Otherwise the nearest available size.
	const Mui_text_font* pick(Mui_face face, int px);

	bool using_fallback() const {
		return fallback != nullptr;
	}

	// Switch the TrueType path at run time (the Options row). Fonts already handed out stay valid.
	void set_ttf_enabled(bool on) {
		ttf_on = on;
	}

	bool ttf_enabled() const {
		return ttf_on;
	}

	// True if the face has a TrueType file loaded (loads it on first use).
	bool ttf_available(Mui_face face);
	// The loaded face, or nullptr.
	std::shared_ptr<Mui_ttf_face> ttf_face(Mui_face face);

private:
	Mui_fonts();
	std::vector<std::unique_ptr<Mui_text_font>>   fonts;    // face * sizes + size
	std::unique_ptr<Mui_text_font>                fallback;
	bool                                          ttf_on = false;
	std::array<std::shared_ptr<Mui_ttf_face>, 4>  faces;
	std::array<bool, 4>                           faces_tried{};
	std::map<int, std::unique_ptr<Mui_text_font>> ttf_fonts;    // face * 1024 + px
};

#endif
