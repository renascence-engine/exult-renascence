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
#ifndef VOICE_PLAYER_H
#define VOICE_PLAYER_H
#include "Speech.h"
#include "Voice_pack.h"

#include <memory>
#include <string>
#include <vector>

class Game_object;

/*
 *  Plays pre-made voice clips (docs/voice_pack.md). The calls the engine makes are play_page() for a
 *  conversation page and bark() for the text over a head; both return true when a clip is playing, so
 *  live TTS stays quiet for that line, and false when there is no clip (or the player is off), so live TTS
 *  speaks it. With config/audio/voice/enabled at its default (no) every call is a single boolean test: no
 *  file is opened and no memory is held. Main thread only.
 */
class Voice_player {
public:
	static Voice_player& get();
	Voice_player(const Voice_player&)            = delete;
	Voice_player& operator=(const Voice_player&) = delete;

	// Read the config. Off: the pack is dropped. Called when a conversation starts (through Tts::configure).
	void configure();

	bool enabled() const {
		return on;
	}

	// A page of an NPC's conversation text (game text, as Tts::say gets it). True: a clip is playing.
	bool play_page(const std::string& game_text, const Speech_speaker& speaker);
	// The text over a head. True: a clip is playing. The caller speaks it live when false.
	bool bark(const std::string& game_text, Game_object* speaker);
	// Stop the page clip, and the bark clips (a conversation line cuts a bark).
	void stop(const char* reason);
	// Tests: the folder of the pack, and a player that needs no game.
	void set_pack_for_test(const std::string& folder, const std::string& avatar_name);

private:
	Voice_player() = default;
	void        log(const std::string& line) const;
	bool        ensure_pack();
	bool        play(const Voice_pack::Entry& e, float gain, float left, float right, bool bark);
	bool        decode(const std::string& path, Speech_pcm& pcm);
	std::string utf8_of(const std::string& game_text) const;
	void        forget_finished_barks();
	void        stop_id(int& id, const char* reason);

	bool                               on         = false;
	bool                               barks_on   = true;
	bool                               log_on     = false;
	bool                               configured = false;
	bool                               tried      = false;    // The pack was looked for (once per configure).
	std::string                        path_config;
	std::string                        folder;    // Empty: no pack.
	std::string                        test_avatar;
	bool                               test_mode = false;
	std::unique_ptr<Voice_pack::Index> index;
	int                                page_id = -1;
	std::vector<int>                   bark_ids;
};
#endif
