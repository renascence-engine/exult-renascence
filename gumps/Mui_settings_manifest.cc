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
#include "Mui_settings_manifest.h"

#include "gamewin.h"
#include "imagewin/imagewin.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <thread>

namespace Mui_manifest {
	// clang-format off
	// Section and group labels are exultmsg ids (0x1270-0x1297 are options-reorg's; the rest are older).
	const std::vector<Node>& nodes() {
		static const std::vector<Node> list = {
			{"game", 0x1270, ""},
			{"game/pace", 0x105F, "game"},
			{"game/combat", 0x1060, "game"},
			{"game/rules", 0x1061, "game"},
			{"game/journal", 0x1275, "game"},
			{"game/startup", 0x104D, "game"},
			{"display", 0x1271, ""},
			{"display/window", 0x1050, "display"},
			{"display/game", 0x1051, "display"},
			{"display/layers", 0x1052, "display"},
			{"look", 0x1272, ""},
			{"look/style", 0x1276, "look"},
			{"look/hud", 0x1062, "look"},
			{"look/windows", 0x1277, "look"},
			{"look/picture", 0x1278, "look"},
			{"look/shortcutbar", 0xEC0, "look"},
			{"look/shortcutbar/bar", 0xEC1, "look/shortcutbar"},
			{"look/shortcutbar/menu", 0xEC2, "look/shortcutbar"},
			{"look/shortcutbar/game", 0xEC3, "look/shortcutbar"},
			{"look/shortcutbar/play", 0xEC4, "look/shortcutbar"},
			{"look/worldmap", 0x11E0, "look"},
			{"graphics", 0x1273, ""},
			{"graphics/preset", 0x1279, "graphics"},
			{"graphics/motion", 0x127A, "graphics"},
			{"graphics/light", 0x1053, "graphics"},
			{"graphics/shadows", 0x1054, "graphics"},
			{"graphics/colour", 0x1055, "graphics"},
			{"graphics/sun", 0x1056, "graphics"},
			{"graphics/weather", 0x1057, "graphics"},
			{"graphics/drops", 0x127B, "graphics"},
			{"sound", 0x1049, ""},
			{"sound/output", 0x1058, "sound"},
			{"sound/music", 0x1059, "sound"},
			{"sound/effects", 0x105A, "sound"},
			{"sound/effects/volumes", 0x10E0, "sound/effects"},
			{"sound/speech", 0x105B, "sound"},
			{"text", 0x1274, ""},
			{"text/text", 0x127C, "text"},
			{"text/readaloud", 0x127D, "text"},
			{"controls", 0x104A, ""},
			{"controls/mouse", 0x105C, "controls"},
			{"controls/gamepad", 0xFD8, "controls"},
			{"controls/touch", 0x105D, "controls"},
			{"controls/keys", 0x105E, "controls"},
			{"advanced", 0x104F, ""},
		};
		return list;
	}
	// One row per setting. Add a new effect here: its place, its cost and what each preset sets it to
	// (low, medium, high, ultra; leave {} for a setting no preset touches).
	const std::vector<Entry>& entries() {
		static const std::vector<Entry> list = {
		{"engine/speed", "game/pace", Cost::free, {}},
		{"engine/autonotes", "game/pace", Cost::free, {}},
		{"engine/gumps_pause", "game/pace", Cost::free, {}},
		{"engine/alternate_drop", "game/pace", Cost::free, {}},
		{"engine/party_walk", "game/pace", Cost::free, {}},
		{"engine/party_commands", "game/pace", Cost::free, {}},
		{"engine/sleep_time", "game/pace", Cost::free, {}},
		{"engine/sleep_length", "game/pace", Cost::free, {}},
		{"engine/text_effect_duration", "game/pace", Cost::free, {}},
		{"engine/show_hits", "game/combat", Cost::free, {}},
		{"engine/combat_mode", "game/combat", Cost::free, {}},
		{"engine/charmed", "game/combat", Cost::free, {}},
		{"engine/difficulty", "game/combat", Cost::free, {}},
		{"engine/enhancements", "game/rules", Cost::free, {}},
		{"engine/cheats", "game/rules", Cost::free, {}},
		{"engine/feeding", "game/rules", Cost::free, {}},
		{"ui/quest_journal_show_all", "game/journal", Cost::free, {}},
		{"ui/quest_journal_hints", "game/journal", Cost::free, {}},
		{"ui/codex", "game/journal", Cost::memory, {}},
		{"ui/codex_stats", "game/journal", Cost::memory, {}},
		{"display/skip_intro", "game/startup", Cost::free, {}},
		{"display/skip_first_scene", "game/startup", Cost::free, {}},
		{"display/extended_intro", "game/startup", Cost::free, {}},
		{"display/android_autolaunch", "game/startup", Cost::free, {}},
		{"video/fullscreen", "display/window", Cost::free, {}},
		{"video/resolution", "display/window", Cost::free, {}},
		{"video/share", "display/window", Cost::free, {}},
		{"video/game_area", "display/game", Cost::free, {}},
		{"video/scaler", "display/game", Cost::gpu, {}},
		{"video/gpu_scaling", "display/game", Cost::gpu, {}},
		{"video/scaling", "display/game", Cost::gpu, {}},
		{"video/fill_mode", "display/game", Cost::free, {}},
		{"video/aspect", "display/game", Cost::free, {}},
		{"video/fill_quality", "display/game", Cost::gpu, {}},
		{"ui/layer_mouse", "display/layers", Cost::gpu, {}},
		{"ui/layer_conversations", "display/layers", Cost::gpu, {}},
		{"ui/layer_gumps", "display/layers", Cost::gpu, {}},
		{"ui/layer_hud_gumps", "display/layers", Cost::gpu, {}},
		{"ui/layer_text_gumps", "display/layers", Cost::gpu, {}},
		{"ui/layer_modal_gumps", "display/layers", Cost::gpu, {}},
		{"ui/layer_text_effects", "display/layers", Cost::gpu, {}},
		{"ui/menu_style", "look/style", Cost::free, {}},
		{"ui/menu_scale", "look/style", Cost::free, {}},
		{"ui/text_scale", "look/style", Cost::free, {}},
		{"ui/menu_opacity", "look/style", Cost::free, {}},
		{"ui/window_style_options", "look/style", Cost::free, {}},
		{"ui/window_style_cheats", "look/style", Cost::free, {}},
		{"ui/window_style_gamemenu", "look/style", Cost::free, {}},
		{"ui/window_style_journey", "look/style", Cost::free, {}},
		{"ui/window_style_journal", "look/style", Cost::free, {}},
		{"ui/window_style_books", "look/style", Cost::free, {}},
		{"ui/window_style_worldmap", "look/style", Cost::free, {}},
		{"ui/window_style_conversation", "look/style", Cost::free, {}},
		{"ui/window_style_inventory", "look/style", Cost::free, {}},
		{"ui/window_style_shortcutbar", "look/style", Cost::free, {}},
		{"display/status_bars", "look/hud", Cost::free, {}},
		{"display/shortcut_bar", "look/hud", Cost::free, {}},
		{"display/outline", "look/hud", Cost::free, {}},
		{"display/hide_missing", "look/hud", Cost::free, {}},
		{"display/paperdolls", "look/windows", Cost::free, {}},
		{"display/paperdoll_style", "look/windows", Cost::free, {}},
		{"display/ring_slots", "look/windows", Cost::free, {}},
		{"ui/item_tooltips", "look/windows", Cost::memory, {}},
		{"display/container_view", "look/windows", Cost::free, {}},
		{"display/health_bars", "look/hud", Cost::cpu, {}},
		{"ui/inventory_group_by", "look/windows", Cost::free, {}},
		{"ui/size", "look/picture", Cost::free, {}},
		{"ui/scale_method", "look/picture", Cost::gpu, {}},
		{"ui/fill_mode", "look/picture", Cost::free, {}},
		{"ui/fill_scaler", "look/picture", Cost::gpu, {}},
		{"ui/palette", "look/picture", Cost::free, {}},
		{"ui/universal", "look/picture", Cost::free, {}},
		{"display/sb_custom", "look/shortcutbar/bar", Cost::free, {}},
		{"display/sb_quick", "look/shortcutbar/bar", Cost::free, {}},
		{"display/sb_place", "look/shortcutbar/bar", Cost::free, {}},
		{"display/sb_mode", "look/shortcutbar/bar", Cost::free, {}},
		{"display/sb_edge", "look/shortcutbar/bar", Cost::free, {}},
		{"display/sb_snap", "look/shortcutbar/bar", Cost::free, {}},
		{"display/sb_menu_1", "look/shortcutbar/menu", Cost::free, {}},
		{"display/sb_menu_2", "look/shortcutbar/menu", Cost::free, {}},
		{"display/sb_menu_3", "look/shortcutbar/menu", Cost::free, {}},
		{"display/sb_game_1", "look/shortcutbar/game", Cost::free, {}},
		{"display/sb_game_2", "look/shortcutbar/game", Cost::free, {}},
		{"display/sb_game_3", "look/shortcutbar/game", Cost::free, {}},
		{"display/sb_game_4", "look/shortcutbar/game", Cost::free, {}},
		{"display/sb_game_5", "look/shortcutbar/game", Cost::free, {}},
		{"display/sb_game_6", "look/shortcutbar/game", Cost::free, {}},
		{"display/sb_play_1", "look/shortcutbar/play", Cost::free, {}},
		{"display/sb_play_2", "look/shortcutbar/play", Cost::free, {}},
		{"display/sb_play_3", "look/shortcutbar/play", Cost::free, {}},
		{"display/sb_play_4", "look/shortcutbar/play", Cost::free, {}},
		{"display/sb_play_5", "look/shortcutbar/play", Cost::free, {}},
		{"display/sb_play_6", "look/shortcutbar/play", Cost::free, {}},
		{"ui/worldmap_enabled", "look/worldmap", Cost::free, {}},
		{"ui/worldmap_markers", "look/worldmap", Cost::free, {}},
		{"ui/worldmap_detail", "look/worldmap", Cost::free, {}},
		{"display/perf_preset", "graphics/preset", Cost::free, {}},
		{"display/perf_suggest", "graphics/preset", Cost::free, {}},
		{"display/smooth_scrolling", "graphics/motion", Cost::cpu, {}},
		{"display/smooth_walking", "graphics/motion", Cost::cpu, {}},
		{"display/smooth_zoom", "graphics/motion", Cost::cpu, {"no", "no", "yes", "yes"}},
		{"display/shaded_light", "graphics/light", Cost::cpu, {"no", "yes", "yes", "yes"}},
		{"display/shaded_brightness", "graphics/light", Cost::cpu, {}},
		{"display/shaded_radius", "graphics/light", Cost::cpu, {}},
		{"display/shaded_ambient", "graphics/light", Cost::cpu, {}},
		{"display/shaded_softness", "graphics/light", Cost::cpu, {}},
		{"display/shaded_shadows", "graphics/shadows", Cost::cpu, {"no", "no", "yes", "yes"}},
		{"display/shaded_shadow_strength", "graphics/shadows", Cost::cpu, {}},
		{"display/shaded_shadow_softness", "graphics/shadows", Cost::cpu, {}},
		{"display/shaded_shadow_cheap", "graphics/shadows", Cost::cpu, {}},
		{"display/shaded_roof_cover", "graphics/shadows", Cost::cpu, {}},
		{"display/shaded_night_tint", "graphics/colour", Cost::cpu, {}},
		{"display/shaded_colour", "graphics/colour", Cost::cpu, {"no", "yes", "yes", "yes"}},
		{"display/shaded_colour_warmth", "graphics/colour", Cost::cpu, {}},
		{"display/sun_tint", "graphics/colour", Cost::free, {"no", "yes", "yes", "yes"}},
		{"display/sun_tint_strength", "graphics/colour", Cost::free, {}},
		{"display/sun_tint_fade", "graphics/colour", Cost::free, {"no", "yes", "yes", "yes"}},
		{"display/lut_look", "graphics/colour", Cost::cpu, {}},
		{"display/lut_strength", "graphics/colour", Cost::cpu, {"100", "100", "100", "100"}},
		{"display/moons", "graphics/light", Cost::cpu, {}},
		{"display/moon_shadows", "graphics/shadows", Cost::cpu, {}},
		{"display/seasons", "graphics/colour", Cost::cpu, {"no", "no", "yes", "yes"}},
		{"display/season_strength", "graphics/colour", Cost::cpu, {}},
		{"display/hires_overlays", "look/hud", Cost::free, {}},
		{"display/relit", "graphics/light", Cost::gpu, {}},
		{"display/hires_conversation_faces", "look/hud", Cost::free, {}},
		{"display/full_body_conversation", "look/hud", Cost::free, {}},
		{"display/shaded_sun", "graphics/sun", Cost::cpu, {"no", "no", "yes", "yes"}},
		{"display/shaded_sun_shade", "graphics/sun", Cost::cpu, {}},
		{"display/shaded_sun_indoor", "graphics/sun", Cost::cpu, {}},
		{"display/shaded_sun_face", "graphics/sun", Cost::cpu, {}},
		{"display/shaded_sun_beams", "graphics/sun", Cost::cpu, {}},
		{"display/shaded_sun_softness", "graphics/sun", Cost::cpu, {}},
		{"display/shaded_sun_reach", "graphics/sun", Cost::cpu, {}},
		{"display/shaded_weather", "graphics/weather", Cost::cpu, {"no", "no", "yes", "yes"}},
		{"display/shaded_cloud_shadows", "graphics/weather", Cost::cpu, {"0", "0", "40", "70"}},
		{"display/shaded_overcast_soften", "graphics/weather", Cost::cpu, {}},
		{"display/shaded_fog", "graphics/weather", Cost::cpu, {}},
		{"display/shaded_fog_scatter", "graphics/weather", Cost::cpu, {}},
		{"display/shaded_lightning_shadows", "graphics/weather", Cost::cpu, {"no", "no", "yes", "yes"}},
		{"display/shaded_precipitation", "graphics/weather", Cost::cpu, {"no", "yes", "yes", "yes"}},
		{"display/roof_weather", "graphics/weather", Cost::cpu, {"no", "no", "yes", "yes"}},
		{"display/weather_drop_size", "graphics/drops", Cost::cpu, {"classic", "classic", "larger", "large"}},
		{"display/weather_drop_density", "graphics/drops", Cost::cpu, {}},
		{"display/weather_drop_speed", "graphics/drops", Cost::cpu, {}},
		{"display/weather_drop_wind", "graphics/drops", Cost::cpu, {}},
		{"display/weather_drop_splashes", "graphics/drops", Cost::cpu, {"no", "no", "no", "yes"}},
		{"audio/mixer", "sound/output", Cost::free, {}},
		{"audio/audio", "sound/output", Cost::free, {}},
		{"audio/sample_rate", "sound/output", Cost::free, {}},
		{"audio/speaker", "sound/output", Cost::free, {}},
		{"audio/music", "sound/music", Cost::free, {}},
		{"audio/looping", "sound/music", Cost::free, {}},
		{"audio/digital_music", "sound/music", Cost::memory, {}},
		{"audio/midi_driver", "sound/music", Cost::free, {}},
		{"audio/midi_settings", "sound/music", Cost::free, {}},
		{"audio/crossfade", "sound/music", Cost::free, {}},
		{"audio/sfx", "sound/effects", Cost::free, {}},
		{"audio/sfx_pack", "sound/effects", Cost::memory, {}},
		{"audio/mod_sounds", "sound/effects", Cost::free, {}},
		{"audio/positional", "sound/effects", Cost::free, {}},
		{"audio/cat_combat", "sound/effects/volumes", Cost::free, {}},
		{"audio/cat_interface", "sound/effects/volumes", Cost::free, {}},
		{"audio/cat_ambience", "sound/effects/volumes", Cost::free, {}},
		{"audio/cat_world", "sound/effects/volumes", Cost::free, {}},
		{"audio/cat_magic", "sound/effects/volumes", Cost::free, {}},
		{"audio/speech", "sound/speech", Cost::free, {}},
		{"display/text_bg", "text/text", Cost::free, {}},
		{"display/fonts", "text/text", Cost::free, {}},
		{"display/language", "text/text", Cost::free, {}},
		{"ui/conversation_scale", "text/text", Cost::free, {}},
		{"ui/conversation_text", "text/text", Cost::free, {}},
		{"ui/ttf", "text/text", Cost::memory, {}},
		{"ui/books_style", "text/text", Cost::free, {}},
		{"ui/books_size", "text/text", Cost::free, {}},
		{"ui/books_face", "text/text", Cost::free, {}},
		{"ui/books_pages", "text/text", Cost::free, {}},
		{"audio/read_aloud", "text/readaloud", Cost::free, {}},
		{"audio/narrator_voice", "text/readaloud", Cost::free, {}},
		{"audio/speak_barks", "text/readaloud", Cost::free, {}},
		{"audio/voice_per_character", "text/readaloud", Cost::free, {}},
		{"audio/tts_pace", "text/readaloud", Cost::free, {}},
		{"audio/tts_creatures", "text/readaloud", Cost::free, {}},
		{"audio/voice_clips", "text/readaloud", Cost::free, {}},
		{"audio/voice_clip_barks", "text/readaloud", Cost::free, {}},
		{"input/doubleclick", "controls/mouse", Cost::free, {}},
		{"input/rightclick_close", "controls/mouse", Cost::free, {}},
		{"input/right_pathfind", "controls/mouse", Cost::free, {}},
		{"input/scroll_mouse", "controls/mouse", Cost::free, {}},
		{"input/mouse3rd", "controls/mouse", Cost::free, {}},
		{"input/fastmouse", "controls/mouse", Cost::free, {}},
		{"input/controller", "controls/gamepad", Cost::free, {}},
		{"input/item_menu", "controls/touch", Cost::free, {}},
		{"input/dpad", "controls/touch", Cost::free, {}},
		{"input/touch_pathfind", "controls/touch", Cost::free, {}},
		};
		return list;
	}

	// clang-format on

	bool is_optional_row(const std::string& ref) {
		return ref == "audio/mod_sounds" || ref == "audio/crossfade" || ref == "audio/positional" || ref == "display/moons"
			   || ref == "display/moon_shadows" || ref == "display/seasons" || ref == "display/season_strength"
			   || ref == "display/relit";
	}

	const Entry* find(const std::string& ref) {
		for (const auto& e : entries()) {
			if (ref == e.ref) {
				return &e;
			}
		}
		return nullptr;
	}

	const char* preset_name(int preset) {
		static const char* const names[] = {"low", "medium", "high", "ultra", "custom"};
		return names[std::clamp(preset, 0, int(preset_custom))];
	}

	int match_preset(const std::function<std::string(const std::string&)>& value_of) {
		for (int p = 0; p < preset_count; p++) {
			bool all = true;
			for (const auto& e : entries()) {
				if (e.preset.empty()) {
					continue;
				}
				if (value_of(e.ref) != e.preset[size_t(p)]) {
					all = false;
					break;
				}
			}
			if (all) {
				return p;
			}
		}
		return preset_custom;
	}

	// Few cores or a very small machine: low. An accelerated renderer with many cores: ultra. Software
	// rendering never goes above high. The rest by cores.
	int suggest_preset(const Machine& m) {
		if (m.cores <= 2) {
			return preset_low;
		}
		if (!m.accelerated) {
			return m.cores >= 6 ? preset_high : preset_medium;
		}
		if (m.cores >= 8) {
			return preset_ultra;
		}
		return m.cores >= 4 ? preset_high : preset_medium;
	}

	// Width and height are rounded down to 64 pixels, so a window drag does not look like a new machine.
	std::string signature(const Machine& m) {
		return std::string(m.accelerated ? "gpu" : "cpu") + ":" + std::to_string(m.cores) + ":" + std::to_string(m.width / 64 * 64)
			   + "x" + std::to_string(m.height / 64 * 64);
	}

	Machine this_machine() {
		Machine m;
		m.cores           = int(std::max(1u, std::thread::hardware_concurrency()));
		Game_window* gwin = Game_window::get_instance();
		if (gwin && gwin->get_win()) {
			Image_window* win = gwin->get_win();
			m.width           = win->get_display_width();
			m.height          = win->get_display_height();
			if (SDL_Window* sw = win->get_screen_window()) {
				if (SDL_Renderer* r = SDL_GetRenderer(sw)) {
					const char* name = SDL_GetRendererName(r);
					m.accelerated    = name && std::string(name) != "software";
				}
			}
		}
		return m;
	}
}    // namespace Mui_manifest
