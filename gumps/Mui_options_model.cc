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

#include "Mui_options_model.h"

#include "Audio.h"
#include "AudioOptions_gump.h"
#include "Configuration.h"
#include "Controller.h"
#include "Custom_bar.h"
#include "Enabled_button.h"
#include "GameDisplayOptions_gump.h"
#include "GameEngineOptions_gump.h"
#include "Gump_ToggleButton.h"
#include "Gump_button.h"
#include "Hires_overlay.h"
#include "InputOptions_gump.h"
#include "Mui_font.h"
#include "Mui_item_tip.h"
#include "Mui_router.h"
#include "Mui_settings_manifest.h"
#include "Mui_theme.h"
#include "Mui_world_map.h"
#include "Shortcut_layout.h"
#include "Tts.h"
#include "UIOptions_gump.h"
#include "VideoOptions_gump.h"
#include "actors.h"
#include "audiomix.h"
#include "codexlog.h"
#include "effects.h"
#include "environment.h"
#include "game.h"
#include "gameclk.h"
#include "gamewin.h"
#include "ibuf8.h"
#include "items.h"
#include "lut_look.h"
#include "seasons.h"
#include "shadedlight.h"
#include "smoothzoom.h"
#include "sound_categories.h"
#include "worldmap.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <sstream>
#include <tuple>

namespace {
	// Classic toggle callbacks repaint their gump; while the model changes a
	// value that paint goes to this off-screen buffer and is thrown away.
	Image_buffer8* scratch_buffer() {
		static std::unique_ptr<Image_buffer> scratch;
		static int                           scratch_w = 0;
		static int                           scratch_h = 0;
		Game_window*                         gwin      = Game_window::get_instance();
		const int                            w         = std::max(1, gwin->get_width());
		const int                            h         = std::max(1, gwin->get_height());
		if (!scratch || scratch_w != w || scratch_h != h) {
			scratch   = gwin->get_win()->create_buffer(w, h);
			scratch_w = w;
			scratch_h = h;
		}
		return static_cast<Image_buffer8*>(scratch.get());
	}

	std::string msg(unsigned id) {
		const char* s = id ? get_text_msg(id - unsigned(msg_file_start)) : nullptr;
		return s ? s : "";
	}

	// Classic labels end in ':' and sub-settings start with spaces.
	std::string clean_label(const std::string& s) {
		size_t b = s.find_first_not_of(' ');
		if (b == std::string::npos) {
			return {};
		}
		size_t e = s.find_last_not_of(" :");
		if (e == std::string::npos || e < b) {
			return {};
		}
		std::string out = s.substr(b, e - b + 1);
		out[0]          = char(std::toupper(static_cast<unsigned char>(out[0])));
		return out;
	}

	bool is_indented(unsigned id) {
		const std::string s = msg(id);
		return !s.empty() && s[0] == ' ';
	}

	// The choice of a numeric config row nearest to n.
	int config_index_near(const Mui_options_model::Row& r, long n) {
		int  best      = 0;
		long best_dist = -1;
		for (size_t i = 0; i < r.config_values.size(); i++) {
			const long d = std::labs(std::strtol(r.config_values[i].c_str(), nullptr, 10) - n);
			if (best_dist < 0 || d < best_dist) {
				best      = int(i);
				best_dist = d;
			}
		}
		return best;
	}
}    // namespace

Mui_options_model::Mui_options_model(Tab t) : which(t), table(build_table(t)) {
	create();
	refresh();
	mark_baseline();
}

Mui_options_model::~Mui_options_model() = default;

const char* Mui_options_model::tab_key(Tab t) {
	static const char* keys[] = {"video", "audio", "engine", "display", "input", "ui"};
	const int          i      = int(t);
	return i >= 0 && i < int(Tab::count) ? keys[i] : "";
}

/*
 *  The rows of each page, in the order of the classic screen. Labels are
 *  the exultmsg ids the classic paint() uses; keys are the config keys the
 *  classic save_settings() writes.
 */

std::vector<Mui_options_model::Row> Mui_options_model::build_table(Tab t) {
	using R  = Row;
	auto row = [](const char* id, int button, unsigned label, unsigned help, const char* keys, Apply apply = Apply::now,
				  Kind kind = Kind::choice, bool pending = false) {
		R r;
		r.id      = id;
		r.button  = button;
		r.label   = label;
		r.help    = help;
		r.keys    = keys;
		r.apply   = apply;
		r.kind    = kind;
		r.pending = pending;
		r.indent  = label && is_indented(label);
		return r;
	};
	std::vector<R> rows;
	switch (t) {
	case Tab::video: {
		using G = VideoOptions_gump;
		rows    = {
                row("fullscreen", G::id_fullscreen, 0x68C, 0xC40, "config/video/fullscreen"),
                row("resolution", G::id_resolution, 0x68E, 0xC41,
					   "config/video/display/width config/video/display/height config/video/window/display/width "
						  "config/video/window/display/height"),
                row("scaler", G::id_scaler, 0x690, 0xC42, "config/video/scale_method"),
                row("gpu_scaling", -1, 0x1240, 0x1241, "config/video/scaler_gpu", Apply::restart),
                row("scaling", G::id_scaling, 0x691, 0xC43, "config/video/scale"),
                row("game_area", G::id_game_resolution, 0x692, 0xC44, "config/video/game/width config/video/game/height"),
                row("fill_quality", G::id_fill_scaler, 0x693, 0xC45, "config/video/fill_scaler"),
                row("fill_mode", G::id_fill_mode, 0x694, 0xC46, "config/video/fill_mode"),
                row("aspect", G::id_has_ac, 0x695, 0xC47, "config/video/fill_mode"),
                row("share", G::id_share_settings, 0x696, 0xC48, "config/video/share_video_settings"),
        };
		// GPU scaling (feature/gpu-scaling): Automatic uses the SDL GPU renderer when there is one, Off keeps the CPU path.
		{
			const auto gpu      = std::find_if(rows.begin(), rows.end(), [](const R& x) {
                return x.id == "gpu_scaling";
            });
			gpu->config_labels  = {msg(0x1242), msg(0x1243)};
			gpu->config_values  = {"auto", "no"};
			gpu->config_default = "auto";
			gpu->indent         = true;
		}
		break;
	}
	case Tab::audio: {
		using G = AudioOptions_gump;
		rows    = {
                row("mixer", G::id_mixer, 0xC31, 0xC49, "config/audio/effects/sfx_volume config/audio/speech/speech_volume",
					   Apply::now, Kind::action),
                row("audio", G::id_audio_enabled, 0x614, 0xC4A, "config/audio/enabled"),
                row("sample_rate", G::id_sample_rate, 0x615, 0xC4B, "config/audio/sample_rate"),
                row("speaker", G::id_speaker_type, 0x616, 0xC4C, "config/audio/stereo"),
                row("music", G::id_music_enabled, 0x617, 0xC4D, "config/audio/midi/enabled"),
                row("looping", G::id_music_looping, 0x618, 0xC4E, "config/audio/midi/looping"),
                row("digital_music", G::id_music_digital, 0x619, 0xC4F, "config/audio/midi/use_oggs"),
                row("midi_driver", G::id_midi_driver, 0x61A, 0xC50, "config/audio/midi/driver"),
                row("midi_settings", G::id_advanced, 0xC32, 0xC51, "config/audio/midi", Apply::now, Kind::action),
                row("sfx", G::id_sfx_enabled, 0x61B, 0xC52, "config/audio/effects/enabled config/audio/effects/midi"),
                row("sfx_pack", G::id_sfx_pack, 0x61C, 0xC53, "config/disk/game/*/waves config/audio/effects/convert"),
                row("speech", G::id_speech_enabled, 0x61D, 0xC54, "config/audio/speech/enabled config/audio/speech/with_subs"),
                row("read_aloud", -1, 0x1002, 0x1003, "config/audio/tts/enabled"),
                row("narrator_voice", -1, 0x1006, 0x1007, "config/audio/tts/voice"),
                row("voice_per_character", -1, 0x100D, 0x100E, "config/audio/tts/voice_per_character"),
                row("tts_pace", -1, 0x100F, 0x1010, "config/audio/tts/rate"),
                row("tts_creatures", -1, 0x1011, 0x1012, "config/audio/tts/creatures"),
                row("voice_clips", -1, 0x13D0, 0x13D1, "config/audio/voice/enabled"),
                row("voice_clip_barks", -1, 0x13D2, 0x13D3, "config/audio/voice/barks"),
        };
		for (size_t k = rows.size() - 8; k < rows.size(); k++) {    // The read-aloud and voice clip rows.
			rows[k].native_key = rows[k].keys;
			rows[k].indent     = k != rows.size() - 8;
		}
		rows.push_back(row("speak_barks", -1, 0x100B, 0x100C, "config/audio/tts/barks"));
		rows.back().native_key = rows.back().keys;
		rows.back().indent     = true;
		// The two action rows belong to the rows above them.
		rows[8].indent = true;
		// Original sounds or the mod's, only if a mod provides sound effects.
		if (Audio::get_ptr() && Audio::get_ptr()->has_mod_sounds() && !Game_window::get_instance()->is_in_exult_menu()) {
			R mod              = row("mod_sounds", -1, 0xE23, 0xE24, "config/audio/effects/mod_sounds");
			mod.config_labels  = {msg(0xE25), Sound_map::mod_name().empty() ? msg(0xE26) : Sound_map::mod_name()};
			mod.config_values  = {"no", "yes"};
			mod.config_default = "yes";
			const auto pack    = std::find_if(rows.begin(), rows.end(), [](const R& x) {
                return x.id == "sfx_pack";
            });
			rows.insert(pack + 1, std::move(mod));
		}
		// Music crossfade and positional sound (feature/audio-mix): each row shows when the game or mod ships its data
		// file (or its option is already on), so an Options window with no such data is the stock one.
		{
			auto audio_switch = [&row](const char* id, unsigned label, unsigned help, const char* key) {
				R r              = row(id, -1, label, help, key);
				r.config_labels  = {GumpStrings::Disabled(), GumpStrings::Enabled()};
				r.config_values  = {"no", "yes"};
				r.config_default = "no";
				return r;
			};
			const auto wanted = [](const char* file, const char* key) {
				std::string v;
				config->value(key, v, "no");
				return v == "yes" || U7exists(file);
			};
			if (wanted("<PATCH>/music_states.txt", "config/audio/crossfade/enabled")) {
				rows.push_back(audio_switch("crossfade", 0x12F0, 0x12F1, "config/audio/crossfade/enabled"));
			}
			if (wanted("<PATCH>/positional_sound.txt", "config/audio/positional/enabled")) {
				rows.push_back(audio_switch("positional", 0x12F2, 0x12F3, "config/audio/positional/enabled"));
			}
		}
		// Volume by type (feature/sound-categories): one 0-100% slider per sound category, under Sound effects.
		{
			static const char* const names[] = {"combat", "interface", "ambience", "world", "magic"};
			std::vector<R>           vols;
			for (unsigned i = 0; i < 5; i++) {
				R v
						= row(("cat_" + std::string(names[i])).c_str(), -1, 0x10E1 + i, 0x10E6 + i,
							  ("config/audio/categories/" + std::string(names[i])).c_str());
				for (int pc = 0; pc <= 100; pc += 5) {
					v.config_labels.push_back(std::to_string(pc) + "%");
					v.config_values.push_back(std::to_string(pc));
				}
				v.config_default = "100";
				v.indent         = true;
				vols.push_back(std::move(v));
			}
			const auto sfx = std::find_if(rows.begin(), rows.end(), [](const R& x) {
				return x.id == "sfx";
			});
			rows.insert(sfx + 1, vols.begin(), vols.end());
		}
		break;
	}
	case Tab::engine: {
		using G = GameEngineOptions_gump;
		rows    = {
                row("autonotes", G::id_allow_autonotes, 0x62A, 0xC55, "config/gameplay/allow_autonotes"),
                row("gumps_pause", G::id_gumps_pause, 0x11C0, 0x11C1, "config/gameplay/gumps_dont_pause_game"),
                row("alternate_drop", G::id_alternate_drop, 0x62C, 0xC57, "config/gameplay/alternate_drop"),
                row("party_walk", G::id_party_walk, 0x1340, 0x1341, "config/gameplay/party_formation/walk"),
                row("party_commands", G::id_party_commands, 0x1342, 0x1343, "config/gameplay/party_formation/commands"),
                row("sleep_time", G::id_sleep_time, 0x1370, 0x1371, "config/gameplay/sleep_time/enabled"),
                row("sleep_length", G::id_sleep_length, 0x1372, 0x1373, "config/gameplay/sleep_time/seconds"),
                row("speed", G::id_frames, 0x62D, 0xC58, "config/video/fps"),
                row("show_hits", G::id_show_hits, 0x62E, 0xC59, "config/gameplay/combat/show_hits"),
                row("combat_mode", G::id_mode, 0x62F, 0xC5A, "config/gameplay/combat/mode"),
                row("charmed", G::id_charmDiff, 0x630, 0xC5B, "config/gameplay/combat/charmDifficulty"),
                row("difficulty", G::id_difficulty, 0x631, 0xC5C, "config/gameplay/combat/difficulty"),
                row("enhancements", G::id_enhancements, 0x634, 0xC5D, "config/gameplay/enhancements"),
                row("cheats", G::id_cheats, 0x632, 0xC5E, "config/gameplay/cheat"),
                row("feeding", G::id_feeding, 0x633, 0xC5F, "config/gameplay/feeding"),
        };
		rows.back().indent = true;
		{
			// Floating text duration (fix/floating-text-duration, text_effect_ticks.h): no classic screen, so the row
			// keeps its own config key. 100 is stock.
			R r = row("text_effect_duration", -1, 0x1490, 0x1491, "config/gameplay/text_effect_duration");
			for (int v = 100; v <= 400; v += 25) {
				r.config_labels.push_back(v == 100 ? std::string("100% (stock)") : std::to_string(v) + "%");
				r.config_values.push_back(std::to_string(v));
			}
			r.config_default = "100";
			auto at          = std::find_if(rows.begin(), rows.end(), [](const R& x) {
                return std::string(x.id) == "sleep_length";
            });
			rows.insert(at + 1, std::move(r));
		}
		break;
	}
	case Tab::display: {
		using G = GameDisplayOptions_gump;
		rows    = {
                row("status_bars", G::id_facestats, 0x5C8, 0xC60, "config/gameplay/facestats"),
                row("shortcut_bar", G::id_sc_enabled, 0x5C9, 0xC61, "config/shortcutbar/use_shortcutbar"),
                row("outline", G::id_sc_outline, 0x5CA, 0xC62, "config/shortcutbar/use_outline_color"),
                row("hide_missing", G::id_sb_hide_missing, 0x5CB, 0xC63, "config/shortcutbar/hide_missing_items"),
                row("text_bg", G::id_text_bg, 0x5CC, 0xC64, "config/gameplay/textbackground"),
                row("smooth_scrolling", G::id_smooth_scrolling, 0x5CD, 0xC65, "config/gameplay/smooth_scrolling"),
                row("smooth_walking", G::id_smooth_walking, 0x1250, 0x1251, "config/gameplay/smooth_walking"),
                row("skip_intro", G::id_menu_intro, 0x5CE, 0xC66, "config/gameplay/skip_splash", Apply::restart),
                row("skip_first_scene", G::id_usecode_intro, 0x5CF, 0xC67, "config/gameplay/skip_intro", Apply::restart),
                row("extended_intro", G::id_extended_intro, 0x5D0, 0xC68, "config/gameplay/extended_intro", Apply::restart),
                row("paperdolls", G::id_paperdolls, 0x5D1, 0xC69, "config/gameplay/bg_paperdolls"),
                row("android_autolaunch", G::id_android_autolaunch, 0x5D2, 0xC6A, "", Apply::restart),
                row("language", G::id_language, 0x5D3, 0xC6B, "config/gameplay/language"),
                row("fonts", G::id_fonts, 0x5D8, 0xC6C, "config/gameplay/fonts"),
                row("container_view", G::id_container_view, 0x6D6, 0xD94, "config/gameplay/container_view"),
                row("health_bars", G::id_health_bars, 0x1360, 0x1361, "config/gameplay/combat/health_bars"),
        };
		// Shaded light has no classic screen: these rows keep their own
		// config key. Only the on/off option waits for a restart; the
		// others are read again when applied.
		auto config_row = [&row](const char* id, unsigned label, unsigned help, const char* key, Apply apply,
								 std::vector<std::string> labels, std::vector<std::string> values, const char* def) {
			R r              = row(id, -1, label, help, key, apply);
			r.config_labels  = std::move(labels);
			r.config_values  = std::move(values);
			r.config_default = def;
			return r;
		};
		auto on_off = [&config_row](const char* id, unsigned label, unsigned help, const char* key, Apply apply, const char* def) {
			return config_row(id, label, help, key, apply, {GumpStrings::Disabled(), GumpStrings::Enabled()}, {"no", "yes"}, def);
		};
		auto percent = [&config_row](
							   const char* id, unsigned label, unsigned help, const char* key, int lo, int hi, int step,
							   const char* def = "100") {
			std::vector<std::string> labels;
			std::vector<std::string> values;
			for (int v = lo; v <= hi; v += step) {
				labels.push_back(std::to_string(v) + "%");
				values.push_back(std::to_string(v));
			}
			return config_row(id, label, help, key, Apply::now, std::move(labels), std::move(values), def);
		};
		auto count = [&config_row](
							 const char* id, unsigned label, unsigned help, const char* key, int lo, int hi, int step,
							 const char* def) {
			std::vector<std::string> labels;
			std::vector<std::string> values;
			for (int v = lo; v <= hi; v += step) {
				labels.push_back(std::to_string(v));
				values.push_back(std::to_string(v));
			}
			return config_row(id, label, help, key, Apply::now, std::move(labels), std::move(values), def);
		};
		// The modern paperdoll (feature/paperdolls): its style and the number of ring slots. Classic and 2 are stock.
		rows.push_back(config_row(
				"paperdoll_style", 0xF00, 0xF01, "config/gameplay/paperdoll/style", Apply::now, {msg(0xF04), msg(0xF05)},
				{"classic", "themed"}, "classic"));
		rows.push_back(count("ring_slots", 0xF02, 0xF03, "config/gameplay/paperdoll/ring_slots", 2, 6, 1, "2"));
		rows.push_back(on_off("shaded_light", 0xD95, 0xD96, "config/video/shaded_light/enabled", Apply::restart, "no"));
		rows.push_back(percent("shaded_brightness", 0xD97, 0xD98, "config/video/shaded_light/brightness", 0, 200, 10));
		rows.push_back(percent("shaded_radius", 0xD99, 0xD9A, "config/video/shaded_light/radius", 50, 200, 10));
		rows.push_back(percent("shaded_ambient", 0xD9B, 0xD9C, "config/video/shaded_light/ambient", 0, 200, 10));
		rows.push_back(percent("shaded_softness", 0xD9D, 0xD9E, "config/video/shaded_light/softness", 10, 200, 10));
		rows.push_back(on_off("shaded_shadows", 0xD9F, 0xDA0, "config/video/shaded_light/shadows", Apply::now, "yes"));
		rows.push_back(percent("shaded_shadow_strength", 0xDA1, 0xDA2, "config/video/shaded_light/shadow_strength", 0, 100, 10));
		rows.push_back(percent("shaded_shadow_softness", 0xDA3, 0xDA4, "config/video/shaded_light/shadow_softness", 0, 200, 10));
		rows.push_back(count("shaded_shadow_cheap", 0xE0F, 0xE10, "config/video/shaded_light/shadow_cheap", 0, 64, 4, "8"));
		rows.push_back(percent("shaded_night_tint", 0xDA5, 0xDA6, "config/video/shaded_light/night_tint", 0, 100, 10, "0"));
		rows.push_back(on_off("shaded_colour", 0xE11, 0xE12, "config/video/shaded_light/colour", Apply::now, "yes"));
		rows.push_back(percent("shaded_colour_warmth", 0xE13, 0xE14, "config/video/shaded_light/colour_warmth", 0, 100, 10, "50"));
		rows.push_back(on_off("shaded_roof_cover", 0xE0D, 0xE0E, "config/video/shaded_light/roof_cover", Apply::now, "yes"));
		rows.push_back(on_off("shaded_sun", 0xDFF, 0xE00, "config/video/shaded_light/sun/enabled", Apply::now, "yes"));
		rows.push_back(percent("shaded_sun_shade", 0xE01, 0xE02, "config/video/shaded_light/sun/shade", 0, 100, 2, "22"));
		rows.push_back(percent("shaded_sun_indoor", 0xE03, 0xE04, "config/video/shaded_light/sun/indoor", 0, 100, 2, "18"));
		rows.push_back(percent("shaded_sun_face", 0xE05, 0xE06, "config/video/shaded_light/sun/face", 0, 100, 10, "50"));
		rows.push_back(percent("shaded_sun_beams", 0xE07, 0xE08, "config/video/shaded_light/sun/beams", 0, 100, 10));
		rows.push_back(percent("shaded_sun_softness", 0xE09, 0xE0A, "config/video/shaded_light/sun/softness", 0, 200, 10));
		rows.push_back(count("shaded_sun_reach", 0xE0B, 0xE0C, "config/video/shaded_light/sun/reach", 0, 12, 1, "5"));
		rows.push_back(on_off("shaded_weather", 0xE15, 0xE16, "config/video/shaded_light/weather/enabled", Apply::now, "yes"));
		rows.push_back(
				percent("shaded_cloud_shadows", 0xE17, 0xE18, "config/video/shaded_light/weather/cloud_shadows", 0, 100, 10, "40"));
		rows.push_back(percent(
				"shaded_overcast_soften", 0xE19, 0xE1A, "config/video/shaded_light/weather/overcast_soften", 0, 100, 10, "50"));
		rows.push_back(percent("shaded_fog", 0xE1B, 0xE1C, "config/video/shaded_light/weather/fog", 0, 200, 10));
		rows.push_back(percent("shaded_fog_scatter", 0xE1D, 0xE1E, "config/video/shaded_light/weather/fog_scatter", 0, 200, 10));
		rows.push_back(
				on_off("shaded_lightning_shadows", 0xE1F, 0xE20, "config/video/shaded_light/weather/lightning_shadows", Apply::now,
					   "yes"));
		rows.push_back(
				on_off("shaded_precipitation", 0xE21, 0xE22, "config/video/shaded_light/weather/precipitation", Apply::now, "yes"));
		// Larger rain and snow (weatherdrops.h); Classic size and the defaults leave the stock drops.
		rows.push_back(config_row(
				"weather_drop_size", 0x1120, 0x1121, "config/video/weather_drops/size", Apply::now,
				{msg(0x1122), msg(0x1123), msg(0x1124)}, {"classic", "larger", "large"}, "classic"));
		rows.push_back(percent("weather_drop_density", 0x1125, 0x1126, "config/video/weather_drops/density", 25, 300, 25));
		rows.push_back(percent("weather_drop_speed", 0x1127, 0x1128, "config/video/weather_drops/speed", 25, 300, 25));
		rows.push_back(percent("weather_drop_wind", 0x1129, 0x112A, "config/video/weather_drops/wind", 0, 200, 25));
		rows.push_back(on_off("weather_drop_splashes", 0x112B, 0x112C, "config/video/weather_drops/splashes", Apply::now, "no"));
		// The view eases closer in towns and further out in the wilds (smoothzoom.h); needs the mod's zoom_regions.txt.
		rows.push_back(on_off("smooth_zoom", 0x1260, 0x1261, "config/video/smooth_zoom", Apply::now, "no"));
		// The sun's colour through the day and the lamp light fade (sun_tint.h); off is stock.
		rows.push_back(on_off("sun_tint", 0x1210, 0x1211, "config/video/sun_tint/enabled", Apply::now, "no"));
		rows.push_back(percent("sun_tint_strength", 0x1212, 0x1213, "config/video/sun_tint/strength", 10, 100, 10, "60"));
		rows.push_back(on_off("sun_tint_fade", 0x1214, 0x1215, "config/video/sun_tint/fade", Apply::now, "yes"));
		// Rain and snow kept off sheltered tiles (environment_core.h); off is stock.
		rows.push_back(on_off("roof_weather", 0x1300, 0x1301, "config/video/roof_map/weather", Apply::now, "no"));
		// A colour look (lut_look.h): one of the bundled .cube tables or one in <PATCH>/luts; none is stock.
		{
			std::vector<std::string> look_labels{msg(0x1314)};
			std::vector<std::string> look_values{"none"};
			int                      look_count = 0;
			const char* const*       look_names = Lut_look::Bundled_names(look_count);
			for (int i = 0; i < look_count; i++) {
				look_labels.push_back(msg(0x1315 + unsigned(i)));
				look_values.push_back(look_names[i]);
			}
			rows.push_back(config_row(
					"lut_look", 0x1310, 0x1311, "config/video/lut/file", Apply::now, std::move(look_labels), std::move(look_values),
					"none"));
		}
		rows.push_back(percent("lut_strength", 0x1312, 0x1313, "config/video/lut/strength", 0, 100, 10));
		// The moons (moons_core.h) have their data in Black Gate only.
		if (Game::get_game_type() == BLACK_GATE) {
			rows.push_back(on_off("moons", 0x1320, 0x1321, "config/video/moons/enabled", Apply::now, "no"));
			rows.push_back(on_off("moon_shadows", 0x1322, 0x1323, "config/video/moons/shadows", Apply::now, "yes"));
		}
		// Hi-res overlays (Hires_overlay.h): the party display and the shortcut bar at the screen's resolution,
		// in Enhanced and Modern; Classic ignores the key.
		rows.push_back(on_off("hires_overlays", 0x1380, 0x1381, "config/video/hires_overlays/enabled", Apply::now, "no"));
		// Relit light (imagewin/relit, relit_data.h): the GPU light, from hd_lights.txt [bg] or [si]. Read at start-up.
		rows.push_back(on_off("relit", 0x13C0, 0x13C1, "config/video/relit/mode", Apply::restart, "no"));
		// Hi-res conversation faces (Hires_face.h): all three styles.
		rows.push_back(on_off(
				"hires_conversation_faces", 0x1480, 0x1481, "config/video/hires_overlays/conversation_faces", Apply::now, "no"));
		// Full-body portraits (Hires_body.h): Enhanced and Modern only.
		rows.push_back(on_off(
				"full_body_conversation", 0x14A0, 0x14A1, "config/video/hires_overlays/full_body_conversation", Apply::now, "no"));
		// The seasons (seasons_core.h) have their data in Serpent Isle only.
		if (Game::get_game_type() == SERPENT_ISLE) {
			rows.push_back(on_off("seasons", 0x1330, 0x1331, "config/video/seasons/enabled", Apply::now, "no"));
			rows.push_back(percent("season_strength", 0x1332, 0x1333, "config/video/seasons/strength", 0, 100, 10));
		}
		// The performance preset and its machine suggestion (options-reorg, Mui_settings_manifest.cc). The preset row shows
		// the preset every preset row matches, or Custom; choosing one sets those rows.
		rows.push_back(config_row(
				"perf_preset", 0x1284, 0x1285, "config/video/perf_preset", Apply::now,
				{msg(0x127F), msg(0x1280), msg(0x1281), msg(0x1282), msg(0x1283)}, {"low", "medium", "high", "ultra", "custom"},
				"custom"));
		rows.push_back(on_off("perf_suggest", 0x1286, 0x1287, "config/video/perf_suggest", Apply::now, "yes"));
		// The shortcut bar section: Customise, the quick slots, the place, and one choice per icon slot of
		// each zone (the order of the slots is the order of the icons). Saved per game.
		{
			const std::string g = Custom_bar::game_name();
			rows.push_back(on_off("sb_custom", 0xEC8, 0xEC9, Bar_layout::game_key(g, "custom").c_str(), Apply::now, "no"));
			rows.push_back(on_off("sb_quick", 0xECA, 0xECB, Bar_layout::game_key(g, "quick").c_str(), Apply::now, "no"));
			rows.push_back(config_row(
					"sb_place", 0xECC, 0xECD, Bar_layout::game_key(g, "place").c_str(), Apply::now,
					{msg(0xECE), msg(0xECF), msg(0xED0)}, {"own", "dock", "reset"}, "own"));
			// Floating bar (v2): how it moves, the edge it docks to, and snapping on release.
			rows.push_back(config_row(
					"sb_mode", 0xEF6, 0xEFF, Bar_layout::game_key(g, "mode").c_str(), Apply::now, {msg(0xEF9), msg(0xEFA)},
					{"fixed", "floating"}, "fixed"));
			rows.push_back(config_row(
					"sb_edge", 0xEF7, 0xEFF, Bar_layout::game_key(g, "edge").c_str(), Apply::now,
					{msg(0xEFB), msg(0xEFC), msg(0xEFD), msg(0xEFE)}, {"top", "bottom", "left", "right"}, "top"));
			rows.push_back(on_off("sb_snap", 0xEF8, 0xEFF, Bar_layout::game_key(g, "snap").c_str(), Apply::now, "yes"));
			unsigned label = 0xED1;
			for (int z = 0; z < Bar_layout::icon_zones; z++) {
				for (int i = 0; i < Bar_layout::slot_count(z); i++, label++) {
					std::vector<std::string> labels{msg(0xEF4)};
					std::vector<std::string> values{"empty"};
					for (const auto& it : Bar_layout::catalogue()) {
						if (it.zone == z) {
							labels.push_back(msg(it.name_msg));
							values.emplace_back(it.id);
						}
					}
					const std::string id = std::string("sb_") + Bar_layout::zone_name(z) + "_" + std::to_string(i + 1);
					rows.push_back(config_row(
							id.c_str(), label, 0xEE2 + z, Bar_layout::slot_key(g, z, i).c_str(), Apply::now, std::move(labels),
							std::move(values), Bar_layout::default_slot(z, i).c_str()));
				}
			}
		}
		break;
	}
	case Tab::input: {
		using G = InputOptions_gump;
		rows    = {
                row("doubleclick", G::id_doubleclick, 0x647, 0xC6D, "config/gameplay/double_click_closes_gumps"),
                row("rightclick_close", G::id_rightclick_close, 0x648, 0xC6E, "config/gameplay/right_click_closes_gumps"),
                row("right_pathfind", G::id_right_pathfind, 0x649, 0xC6F, "config/gameplay/allow_right_pathfind"),
                row("scroll_mouse", G::id_scroll_mouse, 0x64A, 0xC70, "config/gameplay/scroll_with_mouse"),
                row("mouse3rd", G::id_mouse3rd, 0x64B, 0xC71, "config/gameplay/mouse3rd"),
                row("fastmouse", G::id_fastmouse, 0x64C, 0xC72, "config/gameplay/fastmouse"),
                row("item_menu", G::id_item_menu, 0x64D, 0xC73, "config/touch/item_menu"),
                row("dpad", G::id_dpad_location, 0x64E, 0xC74, "config/touch/dpad_location"),
                row("touch_pathfind", G::id_touch_pathfind, 0x64F, 0xC75, "config/touch/touch_pathfind"),
                row("controller", -1, 0xFD8, 0xFD9, "config/input/controller/enabled"),
        };
		rows.back().native_key = rows.back().keys;
		break;
	}
	case Tab::ui: {
		using G = UIOptions_gump;
		rows    = {
                row("menu_style", -1, 0xD22, 0xD23, "config/gameplay/menu_style"),
                row("menu_scale", -1, 0xD28, 0xD29, "config/gameplay/menu_scale"),
                row("text_scale", -1, 0x13A0, 0x13A1, "config/gameplay/ui_text_scale"),
                row("conversation_scale", -1, 0xDF9, 0xDFA, "config/gameplay/conversation_scale"),
                row("conversation_text", -1, 0xDFB, 0xDFC, "config/gameplay/dialogue_text_size"),
                row("size", G::id_size, 0x1046, 0xC76, "config/video/ui/width config/video/ui/height"),
                row("scale_method", G::id_scale_method, 0x1045, 0xC77, "config/video/ui/scale_method"),
                row("fill_mode", G::id_fill_mode, 0x1043, 0xC78, "config/video/ui/fill_mode"),
                row("fill_scaler", G::id_fill_scaler, 0x1044, 0xC79, "config/video/ui/fill_scaler"),
                row("palette", G::id_palette, 0xB10, 0xC7A, "config/video/ui/palette"),
                row("universal", G::id_universal, 0xB04, 0xC7B, "config/video/ui/universal"),
                row("layer_mouse", G::id_layer_mouse, 0xB09, 0xC7C, "config/video/ui/mouse_pointer", Apply::now, Kind::action,
					   true),
                row("layer_conversations", G::id_layer_conversations, 0xB0A, 0xC7C, "config/video/ui/conversations", Apply::now,
					   Kind::action, true),
                row("layer_gumps", G::id_layer_gumps, 0xB0B, 0xC7C, "config/video/ui/gumps", Apply::now, Kind::action, true),
                row("layer_hud_gumps", G::id_layer_hud_gumps, 0xB0C, 0xC7C, "config/video/ui/hud_gumps", Apply::now, Kind::action,
					   true),
                row("layer_text_gumps", G::id_layer_text_gumps, 0xB0D, 0xC7C, "config/video/ui/text_gumps", Apply::now,
					   Kind::action, true),
                row("layer_modal_gumps", G::id_layer_modal_gumps, 0xB0E, 0xC7C, "config/video/ui/modal_gumps", Apply::now,
					   Kind::action, true),
                row("layer_text_effects", G::id_layer_text_effect, 0xB0F, 0xC7C, "config/video/ui/text_effects", Apply::now,
					   Kind::action, true),
        };
		rows[0].native_key = rows[0].keys;
		rows[1].native_key = rows[1].keys;
		rows[2].native_key = rows[2].keys;
		rows[3].native_key = rows[3].keys;
		for (size_t i = 10; i < rows.size(); i++) {
			rows[i].indent = true;
		}
		// The Quest Journal's spoiler switch sits with the other menu settings.
		R show_all              = row("quest_journal_show_all", -1, 0xE99, 0xE9A, "config/gameplay/quest_journal_show_all");
		show_all.config_labels  = {GumpStrings::Disabled(), GumpStrings::Enabled()};
		show_all.config_values  = {"no", "yes"};
		show_all.config_default = "no";
		rows.insert(rows.begin() + 4, std::move(show_all));
		R hints              = row("quest_journal_hints", -1, 0xEB1, 0xEB2, "config/gameplay/quest_journal_hints");
		hints.config_labels  = {GumpStrings::Disabled(), GumpStrings::Enabled()};
		hints.config_values  = {"no", "yes"};
		hints.config_default = "no";
		rows.insert(rows.begin() + 5, std::move(hints));
		// The codex and the journey page (codexlog.h), its monster stat lines, and rich item tooltips. Off is stock.
		size_t at = 6;
		for (const auto& spec :
			 {std::make_tuple("codex", 0x12D8, 0x12D9, "config/gameplay/codex/enabled"),
			  std::make_tuple("codex_stats", 0x12DA, 0x12DB, "config/gameplay/codex/show_stats"),
			  std::make_tuple("item_tooltips", 0x12DC, 0x12DD, "config/gameplay/tooltips/enabled")}) {
			R r              = row(std::get<0>(spec), -1, std::get<1>(spec), std::get<2>(spec), std::get<3>(spec));
			r.config_labels  = {GumpStrings::Disabled(), GumpStrings::Enabled()};
			r.config_values  = {"no", "yes"};
			r.config_default = "no";
			rows.insert(rows.begin() + long(at++), std::move(r));
		}
		// How solid every themed window is (frame and background only).
		R opacity = row("menu_opacity", -1, 0x1064, 0x1065, "config/gameplay/menu_opacity");
		for (int v = 60; v <= 100; v += 5) {
			opacity.config_labels.push_back(std::to_string(v) + "%");
			opacity.config_values.push_back(std::to_string(v));
		}
		opacity.config_default = "100";
		rows.insert(rows.begin() + 5, std::move(opacity));
		// The first grouping of the party inventory.
		R group_by              = row("inventory_group_by", -1, 0x1066, 0x1067, "config/gameplay/inventory_group_by");
		group_by.config_labels  = {msg(0x1068), msg(0x1069), msg(0x106A)};
		group_by.config_values  = {"companion", "item", "container"};
		group_by.config_default = "companion";
		rows.insert(rows.begin() + 6, std::move(group_by));
		// Run-time TrueType fonts for the themed menus (feature/runtime-ttf).
		rows.push_back(row("ttf", -1, 0x10D0, 0x10D1, "config/video/ttf/enabled"));
		rows.back().native_key = rows.back().keys;
		// The world map (feature/world-map) and its quest markers.
		rows.push_back(row("worldmap_enabled", -1, 0x11E1, 0x11E2, "config/video/worldmap/enabled"));
		rows.back().native_key = rows.back().keys;
		rows.push_back(row("worldmap_markers", -1, 0x11E3, 0x11E4, "config/video/worldmap/quest_markers"));
		rows.back().native_key = rows.back().keys;
		// The high-detail Modern world map (feature/worldmap-hires).
		rows.push_back(row("worldmap_detail", -1, 0x13B0, 0x13B1, "config/video/worldmap/detail"));
		rows.back().native_key = rows.back().keys;
		// Books and scrolls in the themed reading window (feature/readable-books).
		R books_style              = row("books_style", -1, 0xF40, 0xF41, "config/gameplay/books/style");
		books_style.config_labels  = {msg(0xF48), msg(0xF49)};
		books_style.config_values  = {"classic", "themed"};
		books_style.config_default = "classic";
		rows.push_back(std::move(books_style));
		R books_size              = row("books_size", -1, 0xF42, 0xF43, "config/gameplay/books/text_size");
		books_size.config_labels  = {msg(0xDFD), msg(0x620), msg(0xDFE)};
		books_size.config_values  = {"small", "normal", "large"};
		books_size.config_default = "normal";
		rows.push_back(std::move(books_size));
		R books_face              = row("books_face", -1, 0xF44, 0xF45, "config/gameplay/books/face");
		books_face.config_labels  = {msg(0xF4A), msg(0xF4B)};
		books_face.config_values  = {"serif", "sans"};
		books_face.config_default = "serif";
		rows.push_back(std::move(books_face));
		R books_pages              = row("books_pages", -1, 0xF46, 0xF47, "config/gameplay/books/pages");
		books_pages.config_labels  = {msg(0xF4C), msg(0xF4D), msg(0xF4E)};
		books_pages.config_values  = {"auto", "one", "two"};
		books_pages.config_default = "auto";
		rows.push_back(std::move(books_pages));
		// The look of each window: the menu style (follow), or Classic, Enhanced or Modern for this window only.
		{
			static const struct {
				const char* id;
				unsigned    label;
				const char* key;
			} windows[] = {
					{     "options", 0x128A,     "config/gameplay/window_style/options"},
					{      "cheats", 0x128B,      "config/gameplay/window_style/cheats"},
					{    "gamemenu", 0x128C,    "config/gameplay/window_style/gamemenu"},
					{     "journey", 0x128D,     "config/gameplay/window_style/journey"},
					{     "journal", 0x128E,     "config/gameplay/window_style/journal"},
					{       "books", 0x128F,       "config/gameplay/window_style/books"},
					{    "worldmap", 0x1290,    "config/gameplay/window_style/worldmap"},
					{   "inventory", 0x1291,   "config/gameplay/window_style/inventory"},
					{ "shortcutbar", 0x1292, "config/gameplay/window_style/shortcutbar"},
					{"conversation", 0x1293,           "config/gameplay/dialogue_style"},
			};

			for (const auto& w : windows) {
				R r              = row((std::string("window_style_") + w.id).c_str(), -1, w.label, 0x1289, w.key);
				r.config_labels  = {msg(0x127E), msg(0xC05), msg(0xC01), msg(0xC02)};
				r.config_values  = {"follow", "classic", "ultima", "modern"};
				r.config_default = "follow";
				rows.push_back(std::move(r));
			}
		}
		break;
	}
	default:
		break;
	}
	return rows;
}

/*
 *  The Options tree: where each row is shown. Only the place changes; the
 *  rows, their config keys and the classic gumps behind them do not. The
 *  places come from the settings manifest (Mui_settings_manifest.cc).
 */

const std::vector<Mui_options_model::Group>& Mui_options_model::tree() {
	static const std::vector<Group> groups = [] {
		std::vector<Group> out;
		for (const auto& n : Mui_manifest::nodes()) {
			Group g;
			g.id     = n.id;
			g.label  = n.label;
			g.parent = n.parent;
			for (const auto& e : Mui_manifest::entries()) {
				if (g.id == e.group) {
					g.rows.emplace_back(e.ref);
				}
			}
			out.push_back(std::move(g));
		}
		return out;
	}();
	return groups;
}

const Mui_options_model::Group* Mui_options_model::find_group(const std::string& id) {
	for (const auto& g : tree()) {
		if (g.id == id) {
			return &g;
		}
	}
	return nullptr;
}

std::string Mui_options_model::group_of(const std::string& tab_key, const std::string& id) {
	const std::string ref = tab_key + "/" + id;
	for (const auto& g : tree()) {
		if (std::find(g.rows.cbegin(), g.rows.cend(), ref) != g.rows.cend()) {
			return g.id;
		}
	}
	return {};
}

std::string Mui_options_model::group_label(const Group& g) {
	return msg(g.label);
}

std::vector<std::string> Mui_options_model::rows_under(const std::string& group_id) {
	std::vector<std::string> out;
	for (const auto& g : tree()) {
		// The group, its children and their children.
		bool in = g.id == group_id;
		for (const Group* p = &g; !in && !p->parent.empty();) {
			in = p->parent == group_id;
			p  = find_group(p->parent);
			if (!p) {
				break;
			}
		}
		if (in) {
			out.insert(out.end(), g.rows.cbegin(), g.rows.cend());
		}
	}
	return out;
}

std::vector<Mui_options_model::Row> Mui_options_model::table_of(Tab t) {
	return build_table(t);
}

int Mui_options_model::check_tree(std::vector<std::string>& problems) {
	std::map<std::string, int>                   refs;    // Tree reference -> times listed.
	std::map<std::string, std::set<std::string>> key_groups;
	for (const auto& g : tree()) {
		if (!g.parent.empty() && !find_group(g.parent)) {
			problems.push_back("group " + g.id + " has no parent " + g.parent);
		}
		for (const auto& ref : g.rows) {
			refs[ref]++;
		}
	}
	int rows = 0;
	for (int t = 0; t < int(Tab::count); t++) {
		const std::string tab = tab_key(Tab(t));
		for (const auto& r : build_table(Tab(t))) {
			rows++;
			const std::string ref = tab + "/" + r.id;
			const int         n   = refs.count(ref) ? refs[ref] : 0;
			if (n != 1) {
				problems.push_back("row " + ref + " is listed " + std::to_string(n) + " times");
			}
			refs.erase(ref);
			const std::string  group = group_of(tab, r.id);
			std::istringstream keys(r.keys);
			for (std::string k; keys >> k;) {
				key_groups[k].insert(group);
			}
		}
	}
	for (const auto& kv : refs) {
		// A row of a mod only has its place when the mod provides it.
		if (!Mui_manifest::is_optional_row(kv.first)) {
			problems.push_back("tree lists " + kv.first + " but no table has it");
		}
	}
	for (const auto& kv : key_groups) {
		if (kv.second.size() != 1) {
			problems.push_back("key " + kv.first + " is under " + std::to_string(kv.second.size()) + " groups");
		}
	}
	return rows;
}

/*
 *  The classic gump.
 */

void Mui_options_model::create() {
	switch (which) {
	case Tab::video: {
		auto g = std::make_unique<VideoOptions_gump>();
		add_game_areas(*g);
		gump = std::move(g);
		break;
	}
	case Tab::audio:
		gump = std::make_unique<AudioOptions_gump>();
		break;
	case Tab::engine:
		gump = std::make_unique<GameEngineOptions_gump>();
		break;
	case Tab::display:
		gump = std::make_unique<GameDisplayOptions_gump>();
		break;
	case Tab::input:
		gump = std::make_unique<InputOptions_gump>();
		break;
	case Tab::ui:
		gump = std::make_unique<UIOptions_gump>();
		break;
	default:
		break;
	}
	load_native();
}

/*
 *  The settings of the themed menus (UI page): menu style and size.
 */

void Mui_options_model::load_native() {
	native_value.clear();
	for (auto& r : table) {
		if (r.native_key.empty()) {
			continue;
		}
		std::string cur;
		r.choices.clear();
		r.native_values.clear();
		if (r.id == "menu_style") {
			cur             = Mui::menu_style();
			r.native_values = {"classic", "ultima", "modern"};
			r.choices       = {msg(0xC05), msg(0xC01), msg(0xC02)};
			// Theme files of the game or mod.
			for (const auto& name : Mui_theme::list()) {
				if (std::find(r.native_values.cbegin(), r.native_values.cend(), name) != r.native_values.cend()) {
					continue;
				}
				const auto t = Mui_theme::load(name);
				if (t) {
					r.native_values.push_back(name);
					r.choices.push_back(t->label.empty() ? name : t->label);
				}
			}
		} else if (r.id == "ttf") {
			cur             = Mui_fonts::get().ttf_enabled() ? "yes" : "no";
			r.native_values = {"no", "yes"};
			r.choices       = {msg(0x10D2), msg(0x10D3)};
		} else if (r.id == "read_aloud") {
			std::string on;
			config->value(r.native_key, on, "off");
			cur             = on == "on" || on == "yes" ? "on" : "off";
			r.native_values = {"off", "on"};
			r.choices       = {msg(0x1004), msg(0x1005)};
		} else if (r.id == "speak_barks") {
			// The stored value may be auto: show what it resolves to (on in Enhanced and Modern, off in Classic).
			std::string v;
			config->value(r.native_key, v, "auto");
			if (v == "on" || v == "yes") {
				cur = "on";
			} else if (v == "off" || v == "no") {
				cur = "off";
			} else {
				std::string style;
				config->value("config/gameplay/menu_style", style, "classic");
				cur = !style.empty() && style != "classic" ? "on" : "off";
			}
			r.native_values = {"off", "on"};
			r.choices       = {msg(0x1004), msg(0x1005)};
		} else if (
				r.id == "voice_per_character" || r.id == "tts_creatures" || r.id == "voice_clips" || r.id == "voice_clip_barks") {
			const bool  per = r.id == "voice_per_character" || r.id == "voice_clip_barks";    // These two default to yes.
			std::string v;
			config->value(r.native_key, v, per ? "yes" : "no");
			cur             = v == "yes" || v == "on" ? "yes" : "no";
			r.native_values = {"no", "yes"};
			r.choices       = {msg(0x1004), msg(0x1005)};
		} else if (r.id == "tts_pace") {
			int pct = 100;
			config->value(r.native_key, pct, 100);
			cur = std::to_string(pct);
			for (const int p : {70, 80, 90, 100, 110, 120, 130}) {
				r.native_values.push_back(std::to_string(p));
				r.choices.push_back(std::to_string(p) + "%");
			}
		} else if (r.id == "narrator_voice") {
			// The system's voices are listed only while read-aloud is on, so
			// with it off nothing is loaded or created.
			config->value(r.native_key, cur, "");
			std::string on;
			config->value("config/audio/tts/enabled", on, "off");
			r.native_values = {""};
			r.choices       = {msg(0x1008)};
			if (on == "on" || on == "yes") {
				std::vector<Speech_voice> voices = Tts::get().voices();
				// Best first, then by name.
				std::sort(voices.begin(), voices.end(), [](const Speech_voice& a, const Speech_voice& b) {
					return a.quality != b.quality ? a.quality > b.quality : a.name < b.name;
				});
				const std::string lang = Tts::game_language();
				int               best = -1;    // Best quality for the game's language.
				for (const auto& v : voices) {
					if (v.novelty) {
						continue;
					}
					r.native_values.push_back(v.id);
					std::string label = v.name;
					if (!v.language.empty()) {
						label += " (" + v.language + ", " + Speech_quality_name(v.quality) + ")";
					}
					r.choices.push_back(label);
					if (v.language.compare(0, lang.size(), lang) == 0) {
						best = std::max(best, v.quality);
					}
				}
				if (voices.empty()) {
					r.choices[0] = msg(0x1009);
				}
				// Only standard voices on macOS: say how to add a better one.
				r.help = best == 0 && std::string(Tts::get().backend_name()) == "avspeech" ? 0x100A : 0x1007;
			}
		} else if (r.id == "controller") {
			// Gamepad buttons and right stick (docs/controller.md).
			std::string v;
			config->value(r.native_key.c_str(), v, "yes");
			cur             = v == "no" ? "no" : "yes";
			r.native_values = {"yes", "no"};
			r.choices       = {GumpStrings::Enabled(), GumpStrings::Disabled()};
		} else if (r.id == "menu_scale") {
			cur                   = std::to_string(Mui::menu_scale());
			std::vector<int> pcts = {75, 90, 100, 110, 125, 150};
			if (std::find(pcts.cbegin(), pcts.cend(), Mui::menu_scale()) == pcts.cend()) {
				pcts.push_back(Mui::menu_scale());
				std::sort(pcts.begin(), pcts.end());
			}
			for (const int pct : pcts) {
				r.native_values.push_back(std::to_string(pct));
				r.choices.push_back(std::to_string(pct) + "%");
			}
		} else if (r.id == "text_scale") {
			// Text size of the themed windows, in percent (the stored value may be any 60-150).
			cur                   = std::to_string(Mui_theme::text_percent());
			std::vector<int> pcts = {80, 90, 100, 110, 125};
			if (std::find(pcts.cbegin(), pcts.cend(), Mui_theme::text_percent()) == pcts.cend()) {
				pcts.push_back(Mui_theme::text_percent());
				std::sort(pcts.begin(), pcts.end());
			}
			for (const int pct : pcts) {
				r.native_values.push_back(std::to_string(pct));
				r.choices.push_back(std::to_string(pct) + "%");
			}
		} else if (r.id == "conversation_scale") {
			int stored = 100;
			config->value(r.native_key, stored, 100);
			cur                   = std::to_string(stored);
			std::vector<int> pcts = {75, 90, 100, 110, 125};
			if (std::find(pcts.cbegin(), pcts.cend(), stored) == pcts.cend()) {
				pcts.push_back(stored);
				std::sort(pcts.begin(), pcts.end());
			}
			for (const int pct : pcts) {
				r.native_values.push_back(std::to_string(pct));
				r.choices.push_back(std::to_string(pct) + "%");
			}
		} else if (r.id == "worldmap_enabled" || r.id == "worldmap_markers") {
			// The world map (off by default) and its quest markers (on once the map is on).
			std::string v;
			config->value(r.native_key, v, r.id == "worldmap_enabled" ? "no" : "yes");
			cur             = r.id == "worldmap_enabled" ? (v == "yes" ? "yes" : "no") : (v == "no" ? "no" : "yes");
			r.native_values = {"no", "yes"};
			r.choices       = {GumpStrings::Disabled(), GumpStrings::Enabled()};
		} else if (r.id == "conversation_text") {
			config->value(r.native_key, cur, "normal");
			r.native_values = {"small", "normal", "large"};
			r.choices       = {msg(0xDFD), msg(0x620), msg(0xDFE)};
		}
		const auto it = std::find(r.native_values.cbegin(), r.native_values.cend(), cur);
		if (it == r.native_values.cend()) {
			// An unknown style: keep it as it is until another is chosen.
			r.native_values.push_back(cur);
			r.choices.push_back(cur);
			native_value[r.id] = int(r.native_values.size()) - 1;
		} else {
			native_value[r.id] = int(it - r.native_values.cbegin());
		}
	}
}

void Mui_options_model::save_native() {
	for (const auto& r : table) {
		if (r.native_key.empty() || !row_changed(r) || r.value < 0 || r.value >= int(r.native_values.size())) {
			continue;
		}
		config->set(r.native_key, r.native_values[size_t(r.value)], true);
		if (r.id == "ttf") {
			Mui_fonts::get().set_ttf_enabled(r.native_values[size_t(r.value)] == "yes");
		}
		if (r.id == "controller") {
			Controller::reload();
		}
		if (r.id == "speak_barks") {
			Tts::get().configure();    // Applies now.
		}
		if (r.id == "worldmap_enabled") {
			// The map caches its switch; record explored ground from now on.
			World_map::get().refresh_config();
			Mui_world_map_window::prepare();
		}
	}
}

/*
 *  The classic Video gump offers Auto, 320x200 and a custom size from
 *  exult.cfg on desktops, plus 400x250 and 480x300 on phones and tablets.
 *  The themed page offers all of them on every platform, in a dropdown.
 */

void Mui_options_model::add_game_areas(VideoOptions_gump& g) {
	auto res = [](uint32 w, uint32 h) {
		return (w << 16) | h;
	};
	std::vector<uint32>& list = g.game_resolutions;
	for (const uint32 r : {res(320, 200), res(400, 250), res(480, 300)}) {
		if (std::find(list.cbegin(), list.cend(), r) == list.cend()) {
			list.push_back(r);
		}
	}
	// Auto first, then by size (a custom size falls into place).
	std::sort(list.begin(), list.end(), [](uint32 a, uint32 b) {
		if (a == 0 || b == 0) {
			return a == 0 && b != 0;
		}
		return (a >> 16) * (a & 0xffffu) < (b >> 16) * (b & 0xffffu);
	});
	g.rebuild_buttons();
}

Gump_button* Mui_options_model::button(int id) const {
	if (!gump || id < 0) {
		return nullptr;
	}
	Modal_gump* g = gump.get();
	switch (which) {
	case Tab::video:
		return static_cast<VideoOptions_gump*>(g)->buttons[size_t(id)].get();
	case Tab::audio:
		return static_cast<AudioOptions_gump*>(g)->buttons[size_t(id)].get();
	case Tab::engine:
		return static_cast<GameEngineOptions_gump*>(g)->buttons[size_t(id)].get();
	case Tab::display:
		return static_cast<GameDisplayOptions_gump*>(g)->buttons[size_t(id)].get();
	case Tab::input:
		return static_cast<InputOptions_gump*>(g)->buttons[size_t(id)].get();
	case Tab::ui:
		return static_cast<UIOptions_gump*>(g)->buttons[size_t(id)].get();
	default:
		return nullptr;
	}
}

/*
 *  Index of the choice matching a config row's key (the nearest one for a
 *  number that is not one of the choices).
 */

int Mui_options_model::config_index_of(const Row& r, const std::string& value) const {
	const auto word = std::find(r.config_values.cbegin(), r.config_values.cend(), value);
	if (word != r.config_values.cend()) {
		return int(word - r.config_values.cbegin());
	}
	return config_index_near(r, std::strtol(value.c_str(), nullptr, 10));
}

int Mui_options_model::config_index(const Row& r) const {
	std::string v;
	config->value(r.keys, v, r.config_default.c_str());
	if (r.config_values.size() == 2 && r.config_values[0] == "no" && r.config_values[1] == "yes") {
		bool b;
		config->value(r.keys, b, r.config_default == "yes");
		return b ? 1 : 0;
	}
	// A word choice (e.g. companion, item, container).
	const auto word = std::find(r.config_values.cbegin(), r.config_values.cend(), v);
	if (word != r.config_values.cend()) {
		return int(word - r.config_values.cbegin());
	}
	char*      end = nullptr;
	const long n   = std::strtol(v.c_str(), &end, 10);
	if (end == v.c_str()) {
		const auto def = std::find(r.config_values.cbegin(), r.config_values.cend(), r.config_default);
		if (def != r.config_values.cend()) {
			return int(def - r.config_values.cbegin());
		}
		const long d = std::strtol(r.config_default.c_str(), nullptr, 10);
		return config_index_near(r, d);
	}
	return config_index_near(r, n);
}

/*
 *  The preset every preset row of the page matches, or custom (the manifest's match_preset on the values the
 *  rows show now, applied or not).
 */
int Mui_options_model::current_preset() const {
	return Mui_manifest::match_preset([this](const std::string& ref) {
		const std::string prefix = std::string(tab_key(which)) + "/";
		if (ref.compare(0, prefix.size(), prefix) != 0) {
			return std::string();
		}
		const Row* r = find(ref.substr(prefix.size()));
		if (!r || !is_config_row(*r)) {
			return std::string();
		}
		const auto it  = config_pending.find(r->id);
		const int  idx = it != config_pending.end() ? it->second : config_index(*r);
		return idx >= 0 && idx < int(r->config_values.size()) ? r->config_values[size_t(idx)] : std::string();
	});
}

void Mui_options_model::refresh() {
	if (which == Tab::display && find("perf_preset")) {
		// The preset row follows the rows: choosing a preset sets them, changing one of them can leave Custom.
		const int  shown = current_preset();
		const auto base  = baseline.find("perf_preset");
		if (base == baseline.end() || base->second != shown) {
			config_pending["perf_preset"] = shown;
		} else {
			config_pending.erase("perf_preset");
		}
	}
	for (auto& r : table) {
		if (is_config_row(r)) {
			r.visible     = true;
			r.choices     = r.config_labels;
			const auto it = config_pending.find(r.id);
			r.value       = it != config_pending.end() ? it->second : config_index(r);
			continue;
		}
		if (!r.native_key.empty()) {
			r.visible = true;
			r.value   = native_value[r.id];
			continue;
		}
		Gump_button* b = button(r.button);
		r.visible      = b != nullptr;
		r.choices.clear();
		r.value = -1;
		if (!b || r.kind != Kind::choice) {
			continue;
		}
		if (auto* t = dynamic_cast<Gump_ToggleTextButton*>(b)) {
			r.choices = t->get_selections();
		} else if (dynamic_cast<Enabled_button*>(b)) {
			r.choices = {GumpStrings::Disabled(), GumpStrings::Enabled()};
		} else {
			// Not a choice button after all: show it as an action.
			r.kind = Kind::action;
			continue;
		}
		r.value = b->getselection();
		if (r.value < -1 || r.value >= int(r.choices.size())) {
			r.value = -1;
		}
	}
}

std::string Mui_options_model::signature() const {
	std::string s;
	for (const auto& r : table) {
		s += r.visible ? '1' : '0';
		for (const auto& c : r.choices) {
			s += c;
			s += '\x1f';
		}
		s += '\x1e';
	}
	return s;
}

void Mui_options_model::mark_baseline() {
	baseline.clear();
	for (const auto& r : table) {
		if (r.visible && r.kind == Kind::choice) {
			baseline[r.id] = r.value;
		}
	}
	touched = false;
}

/*
 *  Queries.
 */

const Mui_options_model::Row* Mui_options_model::find(const std::string& id) const {
	for (const auto& r : table) {
		if (r.id == id) {
			return &r;
		}
	}
	return nullptr;
}

std::string Mui_options_model::label(const Row& r) const {
	if (which == Tab::video && r.id == "resolution") {
		const auto* g = static_cast<const VideoOptions_gump*>(gump.get());
		return clean_label(msg(g && g->fullscreen ? 0x68D : 0x68E));
	}
	if (which == Tab::video && r.id == "share") {
		return clean_label(msg(0x696) + " " + msg(0x697));
	}
	if (which == Tab::ui && r.id == "universal") {
		return clean_label(msg(0xB04) + " " + msg(0xB05));
	}
	if (which == Tab::audio && r.id == "sfx_pack") {
		const auto* g = static_cast<const AudioOptions_gump*>(gump.get());
		return clean_label(msg(g && g->sfx_enabled == 1 && g->have_digital_sfx() ? 0x61C : 0x61E));
	}
	return clean_label(msg(r.label));
}

std::string Mui_options_model::help(const Row& r) const {
	if (r.id == "menu_style" && r.value >= 0 && r.value < int(r.native_values.size())) {
		// What the chosen style looks like.
		const std::string& v    = r.native_values[size_t(r.value)];
		const unsigned     desc = v == "classic" ? 0xD24 : v == "ultima" ? 0xD25 : v == "modern" ? 0xD26 : 0xD27;
		return msg(r.help) + " " + msg(desc);
	}
	return msg(r.help);
}

bool Mui_options_model::row_changed(const Row& r) const {
	const auto it = baseline.find(r.id);
	return r.visible && r.kind == Kind::choice && it != baseline.end() && it->second != r.value;
}

bool Mui_options_model::changed() const {
	if (touched) {
		return true;
	}
	for (const auto& r : table) {
		if (row_changed(r)) {
			return true;
		}
	}
	return false;
}

int Mui_options_model::baseline_value(const std::string& id) const {
	const auto it = baseline.find(id);
	return it == baseline.end() ? -1 : it->second;
}

/*
 *  Changes.
 */

bool Mui_options_model::set_value(const std::string& id, int index) {
	const Row* r = find(id);
	if (!r || r->kind != Kind::choice || index < 0 || index >= int(r->choices.size()) || index == r->value) {
		return false;
	}
	if (is_config_row(*r)) {
		if (id == "perf_preset" && which == Tab::display && index < Mui_manifest::preset_count) {
			// A preset sets every row it has a value for; the rest keep their values.
			for (const auto& e : Mui_manifest::entries()) {
				const std::string ref = e.ref;
				if (e.preset.empty() || ref.compare(0, 8, "display/") != 0) {
					continue;
				}
				const Row* target = find(ref.substr(8));
				if (target && is_config_row(*target)) {
					config_pending[target->id] = config_index_of(*target, e.preset[size_t(index)]);
				}
			}
			refresh();
			return true;    // The rows the preset set show their new values.
		}
		const Row* preset_row   = which == Tab::display ? find("perf_preset") : nullptr;
		const int  preset_shown = preset_row ? preset_row->value : -1;
		config_pending[id]      = index;
		refresh();
		// Leaving a preset (or landing on one) changes the preset row.
		return preset_row && find("perf_preset")->value != preset_shown;
	}
	if (!r->native_key.empty()) {
		native_value[id] = index;
		refresh();
		return false;
	}
	Gump_button* b = button(r->button);
	if (!b) {
		return false;
	}
	const std::string before = signature();
	Game_window*      gwin   = Game_window::get_instance();
	Image_buffer8*    prev   = gwin->push_render_target(scratch_buffer());
	if (auto* t = dynamic_cast<Gump_ToggleTextButton*>(b)) {
		t->setselection(index);
		t->toggle(index);
	} else if (auto* e = dynamic_cast<Enabled_button*>(b)) {
		e->set_frame(index);
		e->toggle(index);
	}
	gwin->pop_render_target(prev);
	refresh();
	return signature() != before;
}

void Mui_options_model::activate(const std::string& id) {
	const Row* r = find(id);
	if (!r || r->kind != Kind::action) {
		return;
	}
	Gump_button* b = button(r->button);
	if (!b) {
		return;
	}
	const bool pending = r->pending;
	// The sub-screen is a classic modal gump shown normally.
	b->activate(Gump_Base::MouseButton::Left);
	Game_window::get_instance()->set_all_dirty();
	if (pending) {
		touched = true;
	}
	refresh();
}

/*
 *  Write the changed config rows (the classic save_settings() below writes
 *  exult.cfg back). Returns true if a shaded light key was written.
 */

bool Mui_options_model::apply_config_rows() {
	bool shaded   = false;
	bool sun_tint = false;
	bool lut      = false;
	bool roof_map = false;
	bool seasons  = false;
	bool hires    = false;
	for (const auto& r : table) {
		const auto it = config_pending.find(r.id);
		if (!is_config_row(r) || it == config_pending.end() || !row_changed(r)) {
			continue;
		}
		config->set(r.keys, r.config_values[size_t(it->second)], false);
		if (r.keys == "config/audio/crossfade/enabled" || r.keys == "config/audio/positional/enabled") {
			Audio_mix::get().load();    // Reads the data file now, or stops using it.
		}
		if (r.keys == "config/audio/effects/mod_sounds" && Audio::get_ptr()) {
			Audio::get_ptr()->set_mod_sounds_enabled(r.config_values[size_t(it->second)] != "no");
		}
		static const std::string cat_prefix = "config/audio/categories/";
		if (r.keys.rfind(cat_prefix, 0) == 0) {
			const int cat = category_from_name(r.keys.substr(cat_prefix.size()).c_str());
			if (cat >= 0) {
				Audio::set_category_volume(cat, std::atoi(r.config_values[size_t(it->second)].c_str()), false);
			}
		}
		shaded |= r.keys.rfind("config/video/shaded_light/", 0) == 0 || r.keys.rfind("config/video/weather_drops/", 0) == 0
				  || r.keys.rfind("config/video/moons/", 0) == 0;
		if (r.keys == "config/gameplay/codex/enabled") {
			Codex_log::get_instance().load();    // Reads codex.txt now, or stops counting.
		}
		if (r.keys == "config/gameplay/tooltips/enabled") {
			Item_tip::refresh_config();
		}
		if (r.keys == "config/video/smooth_zoom") {
			// Takes effect at once: off goes back to the video settings' game area.
			Smooth_zoom::refresh_config();
		}
		sun_tint |= r.keys.rfind("config/video/sun_tint/", 0) == 0;
		lut |= r.keys.rfind("config/video/lut/", 0) == 0;
		roof_map |= r.keys.rfind("config/video/roof_map/", 0) == 0;
		seasons |= r.keys.rfind("config/video/seasons/", 0) == 0;
		hires |= r.keys.rfind("config/video/hires_overlays/", 0) == 0;
		if (r.keys == "config/gameplay/paperdoll/ring_slots") {
			// Takes effect at once: extra ring tiles of an open paperdoll appear or go.
			Actor::set_ring_slots(std::atoi(r.config_values[size_t(it->second)].c_str()));
			Game_window::get_instance()->set_all_dirty();
		}
	}
	config_pending.clear();
	if (sun_tint) {
		Game_window::get_instance()->get_clock()->reload_sun_tint(true);    // Takes effect at once.
	}
	if (lut) {
		Lut_look::get().reload_config();    // Takes effect at once.
	}
	if (roof_map) {
		Environment::refresh_config();    // The grid starts with the game if it was off; the drops follow at once.
	}
	if (seasons) {
		Season_system::refresh_config();    // The season looks come or go at once.
	}
	if (hires) {
		Hires_overlay::refresh_config();    // The HUD repaints at once.
	}
	return shaded;
}

void Mui_options_model::apply(int keep_seconds) {
	const bool  shaded = apply_config_rows();
	Modal_gump* g      = gump.get();
	switch (which) {
	case Tab::video: {
		// Options applies a display change at once and asks to keep it (D1).
		auto* video          = static_cast<VideoOptions_gump*>(g);
		video->keep_timeout  = keep_seconds;
		const char* question = get_text_msg(0x10C6 - msg_file_start);
		video->keep_question
				= question && *question && std::strcmp(question, "Missing String") != 0 ? question : "Keep these settings?";
		video->save_settings();
		// The settings may have been kept or rolled back by the countdown:
		// start again from what is now in effect.
		gump.reset();
		create();
		break;
	}
	case Tab::audio: {
		auto* audio = static_cast<AudioOptions_gump*>(g);
		audio->save_settings();
		if (audio->save_was_cancelled()) {
			// Nothing was written: keep the changes pending, as the
			// classic gump keeps them for its next Apply.
			refresh();
			return;
		}
		save_native();    // Read aloud and the narrator voice.
		break;
	}
	case Tab::engine:
		static_cast<GameEngineOptions_gump*>(g)->save_settings();
		break;
	case Tab::display:
		static_cast<GameDisplayOptions_gump*>(g)->save_settings();
		break;
	case Tab::input:
		static_cast<InputOptions_gump*>(g)->save_settings();
		save_native();    // Gamepad buttons.
		break;
	case Tab::ui:
		save_native();
		static_cast<UIOptions_gump*>(g)->save_settings();
		break;
	default:
		break;
	}
	if (shaded) {
		Shaded_light::get().reload_sliders();
		reload_weather_drop_settings();
	}
	Custom_bar::sync();    // The shortcut bar section's rows (and the bar's own on/off) are in the config now.
	Game_window::get_instance()->set_all_dirty();
	refresh();
	mark_baseline();
}

void Mui_options_model::revert() {
	// Destroy first: VideoOptions_gump restores the palette it forced.
	gump.reset();
	config_pending.clear();
	create();
	refresh();
	touched = false;
}
