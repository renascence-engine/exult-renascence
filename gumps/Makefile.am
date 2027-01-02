AM_CPPFLAGS = -I$(top_srcdir)/headers -I$(top_srcdir) -I$(top_srcdir)/files \
		-I$(top_srcdir)/pathfinder \
		-I$(top_srcdir)/imagewin -I$(top_srcdir)/shapes -I$(top_srcdir)/objs \
		-I$(top_srcdir)/audio -I$(top_srcdir)/audio/midi_drivers \
		-I$(top_srcdir)/conf -I$(top_srcdir)/usecode -I$(top_srcdir)/data \
		-I$(top_srcdir)/shapes/shapeinf -I$(top_srcdir)/quests -I$(top_srcdir)/controller \
		$(SDL_CFLAGS) $(OGG_CFLAGS) $(INCDIRS) \
		$(WINDOWING_SYSTEM) $(DEBUG_LEVEL) $(OPT_LEVEL) $(WARNINGS) $(CPPFLAGS)

if BUILD_EXULT
noinst_LTLIBRARIES = libgumps.la

libgumps_la_SOURCES = \
	Actor_gump.cc	\
	Actor_gump.h	\
	Book_gump.cc	\
	Book_gump.h	\
	File_gump.cc	\
	File_gump.h	\
	Gamemenu_gump.cc	\
	Gamemenu_gump.h	\
	Gump.cc	\
	Gump.h	\
	Gump_button.cc	\
	Gump_button.h	\
	gump_utils.h	\
	Gump_widget.cc	\
	Gump_widget.h	\
	misc_buttons.cc	\
	misc_buttons.h	\
	Modal_gump.h	\
	Notebook_gump.cc	\
	Notebook_gump.h		\
	Paperdoll_gump.cc	\
	Paperdoll_gump.h	\
	Scroll_gump.cc	\
	Scroll_gump.h	\
	Sign_gump.cc	\
	Sign_gump.h	\
	Slider_gump.cc	\
	Slider_gump.h	\
	Slider_widget.cc	\
	Slider_widget.h	\
	StringList_widget.cc \
	StringList_widget.h  \
	IterableGump_widget.h \
	Spellbook_gump.cc	\
	Spellbook_gump.h	\
	Stats_gump.cc	\
	Stats_gump.h	\
	Text_gump.cc	\
	Text_gump.h	\
	Yesno_gump.cc	\
	Yesno_gump.h	\
	Newfile_gump.cc	\
	Newfile_gump.h	\
	AudioOptions_gump.cc	\
	AudioOptions_gump.h	\
	VideoOptions_gump.cc	\
	VideoOptions_gump.h	\
	GameDisplayOptions_gump.cc	\
	GameDisplayOptions_gump.h	\
	GameEngineOptions_gump.cc \
	GameEngineOptions_gump.h \
	Modal_gump.cc \
	Modal_gump.h \
	Mixer_gump.cc \
	Mixer_gump.h \
	Mui_codex_section.cc \
	Mui_codex_section.h \
	Mui_item_tip.cc \
	Mui_item_tip.h \
	Mui_cheats.cc \
	Mui_cheats.h \
	Mui_cheats_doctor.cc \
	Mui_config_editor.cc \
	Mui_config_editor.h \
	Mui_config_meta.cc \
	Mui_config_meta.h \
	Mui_dialogue.cc \
	Mui_dialogue.h \
	Mui_dialogue_test.cc \
	Mui_dialogue_test.h \
	Mui_font.cc \
	Mui_font.h \
	Mui_game_menu.cc \
	Mui_game_menu.h \
	Mui_journey_log.cc \
	Mui_journey_log.h \
	Mui_keys_editor.cc \
	Mui_keys_editor.h \
	Mui_keys_model.cc \
	Mui_keys_model.h \
	Mui_options.cc \
	Mui_options.h \
	Mui_options_model.cc \
	Mui_options_model.h \
	Mui_settings_manifest.cc \
	Mui_settings_manifest.h \
	Mui_painter.cc \
	Mui_painter.h \
	Mui_paperdoll.cc \
	Mui_paperdoll.h \
	Mui_quest_journal.cc \
	Mui_quest_journal.h \
	Mui_router.cc \
	Mui_router.h \
	Mui_selftest.cc \
	Mui_selftest.h \
	Mui_theme.cc \
	Mui_theme.h \
	Mui_ttf.cc \
	Mui_ttf.h \
	Mui_widgets.cc \
	Mui_widgets.h \
	Mui_window.cc \
	Mui_window.h \
	Mui_world_map.cc \
	Mui_world_map.h \
	Mui_world_icons.cc \
	Mui_world_icons.h \
	Gump_ToggleButton.cc	\
	Gump_ToggleButton.h	\
	CombatStats_gump.cc	\
	CombatStats_gump.h	\
	Container_list_gump.cc	\
	Container_list_gump.h	\
	Container_list_layout.h	\
	Dynamic_container_gump.cc	\
	Dynamic_container_gump.h	\
	Dynamic_button.cc	\
	Dynamic_button.h	\
	Dynamic_text_widget.cc	\
	Dynamic_text_widget.h	\
	Dynamic_shape_widget.cc	\
	Dynamic_shape_widget.h	\
	Dynamic_slider.cc	\
	Dynamic_slider.h	\
	Dynamic_list_layout.h	\
	Dynamic_list_widget.cc	\
	Dynamic_list_widget.h	\
	gump_types.h	\
	Face_button.cc	\
	Face_button.h	\
	Jawbone_gump.cc	\
	Jawbone_gump.h	\
	Gump_manager.cc	\
	Gump_manager.h	\
	Gump_skin.cc	\
	Gump_skin.h	\
	Hires_assets.cc	\
	Hires_assets.h	\
	Hires_bars.cc	\
	Hires_bars.h	\
	Hires_body.cc	\
	Hires_body.h	\
	Hires_face.cc	\
	Hires_face.h	\
	Hires_face_pass.cc	\
	Hires_face_pass.h	\
	Hires_overlay.cc	\
	Hires_overlay.h	\
	Face_stats.cc	\
	Face_stats.h	\
	Inv_categories.cc \
	Inv_categories.h \
	Inv_model.cc \
	Inv_model.h \
	Inv_test.cc \
	Inv_test.h \
	Inventory_gump.cc \
	Inventory_gump.h \
	Text_button.cc \
	Text_button.h	\
	Enabled_button.cc \
	Enabled_button.h \
	ShortcutBar_gump.cc \
	ShortcutBar_gump.h \
	ItemMenu_gump.cc \
	ItemMenu_gump.h	\
	InputOptions_gump.cc	\
	InputOptions_gump.h \
	UIOptions_gump.cc \
	UIOptions_gump.h \
	AdvancedOptions_gump.cc \
	AdvancedOptions_gump.h \
	ConfigSetting_widget.cc \
	ConfigSetting_widget.h \
	DropDown_widget.cc \
	DropDown_widget.h \
	Scrollable_widget.cc \
	Scrollable_widget.h \
	Valuables_purse.cc \
	Valuables_purse.h \
	Custom_bar.cc \
	Custom_bar.h \
	Shortcut_layout.cc \
	Shortcut_layout.h \
	Tools_model.cc \
	Tools_model.h \
	Quick_slots.cc \
	Quick_slots.h \
	Bar_dock.cc \
	Bar_dock.h \
	Mui_book.cc \
	Mui_book.h \
	Mui_book_layout.cc \
	Mui_book_layout.h
# Unit test of the run-time TrueType rasteriser (make check).
check_PROGRAMS = mui_ttf_test valuables_purse_test shortcut_layout_test tools_model_test quick_slots_test bar_dock_test mui_book_layout_test
TESTS = mui_ttf_test valuables_purse_test shortcut_layout_test tools_model_test quick_slots_test bar_dock_test mui_book_layout_test
mui_ttf_test_SOURCES = Mui_ttf_test.cc Mui_ttf.cc Mui_ttf.h
mui_ttf_test_CPPFLAGS = $(AM_CPPFLAGS) -DMUI_TTF_TEST_DIR=\"$(abs_top_srcdir)/data/fonts\"
# Unit test of the valuables purse's data file and decision rule (make check).
valuables_purse_test_SOURCES = Valuables_purse_test.cc Valuables_purse.cc Valuables_purse.h
valuables_purse_test_CPPFLAGS = $(AM_CPPFLAGS) -DVALUABLES_PURSE_TEST
shortcut_layout_test_SOURCES = Shortcut_layout_test.cc Shortcut_layout.cc Shortcut_layout.h
shortcut_layout_test_CPPFLAGS = $(AM_CPPFLAGS)
tools_model_test_SOURCES = Tools_model_test.cc Tools_model.cc Tools_model.h
tools_model_test_CPPFLAGS = $(AM_CPPFLAGS)
quick_slots_test_SOURCES = Quick_slots_test.cc Quick_slots.cc Quick_slots.h
quick_slots_test_CPPFLAGS = $(AM_CPPFLAGS)
bar_dock_test_SOURCES = Bar_dock_test.cc Bar_dock.cc Bar_dock.h Shortcut_layout.cc Shortcut_layout.h
bar_dock_test_CPPFLAGS = $(AM_CPPFLAGS)
mui_book_layout_test_SOURCES = Mui_book_layout_test.cc Mui_book_layout.cc Mui_book_layout.h Mui_ttf.cc Mui_ttf.h
mui_book_layout_test_CPPFLAGS = $(AM_CPPFLAGS)
endif

CLEANFILES = *~
