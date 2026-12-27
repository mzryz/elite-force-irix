# The single player campaign: the engine with ELITEFORCE_SP and the bridge in
# code/sp, and Raven's game as two modules.  That's their released source, under
# its own licence: see the file in gamecode-sp.

SP_INCS := $(addprefix -Igamecode-sp/, compat game cgame ui icarus qcommon client renderer)

EFGAME_SRC := $(filter-out $(addprefix gamecode-sp/, game/bg_lib.cpp \
    icarus/Interface.cpp icarus/Interpreter.cpp icarus/Tokenizer.cpp), \
  $(wildcard $(addprefix gamecode-sp/, game/*.cpp cgame/*.cpp icarus/*.cpp))) \
  gamecode-sp/ui/gameinfo.cpp

EFUI_SRC := $(wildcard gamecode-sp/ui/*.cpp) \
  $(addprefix gamecode-sp/game/, g_weaponLoad.cpp q_math.cpp q_shared.cpp)

# MIPSpro's C++ can't include a file from the command line, so it gets one that
# includes everything
ifeq ($(OS),IRIX)
  SP_CXX = { echo '\#include <math.h>'; echo '\#include "ef_compat.h"'; echo '\#include <stdarg.h>'; \
    echo '\#define static_assert(a, b) extern int ef_assert_unused'; echo '\#include "$<"'; } > $(@:.o=.cxx) && \
    $(CXX) $(CXXFLAGS) $(1) $(SP_INCS) -I. -c -o $@ $(@:.o=.cxx)
  EFGAME_LINK := -shared -Wl,-exported_symbol,vmMain -Wl,-exported_symbol,dllEntry -Wl,-exported_symbol,GetGameAPI
  EFUI_LINK   := -shared -Wl,-exported_symbol,GetUIAPI
else
  SP_CXX = $(CXX) $(CXXFLAGS) $(DEPFLAGS) $(1) $(SP_INCS) -include ef_compat.h -c -o $@ $<
  SP_PIC := -fPIC -fvisibility=hidden -fcommon
  EFGAME_LINK := -shared
  EFUI_LINK   := -shared
endif

SP_SRC    := $(COMMON) $(CLIENT) $(addprefix code/sp/, sp_engine.c sp_film.c bink.c)
SP_CXXSRC := code/sp/sp_bridge.cpp code/sp/sp_ui_bridge.cpp

EFGAME_OBJS := $(patsubst %.cpp, $(B)/efgame/%.o, $(EFGAME_SRC))
EFUI_OBJS   := $(patsubst %.cpp, $(B)/efui/%.o, $(EFUI_SRC))
SP_ENGINE   := $(patsubst %.c, $(B)/sp/%.o, $(SP_SRC)) $(patsubst %.cpp, $(B)/sp/%.o, $(SP_CXXSRC))
SP_OBJS     := $(SP_ENGINE) $(EFGAME_OBJS) $(EFUI_OBJS)

campaign: $(B)/voyager $(B)/baseEF/efgame.so $(B)/baseEF/efui.so

$(B)/voyager: $(SP_ENGINE)
	@echo "LD $@"
	$(Q)$(CXX) $(LDFLAGS) -o $@ $(SP_ENGINE) -lGL $(XLIBS) $(PLATLIBS) -lpthread -lm

$(B)/baseEF/efgame.so: $(EFGAME_OBJS)
	@mkdir -p $(@D)
	@echo "LD $@"
	$(Q)$(CXX) $(LDFLAGS) $(EFGAME_LINK) -o $@ $^ -lm

$(B)/baseEF/efui.so: $(EFUI_OBJS)
	@mkdir -p $(@D)
	@echo "LD $@"
	$(Q)$(CXX) $(LDFLAGS) $(EFUI_LINK) -o $@ $^ -lm

$(B)/sp/%.o: %.c Makefile.irix gamecode-sp/modules.mk
	@mkdir -p $(@D)
	@echo "SP_CC $<"
	$(Q)$(CC) $(CFLAGS) $(DEPFLAGS) $(DEFS) -DELITEFORCE_SP $(INCS) -c -o $@ $<

$(B)/sp/%.o: %.cpp gamecode-sp/modules.mk
	@mkdir -p $(@D)
	@echo "SP_CXX $<"
	$(Q)$(call SP_CXX,)

$(B)/efgame/%.o: %.cpp gamecode-sp/modules.mk
	@mkdir -p $(@D)
	@echo "efgame $<"
	$(Q)$(call SP_CXX,$(SP_PIC))

$(B)/efui/%.o: %.cpp gamecode-sp/modules.mk
	@mkdir -p $(@D)
	@echo "efui $<"
	$(Q)$(call SP_CXX,$(SP_PIC) -D_USRDLL -DUI_EXPORTS)
