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
#ifndef HIRES_ASSETS_H
#define HIRES_ASSETS_H
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <tuple>
#include <vector>

/*
 *  The hi-res overlay art set (docs/hires_overlays.md). Pure: no SDL, no
 *  game state. A set is a FLEX file: record 0 is the 256-entry RGBA palette
 *  (index 255 is transparent), record 1 the manifest text, and every other
 *  record one sprite. A manifest row is
 *      source shape frame scale record
 *  with source one of shapes, gumps, paperdol, sprites, faces, exult, game, shortcut, bodies.
 *  A sprite record is  u16 w, u16 h, s16 hotx, s16 hoty  (all little
 *  endian, in art pixels at the entry's scale), then w*h palette indices
 *  packed with PackBits.
 *
 *  Faces (hi-res conversation portraits, docs/hires_conversation_portraits.md) extend this: a sprite
 *  record whose width has bit 15 set carries its own palette, u8 n (1-254) then n x R,G,B,A, between
 *  the header and the PackBits data; its indices run 0..n-1 and 255 is transparent. The `faces`
 *  source may use scales 1-32 (the other sources 1-8).
 *
 *  Bodies (full-body portraits, docs/full_body_portraits.md) are the same as faces, in a file of their own,
 *  hires_bodies.flx: `bodies <face shape> <frame> <scale> <record>`, scales 1-32, own-palette records.
 */
namespace Hires {
	struct Sprite {
		int                  w    = 0;
		int                  h    = 0;
		int                  hotx = 0;    // The shape's origin inside the sprite, art pixels.
		int                  hoty = 0;
		std::vector<uint8_t> px;    // w*h palette indices; 255 is transparent.
	};

	// The nearest of the available scales to a display ratio (layer pixels per
	// game pixel); on a tie the larger. 0 when none is available.
	int nearest_scale(float ratio, const std::vector<int>& available);
	// PackBits decode into exactly `want` bytes; false on a short or overlong stream.
	bool unpack_bits(const uint8_t* in, size_t len, size_t want, std::vector<uint8_t>& out);
	// Scale2x (k 2), Scale3x (k 3) or Scale2x twice (k 4): the AdvanceMAME pixel-art scalers, which never
	// blend, so the result holds only the source's palette indices. Other k: an empty sprite.
	Sprite pixel_scale(const Sprite& s, int k);
	// A sprite resampled (nearest) by factor num/den, keeping its origin on the same art point.
	Sprite resample(const Sprite& s, int num, int den);

	class Assets {
	public:
		// Parse a whole FLEX file. False (and the set stays empty) when it is truncated or malformed.
		bool load(std::vector<uint8_t> data);

		bool empty() const {
			return rows.empty();
		}

		// The RGBA palette as ARGB words, 256 entries; 0 for a transparent index.
		const uint32_t* palette() const {
			return pal;
		}

		// The scales that have at least one sprite, ascending; with a source, only that source's.
		std::vector<int> scales() const;
		std::vector<int> scales(int source) const;
		bool             has(int source, int shape, int frame, int scale) const;
		// Decode a sprite. False when there is no row or the record is damaged.
		bool find(int source, int shape, int frame, int scale, Sprite& out) const;
		// Like find, but also accepts a record with its own palette. `pal` gets the 256 ARGB words the
		// sprite's indices refer to: its own, or the set's for a plain record.
		bool find_own(int source, int shape, int frame, int scale, Sprite& out, uint32_t* pal) const;
		// Source file name <-> number (the ShapeFile enum order); -1 when unknown.
		static int         source_from_name(const std::string& name);
		static const char* source_name(int source);

	private:
		using Key = std::tuple<int, int, int, int>;
		std::vector<uint8_t>                   blob;
		std::vector<std::pair<size_t, size_t>> recs;    // offset, size
		std::map<Key, size_t>                  rows;    // key -> record
		uint32_t                               pal[256] = {};
	};
}    // namespace Hires
#endif
