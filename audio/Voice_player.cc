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
#include "Voice_player.h"

#include "Audio.h"
#include "AudioMixer.h"
#include "Configuration.h"
#include "OggAudioSample.h"
#include "actors.h"
#include "font_map.h"
#include "game.h"
#include "gamewin.h"
#include "utils.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <iterator>

Voice_player& Voice_player::get() {
	static Voice_player instance;
	if (!instance.configured) {
		instance.configure();
	}
	return instance;
}

void Voice_player::log(const std::string& line) const {
	if (log_on) {
		std::cout << "VOICE " << line << " t=" << SDL_GetTicks() << '\n' << std::flush;
	}
}

void Voice_player::configure() {
	configured = true;
	std::string enabled;
	std::string barks;
	config->value("config/audio/voice/enabled", enabled, "no");
	config->value("config/audio/voice/barks", barks, "yes");
	config->value("config/audio/voice/path", path_config, "");
	const char* env = std::getenv("EXULT_VOICE_LOG");
	log_on          = env && *env && *env != '0';
	on              = enabled == "yes" || enabled == "on";
	barks_on        = barks != "no" && barks != "off";
	if (!on) {    // Nothing is read, nothing is held.
		if (index || page_id >= 0 || !bark_ids.empty()) {
			stop("disabled");
		}
		index.reset();
		folder.clear();
		tried = false;
		return;
	}
	tried = false;    // The pack is looked for again when a line needs it.
	index.reset();
	folder.clear();
	log(std::string("configure on=yes barks=") + (barks_on ? "yes" : "no") + " path=\"" + path_config + "\"");
}

void Voice_player::set_pack_for_test(const std::string& dir, const std::string& avatar_name) {
	test_mode   = true;
	test_avatar = avatar_name;
	on          = true;
	configured  = true;
	path_config = dir;
}

// The index is loaded once, when a conversation or bark first needs it (contract section 3 and 4).
bool Voice_player::ensure_pack() {
	if (tried) {
		return index != nullptr;
	}
	tried = true;
	std::vector<std::string> candidates;
	if (!path_config.empty()) {
		candidates.push_back(path_config);
	} else if (!test_mode) {
		const char* game = GAME_SI ? "si" : GAME_BG ? "bg" : nullptr;
		if (game) {
			if (is_system_path_defined("<PATCH>")) {
				candidates.push_back("<PATCH>/voice/" + std::string(game));
			}
			if (is_system_path_defined("<DATA>")) {
				candidates.push_back("<DATA>/voice/" + std::string(game));
			}
		}
	}
	Voice_pack::Files files;
	files.exists = [](const std::string& p) {
		return U7exists(p);
	};
	files.read = [](const std::string& p, std::string& out) {
		auto in = U7open_in(p.c_str(), false);
		if (!in) {
			return false;
		}
		out.assign((std::istreambuf_iterator<char>(*in)), std::istreambuf_iterator<char>());
		return true;
	};
	const std::string dir = Voice_pack::choose_folder(candidates, files);
	if (dir.empty()) {
		log("pack none");
		return false;
	}
	std::string text;
	std::string why;
	auto        ix = std::make_unique<Voice_pack::Index>();
	try {
		if (!files.read(dir + "/index.tsv", text) || !ix->parse(text, &why)) {
			log("pack ignored folder=\"" + dir + "\" why=\"" + (why.empty() ? std::string("unreadable") : why) + "\"");
			return false;
		}
	} catch (const std::exception& e) {
		log("pack ignored folder=\"" + dir + "\" why=\"" + e.what() + "\"");
		return false;
	}
	log("pack folder=\"" + dir + "\" rows=" + std::to_string(ix->size()) + " skipped=" + std::to_string(ix->skipped()));
	folder = dir;
	index  = std::move(ix);
	return true;
}

// The game's bytes to UTF-8, as read-aloud does it.
std::string Voice_player::utf8_of(const std::string& game_text) const {
	if (test_mode) {
		return game_text;
	}
	std::string out;
	for (const char c : game_text) {
		char buf[FONT_MAP_MAX_UTF8_BYTES + 1];
		translate_font_hex_to_utf8(static_cast<unsigned char>(c), buf);
		out += buf;
	}
	return out;
}

namespace {
	struct Mem {
		const unsigned char* data;
		size_t               size;
		size_t               pos;
	};

	size_t mem_read(void* ptr, size_t size, size_t nmemb, void* src) {
		Mem*         m    = static_cast<Mem*>(src);
		const size_t want = size * nmemb;
		const size_t n    = std::min(want, m->size - m->pos);
		std::memcpy(ptr, m->data + m->pos, n);
		m->pos += n;
		return size ? n / size : 0;
	}

	int mem_seek(void* src, ogg_int64_t off, int whence) {
		Mem*        m = static_cast<Mem*>(src);
		ogg_int64_t p = whence == SEEK_SET ? off : whence == SEEK_CUR ? ogg_int64_t(m->pos) + off : ogg_int64_t(m->size) + off;
		if (p < 0 || p > ogg_int64_t(m->size)) {
			return -1;
		}
		m->pos = size_t(p);
		return 0;
	}

	long mem_tell(void* src) {
		return long(static_cast<Mem*>(src)->pos);
	}
}    // namespace

// Ogg Vorbis, mono, 22050 Hz, at most 60 s (contract section 3); anything else is refused.
bool Voice_player::decode(const std::string& path, Speech_pcm& pcm) {
	auto in = U7open_in(path.c_str(), false);
	if (!in) {
		return false;
	}
	const std::string bytes((std::istreambuf_iterator<char>(*in)), std::istreambuf_iterator<char>());
	Mem               mem{reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size(), 0};
	ov_callbacks      cb = {mem_read, mem_seek, nullptr, mem_tell};
	OggVorbis_File    vf;
	if (ov_open_callbacks(&mem, &vf, nullptr, 0, cb) < 0) {
		log("reject file=\"" + path + "\" why=\"not Ogg Vorbis\"");
		return false;
	}
	const vorbis_info* vi = ov_info(&vf, -1);
	bool               ok = vi && vi->channels == 1 && vi->rate == 22050;
	if (!ok) {
		log("reject file=\"" + path + "\" why=\"not mono 22050 Hz\"");
		ov_clear(&vf);
		return false;
	}
	const size_t max_samples = size_t(Voice_pack::max_ms) * 22050 / 1000;
	char         buf[4096];
	int          section = 0;
	pcm.samples.clear();
	pcm.rate     = 22050;
	pcm.channels = 1;
	while (true) {
		const long n = ov_read(&vf, buf, sizeof buf, 0, 2, 1, &section);
		if (n == 0) {
			break;
		}
		if (n < 0) {    // A hole in the stream: skip it.
			continue;
		}
		const size_t count = size_t(n) / 2;
		const size_t at    = pcm.samples.size();
		pcm.samples.resize(at + count);
		std::memcpy(&pcm.samples[at], buf, count * 2);
		if (pcm.samples.size() > max_samples) {
			log("reject file=\"" + path + "\" why=\"longer than 60 s\"");
			ok = false;
			break;
		}
	}
	ov_clear(&vf);
	return ok && !pcm.samples.empty();
}

// Hand a decoded clip to the mixer at the speech volume. A bark's gain and pan are baked into stereo samples.
bool Voice_player::play(const Voice_pack::Entry& e, float gain, float left, float right, bool is_bark) {
	Audio* audio = Audio::get_ptr();
	if (!audio || !audio->is_audio_enabled()) {
		log("nosound file=\"" + e.file + "\"");
		return false;
	}
	Speech_pcm pcm;
	if (!decode(folder + "/" + e.file, pcm)) {
		return false;
	}
	if (is_bark) {
		std::vector<int16_t> st(pcm.samples.size() * 2);
		for (size_t i = 0; i < pcm.samples.size(); i++) {
			st[2 * i]     = int16_t(std::clamp(float(pcm.samples[i]) * gain * left, -32768.0f, 32767.0f));
			st[2 * i + 1] = int16_t(std::clamp(float(pcm.samples[i]) * gain * right, -32768.0f, 32767.0f));
		}
		pcm.samples.swap(st);
		pcm.channels = 2;
	}
	const std::vector<uint8_t> wav = Speech_to_wav(pcm);
	auto                       buf = std::make_unique<uint8[]>(wav.size());
	std::copy(wav.begin(), wav.end(), buf.get());
	const int vol = std::clamp(audio->get_speech_volume() * 255 / 100, 0, 255);
	const int id  = int(audio->play(std::move(buf), uint32(wav.size()), false, vol));
	// Asking the mixer (under its lock) orders Audio::play's reference release before the audio thread's own.
	Pentagram::AudioMixer* mixer   = Pentagram::AudioMixer::get_instance();
	const bool             playing = id >= 0 && mixer && mixer->isPlaying(id);
	log(std::string("start ") + (is_bark ? "bark" : "page") + " file=\"" + e.file + "\" id=" + std::to_string(id)
		+ " playing=" + (playing ? "yes" : "no") + " ms=" + std::to_string(pcm.frames() * 1000 / 22050)
		+ " gain=" + std::to_string(gain).substr(0, 5) + " volume=" + std::to_string(vol));
	if (id < 0) {
		return false;
	}
	if (is_bark) {
		bark_ids.push_back(id);
	} else {
		page_id = id;
	}
	return true;
}

void Voice_player::stop_id(int& id, const char* reason) {
	if (id < 0) {
		return;
	}
	Pentagram::AudioMixer* mixer = Pentagram::AudioMixer::get_instance();
	const bool             live  = mixer && mixer->isPlaying(id);
	if (mixer) {
		mixer->stopSample(id);
	}
	log(std::string("stop id=") + std::to_string(id) + " reason=" + reason + " cut=" + (live ? "yes" : "no"));
	id = -1;
}

void Voice_player::stop(const char* reason) {
	stop_id(page_id, reason);
	for (int& id : bark_ids) {
		stop_id(id, reason);
	}
	bark_ids.clear();
}

void Voice_player::forget_finished_barks() {
	Pentagram::AudioMixer* mixer = Pentagram::AudioMixer::get_instance();
	bark_ids.erase(
			std::remove_if(
					bark_ids.begin(), bark_ids.end(),
					[&](int id) {
						return !mixer || !mixer->isPlaying(id);
					}),
			bark_ids.end());
}

bool Voice_player::play_page(const std::string& game_text, const Speech_speaker& speaker) {
	if (!on) {
		return false;
	}
	stop_id(page_id, "new-line");
	for (int& id : bark_ids) {    // A conversation line cuts a bark.
		stop_id(id, "conversation");
	}
	bark_ids.clear();
	if (speaker.avatar) {    // The Avatar's own lines are not looked up (version 1).
		return false;
	}
	if (!ensure_pack()) {
		return false;
	}
	std::string avatar = test_avatar;
	if (!test_mode) {
		if (Game_window* gwin = Game_window::get_instance()) {
			if (Main_actor* a = gwin->get_main_actor()) {
				avatar = a->get_npc_name();
			}
		}
	}
	const std::string key = Voice_pack::key_of(utf8_of(game_text), avatar);
	if (key.empty()) {
		return false;
	}
	const Voice_pack::Entry* e = index->find(key, speaker.npc, speaker.face, false, [&](const Voice_pack::Entry& x) {
		const bool have = U7exists(folder + "/" + x.file);
		if (!have) {
			log("missing file=\"" + x.file + "\"");
		}
		return have;
	});
	if (!e) {
		log("miss kind=page hash=" + key + " npc=" + std::to_string(speaker.npc) + " face=" + std::to_string(speaker.face));
		return false;
	}
	log("hit kind=page hash=" + key + " speaker=" + e->speaker);
	return play(*e, 1.0f, 1.0f, 1.0f, false);
}

bool Voice_player::bark(const std::string& game_text, Game_object* speaker) {
	if (!on || !barks_on || !speaker) {
		return false;
	}
	Game_window* gwin   = Game_window::get_instance();
	Actor*       actor  = speaker->as_actor();
	Main_actor*  avatar = gwin ? gwin->get_main_actor() : nullptr;
	// A numbered NPC other than the Avatar (the Avatar is NPC 0).
	if (!actor || !avatar || actor->get_npc_num() <= 0) {
		log("drop kind=bark why=\"not a numbered NPC\"");
		return false;
	}
	const Tile_coord from = actor->get_tile();
	const Tile_coord at   = avatar->get_tile();
	const int        dx   = from.tx - at.tx;
	const int        dy   = from.ty - at.ty;
	const double     d    = Voice_pack::distance(dx, dy);
	if (d > Voice_pack::far_tiles) {
		log("drop kind=bark why=far d=" + std::to_string(d).substr(0, 5));
		return false;
	}
	forget_finished_barks();
	if (bark_ids.size() >= Voice_pack::max_barks) {
		log("drop kind=bark why=\"3 playing\"");
		return false;
	}
	if (!ensure_pack()) {
		return false;
	}
	const std::string key = Voice_pack::key_of(utf8_of(game_text), avatar->get_npc_name());
	if (key.empty()) {
		return false;
	}
	const Voice_pack::Entry* e = index->find(key, actor->get_npc_num(), 0, true, [&](const Voice_pack::Entry& x) {
		const bool have = U7exists(folder + "/" + x.file);
		if (!have) {
			log("missing file=\"" + x.file + "\"");
		}
		return have;
	});
	if (!e) {
		log("miss kind=bark hash=" + key + " npc=" + std::to_string(actor->get_npc_num()));
		return false;
	}
	double l, r;
	Voice_pack::pan_gains(dx, l, r);
	const double gain = Voice_pack::bark_gain(d);
	log("hit kind=bark hash=" + key + " speaker=" + e->speaker + " d=" + std::to_string(d).substr(0, 5)
		+ " dx=" + std::to_string(dx));
	return play(*e, float(gain), float(l), float(r), true);
}
