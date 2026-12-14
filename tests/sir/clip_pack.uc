/*
 *  Voice clip scenario (feature/clip-pack, docs/voice_pack.md). Run by tests/sir/clip_pack_test.sh, which sets
 *  EXULT_VOICE_LOG=1 and EXULT_TTS_LOG=1. Function numbers 0x2100-0x2109 (docs/sir/registry-voice-pack.md).
 *  The texts here are hashed by tests/sir/make_tone_pack.py: change them together.
 *  Caladin (NPC 63) stands 2 tiles east of the Avatar, Marsten (69) 6 tiles, Harnna (67) 20 tiles.
 */
// Barks: a person near with a clip, a person at 6 tiles with an "any" clip, a person with no clip, the Avatar,
// and a person 20 tiles away who has a clip but is too far.
void clipPackBarks 0x2100 () {
	AVATAR->move_object([1000, 1000, 0]);
	CALADIN->move_object([1002, 1000, 0]);
	MARSTEN->move_object([1006, 1000, 0]);
	HARNNA->move_object([1020, 1000, 0]);
	UI_error_message("TEST INFO clip pack barks start");
	script AVATAR after 10 ticks { nohalt; call 0x2102; }
}
void clipPackBarksStep1 object#(0x2102) () {
	CALADIN->item_say("Hail, friend. Mind the road ahead.");
	script AVATAR after 30 ticks { nohalt; call 0x2103; }
}
void clipPackBarksStep2 object#(0x2103) () {
	MARSTEN->item_say("Marsten has a bark clip.");
	script AVATAR after 30 ticks { nohalt; call 0x2104; }
}
void clipPackBarksStep3 object#(0x2104) () {
	CALADIN->item_say("This bark has no clip.");
	AVATAR->item_say("The Avatar thinks aloud.");
	HARNNA->item_say("Far away bark clip.");
	script AVATAR after 40 ticks { nohalt; call 0x2105; }
}
void clipPackBarksDone object#(0x2105) () {
	UI_error_message("TEST INFO clip pack barks done");
}
// Pages of a conversation with Shamino (NPC 2, face 2): a clip by NPC number, one by face, one for anyone, one
// whose clip file is missing, and one with no row at all.
void clipPackConversation 0x2101 () {
	AVATAR->move_object([1000, 1000, 0]);
	UI_error_message("TEST INFO clip pack conversation start");
	UI_show_npc_face0(SHAMINO, 0);
	say("Clip page for the speaker.*");
	say("Clip page by face.*");
	say("Clip page for anyone.*");
	say("Clip row with a missing file.*");
	say("This page has no clip at all.");
	UI_remove_npc_face0();
	UI_error_message("TEST INFO clip pack conversation done");
}
