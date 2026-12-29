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
#ifndef HIRES_OVERLAY_H
#define HIRES_OVERLAY_H
#include "rect.h"
class Gump;

namespace Hires {
	class Assets;
}

/*
 *  Native-resolution painting of the party health display and the shortcut
 *  bar (docs/hires_overlays.md). With config/video/hires_overlays/enabled
 *  set, a hi-res art file present and a style other than Classic, the HUD
 *  gump's paint runs against a Hires_sink that draws into a layer sized to
 *  the gump's display rectangle (kind UiLayerMenus: 1:1 with the screen).
 *  The gump's game-resolution layer stays, empty, so input is unchanged.
 */
namespace Hires_overlay {
	// Is the native path on for this window ("shortcutbar" or "facestats")? Reads the option, the
	// style and whether an art set is available (loaded once per game, one failed open at most).
	bool wanted(const char* window);
	class Canvas;

	// One native pass over gump part `part`, shown at display rectangle (dx, dy, dw, dh); b is the
	// part's game-pixel bounds. While it lives the stock paint code draws into it through Hires_sink.
	class Pass {
	public:
		Pass(Gump* g, int part, int z, const TileRect& b, int dx, int dy, int dw, int dh);
		~Pass();
		Pass(const Pass&)            = delete;
		Pass& operator=(const Pass&) = delete;

		// False: no layer could be made, so the caller paints at game resolution.
		bool ok() const {
			return canvas != nullptr;
		}

	private:
		Canvas* canvas = nullptr;
		long    start  = 0;
	};

	// Hide the native layer(s) of a gump part (the option went off, or the part is empty).
	void hide(Gump* g, int part);
	// Test hook: how many native layers of this gump part are visible now.
	int visible_layers(int part);
	// Destroy a gump's native layers (the gump's layers are being freed).
	void release(Gump* g);
	// The loaded art set (the patch folder's, else the game's), or null when there is none. The hi-res
	// conversation faces (Hires_face.h) read their `faces` rows from it.
	const Hires::Assets* shared_assets();
	// Forget the loaded art set (a game change).
	void reset();
	// Read config/video/hires_overlays/enabled again (the Options row) and repaint the HUD.
	void refresh_config();

	// Test hook: the layer rectangle and art scale of the last pass, for the scenarios.
	struct Report {
		int  dx        = 0;
		int  dy        = 0;
		int  dw        = 0;
		int  dh        = 0;
		int  scale     = 0;    // The art scale chosen, 0 if no sprite was needed
		int  passes    = 0;    // Native passes so far
		int  fallbacks = 0;    // Shapes scaled from the game's own art
		int  sprites   = 0;    // Shapes drawn from the hi-res set
		long total_us  = 0;    // Time in native passes (paint and layer fill), microseconds
		long max_us    = 0;    // The slowest pass
	};

	const Report& report();
	void          clear_report();
}    // namespace Hires_overlay
#endif
