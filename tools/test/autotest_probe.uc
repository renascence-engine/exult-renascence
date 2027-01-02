/*
 *  Probe function for tools/test/autotest_options.sh: prints the item it was called on and the event.
 *  The Avatar (NPC 0) is item -356, NPC n is item -n.
 *  Function number 0x1FBE (the test range is 0x1F80-0x1FBF).
 */
void autotestProbe object#(0x1FBE) () {
	UI_error_message("PROBE item=" + item->get_npc_number() + " event=" + event);
}
