/*
 *  Map-editing: moving or removing a terrain object (an RLE tile that belongs to a chunk's template in u7chunks)
 *  must change the template of its own chunk only. Other chunks that share the template keep their tiles.
 *  This tests the rules the engine uses (Template_to_edit and Terrain_tile_leaves_template in chunkter.h) with a
 *  stand-in template class, since a full game is needed for the rest. Run by "make check".
 */
#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif
#include "chunkter.h"

#include <array>
#include <cstdio>
#include <vector>

static int failures = 0;

static void expect(bool ok, const char* what) {
	if (!ok) {
		std::printf("FAIL: %s\n", what);
		++failures;
	}
}

namespace {
	// Stands in for Chunk_terrain: 256 tiles, each a shape number.
	struct Fake_template {
		std::array<int, 256> tiles{};
		bool                 modified = false;

		Fake_template() = default;

		Fake_template(const Fake_template& other) : tiles(other.tiles), modified(true) {}
	};

	// The chunk grid of a map: the template number of each chunk, as in Game_map::terrain_map.
	struct Fake_map {
		std::vector<Fake_template*> templates;
		int                         cell[2] = {0, 0};

		int users(int tnum) const {
			int n = 0;
			for (const int c : cell) {
				n += c == tnum;
			}
			return n;
		}

		// What the engine does when chunk 'which' leaves or enters a tile.
		Fake_template* edit(int which) {
			const int tnum = Template_to_edit(templates, cell[which], users(cell[which]));
			cell[which]    = tnum;
			return templates[tnum];
		}

		~Fake_map() {
			for (auto* t : templates) {
				delete t;
			}
		}
	};

	constexpr int wall = 200;
	constexpr int tile = 5 * 16 + 4;
}    // namespace

int main() {
	// Two chunks share template 0, which has a wall at the tile.
	{
		Fake_map m;
		m.templates.push_back(new Fake_template);
		m.templates[0]->tiles[tile] = wall;
		// Drag the wall out of chunk 0: remove the tile from chunk 0's template ...
		m.edit(0)->tiles[tile] = 0;
		expect(m.cell[0] != m.cell[1], "the dragged chunk has its own template");
		expect(m.templates[m.cell[0]]->tiles[tile] == 0, "wall is gone from the dragged chunk");
		expect(m.templates[m.cell[1]]->tiles[tile] == wall, "chunk sharing the template keeps its wall");
		expect(m.templates[m.cell[0]]->modified, "the copy is saved");
		// ... and put it down in chunk 1 at another tile.
		m.edit(1)->tiles[9 * 16 + 9] = wall;
		expect(m.templates[m.cell[1]]->tiles[9 * 16 + 9] == wall, "wall is at the drop tile");
		expect(m.templates[m.cell[0]]->tiles[9 * 16 + 9] == 0, "the other chunk has no wall at the drop tile");
		expect(m.templates[m.cell[0]]->tiles[tile] == 0, "the other chunk's tile stays removed");
		// The chunks have their own templates now: more edits make no more copies.
		const size_t n      = m.templates.size();
		m.edit(0)->tiles[1] = wall;
		m.edit(1)->tiles[1] = wall;
		expect(m.templates.size() == n, "no copies of templates that are not shared");
	}
	// A template of one chunk is edited in place.
	{
		Fake_map m;
		m.templates.push_back(new Fake_template);
		m.templates.push_back(new Fake_template);
		m.cell[1]              = 1;
		m.edit(0)->tiles[tile] = wall;
		expect(m.templates.size() == 2 && m.cell[0] == 0, "single user: edited in place");
	}
	// The start of a drag takes the tile out of the template only when map-editing.
	expect(Terrain_tile_leaves_template(false, false), "deleting leaves the template");
	expect(Terrain_tile_leaves_template(false, true), "deleting leaves the template when map-editing");
	expect(!Terrain_tile_leaves_template(true, false), "stock: taking out without deleting keeps the tile");
	expect(Terrain_tile_leaves_template(true, true), "map-editing: taking it out for a drag leaves the template");
	return failures ? 1 : 0;
}
