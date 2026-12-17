/*
 *  Spoken barks scenario (feature/tts-barks, docs/tts.md "Barks"). Needs EXULT_TTS_LOG=1 and the fake voice
 *  (tests/sir/tts_barks_test.sh sets both). Function numbers 0x2000-0x2009 (docs/sir/registry.md).
 *  Caladin stands 2 tiles from the Avatar, Harnna 20 tiles away. Each step prints a TEST INFO line with the
 *  text it makes someone say, so the log can be matched against the TTS lines.
 */
// Step 1: a person close by, a Mui-free bark. Expected spoken.
void ttsBarksStep1 object#(0x2002) () {
	UI_error_message("TEST INFO bark 1 Caladin near");
	CALADIN->item_say("Hail, friend. Mind the road ahead.");
	script AVATAR after 40 ticks { nohalt; call 0x2003; }
}
// Step 2: the Avatar's own text, an item's label and a person 20 tiles away. Expected silent.
void ttsBarksStep2 object#(0x2003) () {
	UI_error_message("TEST INFO bark 2 silent ones");
	AVATAR->item_say("Hmm, avatar thought.");
	var torch = UI_create_new_object(701);    // spawn-ok: an item (a torch), not a character
	if (torch) {
		UI_update_last_created([1001, 1001, 0]);
		torch->item_say("Torch label.");
	}
	HARNNA->item_say("Far away bark.");
	script AVATAR after 40 ticks { nohalt; call 0x2004; }
}
// Step 3: a second bark from the same speaker with the same text, twice in a row: spoken once.
void ttsBarksStep3 object#(0x2004) () {
	UI_error_message("TEST INFO bark 3 repeat");
	CALADIN->item_say("Same words twice.");
	CALADIN->item_say("Same words twice.");
	script AVATAR after 60 ticks { nohalt; call 0x2005; }
}
// Step 4: three barks at once; one at a time, the nearer waiting one first. The lead remark is said at once;
// Marsten (6 tiles) and then Caladin (2 tiles) wait, and Caladin is said before Marsten.
void ttsBarksStep4 object#(0x2005) () {
	UI_error_message("TEST INFO bark 4 nearest first");
	CALADIN->item_say("Lead remark here.");
	MARSTEN->item_say("Marsten is further.");
	CALADIN->item_say("Caladin is nearer.");
	script AVATAR after 150 ticks { nohalt; call 0x2006; }
}
void ttsBarksStep5 object#(0x2006) () {
	UI_error_message("TEST INFO bark steps done");
}
void ttsBarksHere 0x2000 () {
	UI_error_message("TEST INFO tts barks scenario start");
	AVATAR->move_object([1000, 1000, 0]);
	CALADIN->move_object([1002, 1000, 0]);
	MARSTEN->move_object([1006, 1000, 0]);
	HARNNA->move_object([1020, 1000, 0]);
	script AVATAR after 10 ticks { nohalt; call 0x2002; }
}
/*
 *  A conversation line cuts a bark that is being said: Caladin barks, then a conversation starts.
 */
void ttsBarksConversation 0x2001 () {
	AVATAR->move_object([1000, 1000, 0]);
	CALADIN->move_object([1002, 1000, 0]);
	UI_error_message("TEST INFO bark then conversation");
	CALADIN->item_say("A long remark that would take a while to say aloud.");
	UI_show_npc_face0(SHAMINO, 0);
	say("\"This is the conversation line, said aloud once.\"");
	UI_remove_npc_face0();
	UI_error_message("TEST INFO conversation done");
}
/*
 *  Animals do not speak their barks (fix/animal-barks): Buster the dog (NPC 260, shape 496) and Smudge the cat
 *  (NPC 261, shape 495) are near; their text bubbles are shown but never spoken. Caladin, a person, is spoken.
 *  Elsi (NPC 278) is a real cow (shape 500). A pig (329), a sheep (970), a chicken (498) and an ox (cow-shaped, 500, as
 *  the mod's ox is) are numbered NPCs given those shapes, so their barks reach the same filter as a numbered creature's.
 */
void ttsBarksAnimals 0x2007 () {
	UI_error_message("TEST INFO tts barks animals scenario start");
	var dog = UI_get_npc_object(-260);
	var cat = UI_get_npc_object(-261);
	AVATAR->move_object([1000, 1000, 0]);
	dog->move_object([1002, 1001, 0]);
	cat->move_object([1003, 1001, 0]);
	CALADIN->move_object([1002, 999, 0]);
	var cow = UI_get_npc_object(-278);
	cow->move_object([1004, 1001, 0]);
	MARSTEN->set_item_shape(329);
	MARSTEN->move_object([1005, 1001, 0]);
	HARNNA->set_item_shape(970);
	HARNNA->move_object([1003, 1002, 0]);
	SHAMINO->set_item_shape(498);
	SHAMINO->move_object([1004, 1002, 0]);
	DUPRE->set_item_shape(500);
	DUPRE->move_object([1005, 1002, 0]);
	dog->item_say("Woof woof, said the dog.");
	cat->item_say("Meow meow, said the cat.");
	cow->item_say("Moo moo, said the cow.");
	MARSTEN->item_say("Oink oink, said the pig.");
	HARNNA->item_say("Baa baa, said the sheep.");
	SHAMINO->item_say("Cluck cluck, said the chicken.");
	DUPRE->item_say("Mooo mooo, said the ox.");
	script AVATAR after 60 ticks { nohalt; call 0x2008; }
}
void ttsBarksAnimalsHuman object#(0x2008) () {
	UI_error_message("TEST INFO tts barks animals: now a person");
	CALADIN->item_say("Hail, human friend.");
	script AVATAR after 60 ticks { nohalt; call 0x2009; }
}
void ttsBarksAnimalsDone object#(0x2009) () {
	UI_error_message("TEST INFO tts barks animals done");
}
