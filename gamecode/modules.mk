# The Holomatch game itself, as native code.  This is Raven's released source
# (version 1.20), under its own licence: see the file in gamecode.
CGAME_SRC := \
  $(addprefix gamecode/cgame/, cg_main.c cg_syscalls.c cg_consolecmds.c \
    cg_draw.c cg_drawtools.c cg_effects.c cg_ents.c cg_env.c cg_event.c \
    cg_info.c cg_localents.c cg_marks.c cg_players.c cg_playerstate.c \
    cg_predict.c cg_scoreboard.c cg_screenfx.c cg_servercmds.c cg_snapshot.c \
    cg_view.c cg_weapons.c fx_compression.c fx_imod.c fx_misc.c fx_lib.c \
    fx_phaser.c fx_scavenger.c fx_tetrion.c fx_transporter.c fx_grenade.c \
    fx_quantum.c fx_stasis.c fx_item.c fx_dreadnought.c fx_borg.c) \
  $(addprefix gamecode/game/, bg_slidemove.c bg_pmove.c bg_misc.c q_math.c \
    q_shared.c)

QAGAME_SRC := \
  $(addprefix gamecode/game/, g_main.c g_syscalls.c bg_misc.c bg_pmove.c \
    bg_slidemove.c q_math.c q_shared.c ai_dmnet.c ai_dmq3.c ai_team.c \
    ai_main.c ai_chat.c ai_cmd.c g_active.c g_arenas.c g_bot.c g_client.c \
    g_cmds.c g_combat.c g_fx.c g_items.c g_log.c g_mem.c g_misc.c \
    g_missile.c g_mover.c g_session.c g_spawn.c g_svcmds.c g_target.c \
    g_team.c g_trigger.c g_utils.c g_weapon.c g_usable.c g_breakable.c \
    g_turrets.c)

UI_SRC := \
  $(addprefix gamecode/ui/, ui_main.c ui_syscalls.c ui_gameinfo.c ui_atoms.c \
    ui_connect.c ui_controls2.c ui_demo2.c ui_fonts.c ui_mfield.c ui_menu.c \
    ui_ingame.c ui_confirm.c ui_sound.c ui_network.c ui_playermodel.c \
    ui_players.c ui_playersettings.c ui_preferences.c ui_qmenu.c \
    ui_serverinfo.c ui_servers2.c ui_sparena.c ui_specifyserver.c \
    ui_sppostgame.c ui_splevel.c ui_spskill.c ui_startserver.c ui_team.c \
    ui_video.c ui_addbots.c ui_removebots.c ui_teamorders.c ui_cdkey.c \
    ui_mods.c ui_cvars.c) \
  $(addprefix gamecode/game/, bg_misc.c q_math.c q_shared.c)

# The modules share function names with the engine, so only export the two entry
# points, or they would end up calling the engine's versions
ifeq ($(OS),IRIX)
  SOFLAGS := -shared -Wl,-exported_symbol,vmMain -Wl,-exported_symbol,dllEntry
else
  PIC     := -fPIC -fvisibility=hidden
  SOFLAGS := -shared
endif

modules: $(B)/baseEF/cgame.so $(B)/baseEF/qagame.so $(B)/baseEF/ui.so

define MODULE
$(B)/baseEF/$(1).so: $(patsubst %.c, $(B)/$(1)/%.o, $(2))
	@mkdir -p $$(@D)
	@echo "LD $$@"
	$$(Q)$$(CC) $$(LDFLAGS) $$(SOFLAGS) -o $$@ $$^ -lm

$(B)/$(1)/%.o: %.c gamecode/modules.mk
	@mkdir -p $$(@D)
	@echo "$(1) $$<"
	$$(Q)$$(CC) $$(CFLAGS) $$(PIC) $$(DEPFLAGS) $(3) -c -o $$@ $$<
endef

$(eval $(call MODULE,cgame,$(CGAME_SRC),-DCGAME))
$(eval $(call MODULE,qagame,$(QAGAME_SRC),-DQAGAME))
$(eval $(call MODULE,ui,$(UI_SRC),-DUI))

