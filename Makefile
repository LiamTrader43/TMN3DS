#---------------------------------------------------------------------------------
.SUFFIXES:
#---------------------------------------------------------------------------------

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

#---------------------------------------------------------------------------------
# TARGET is the name of the output
# BUILD is the directory where object files & intermediate files will be placed
# SOURCES is a list of directories containing source code
# DATA is a list of directories containing data files
# INCLUDES is a list of directories containing header files
# GRAPHICS is a list of directories containing graphics files
# GFXBUILD is the directory where converted graphics files will be placed
#   If set to $(BUILD), it will statically link in the converted
#   files as if they were data files.
#
# NO_SMDH: if set to anything, no SMDH file is generated.
# ROMFS is the directory which contains the RomFS, relative to the Makefile (Optional)
# APP_TITLE is the name of the app stored in the SMDH file (Optional)
# APP_DESCRIPTION is the description of the app stored in the SMDH file (Optional)
# APP_AUTHOR is the author of the app stored in the SMDH file (Optional)
# ICON is the filename of the icon (.png), relative to the project folder.
#   If not set, it attempts to use one of the following (in this order):
#     - <Project name>.png
#     - icon.png
#     - <libctru folder>/default_icon.png
#---------------------------------------------------------------------------------
TARGET		:=	$(notdir $(CURDIR))
APP_TITLE	:=	TMN3DS
APP_DESCRIPTION	:=	Shredder's Revenge engine reimplementation
APP_AUTHOR	:=	LiamTrader
# The game's own icon, made from your copy by tools/make_icon.py (not committed: it's the game's art); without
# it, libctru's default icon. A release build (RELEASE=1): the port's own, from docs/banner.png (never the game's).
ICON		:=	$(wildcard icon.png)
ifneq ($(RELEASE),)
ICON		:=	tools/release/icon.png
endif
BUILD		:=	build
SOURCES		:=	source
DATA		:=	data
INCLUDES	:=	include
GRAPHICS	:=	gfx
#GFXBUILD	:=	$(BUILD)
ROMFS		:=
GFXBUILD	:=	$(BUILD)

#---------------------------------------------------------------------------------
# options for code generation
#---------------------------------------------------------------------------------
ARCH	:=	-march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

CFLAGS	:=	-g -Wall -O2 -std=gnu11 -mword-relocations \
			-ffunction-sections \
			$(ARCH)

CFLAGS	+=	$(INCLUDE) -D__3DS__
ifneq ($(BOSS_TEST),)
CFLAGS	+=	-DBOSS_TEST=$(BOSS_TEST)
endif
# The playtest log (late sheets, slow frames: sdmc:/3ds/TMN3DS/playtest.log), on but in a release (RELEASE=1)
ifeq ($(RELEASE),)
CFLAGS	+=	-DPERF_LOG
endif
# PLAYTEST=1: the lives topped up (for a playthrough)
ifneq ($(PLAYTEST),)
CFLAGS	+=	-DPLAYTEST
endif
# STEREO3D=1: the port's stereoscopic 3D in the stages (off: not built in, its buffers not taken)
ifneq ($(STEREO3D),)
CFLAGS	+=	-DSTEREO_3D
endif
# RECORDER=1: the debug menu's Record and Play the recording (source/recorder.h; for filming without a tripod)
ifneq ($(RECORDER),)
CFLAGS	+=	-DINPUT_RECORDER
endif
# DEBUG_MENU=1: the pause menu's Debug menu item (stage, character and difficulty select, the collision view, the bottom
# screen's numbers); on in a RECORDER=1 build too (its Record and Play are in that menu)
ifneq ($(DEBUG_MENU)$(RECORDER),)
CFLAGS	+=	-DDEBUG_MENU
endif
# SURVIVAL_TEST=1: the app runs the survival flow on its own (source/testinput.h: scripted menu presses, a bot)
ifneq ($(SURVIVAL_TEST),)
CFLAGS	+=	-DSURVIVAL_TEST
endif
# COOP_SELFTEST=<frames>: the app plays a local wireless co-op game against an in-memory 3DS for that many frames, then
# closes (source/cooptest.h: coopSelfTest; its fingerprints in playtest.log)
ifneq ($(COOP_SELFTEST),)
CFLAGS	+=	-DCOOP_SELFTEST=$(COOP_SELFTEST)
endif
# SNAP_SELFTEST=<frame> (with COOP_SELFTEST): at that frame the game's state is copied out, 600 more frames played, then
# the stage loaded again and the copy taken in, as a 3DS joining a game would, and the 600 frames played again from the
# same inputs: each frame's fingerprint must be the same (source/game.c gSnapTest; playtest.log "snaptest")
ifneq ($(SNAP_SELFTEST),)
CFLAGS	+=	-DSNAP_SELFTEST=$(SNAP_SELFTEST)
endif
# VERSION: the port's version on the title screen and the main menu (tools/cia/build_cia.sh gives the CIA the same;
# 1.0.2 unless set: make VERSION=1.0.3)
VERSION	?=	1.0.2
CFLAGS	+=	-DTMN_VERSION=\"$(VERSION)\"

CXXFLAGS	:= $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++11

ASFLAGS	:=	-g $(ARCH)
# (citro2d's draw functions wrapped: pal.c ends its index sheet draws before any other; citro3d's work for each draw
# call: drawcall.c sends the same commands for less; every frame's end: saveicon.c draws the saving icon over it, once
# data.c's textures still decoding are done; and every texture's deletion: data.c's still decoding done first)
LDFLAGS	=	-specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map) \
			-Wl,--wrap=C2D_DrawImage,--wrap=C2D_DrawTriangle,--wrap=C2D_DrawLine,--wrap=C2D_DrawRectangle \
			-Wl,--wrap=C2D_DrawEllipse,--wrap=C2D_DrawText \
			-Wl,--wrap=GPUCMD_Add,--wrap=C3D_UpdateUniforms,--wrap=C3Di_LoadShaderUniforms \
			-Wl,--wrap=C3Di_ClearShaderUniforms,--wrap=C3Di_DirtyUniforms,--wrap=C3D_FrameEnd,--wrap=C3D_TexDelete

LIBS	:= -lcitro2d -lcitro3d -lctru -lm

#---------------------------------------------------------------------------------
# list of directories containing libraries, this must be the top level containing
# include and lib
#---------------------------------------------------------------------------------
LIBDIRS	:= $(CTRULIB)


#---------------------------------------------------------------------------------
# no real need to edit anything past this point unless you need to add additional
# rules for different file extensions
#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export OUTPUT	:=	$(CURDIR)/$(TARGET)
export TOPDIR	:=	$(CURDIR)

export VPATH	:=	$(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) \
			$(foreach dir,$(GRAPHICS),$(CURDIR)/$(dir)) \
			$(foreach dir,$(DATA),$(CURDIR)/$(dir))

export DEPSDIR	:=	$(CURDIR)/$(BUILD)

CFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES		:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
PICAFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.v.pica)))
SHLISTFILES	:=	$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.shlist)))
GFXFILES	:=	$(foreach dir,$(GRAPHICS),$(notdir $(wildcard $(dir)/*.t3s)))
BINFILES	:=	$(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))

#---------------------------------------------------------------------------------
# use CXX for linking C++ projects, CC for standard C
#---------------------------------------------------------------------------------
ifeq ($(strip $(CPPFILES)),)
#---------------------------------------------------------------------------------
	export LD	:=	$(CC)
#---------------------------------------------------------------------------------
else
#---------------------------------------------------------------------------------
	export LD	:=	$(CXX)
#---------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------

#---------------------------------------------------------------------------------
ifeq ($(GFXBUILD),$(BUILD))
#---------------------------------------------------------------------------------
export T3XFILES :=  $(GFXFILES:.t3s=.t3x)
#---------------------------------------------------------------------------------
else
#---------------------------------------------------------------------------------
export ROMFS_T3XFILES	:=	$(patsubst %.t3s, $(GFXBUILD)/%.t3x, $(GFXFILES))
export T3XHFILES		:=	$(patsubst %.t3s, $(BUILD)/%.h, $(GFXFILES))
#---------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------

export OFILES_SOURCES 	:=	$(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)

export OFILES_BIN	:=	$(addsuffix .o,$(BINFILES)) \
			$(PICAFILES:.v.pica=.shbin.o) $(SHLISTFILES:.shlist=.shbin.o) \
			$(addsuffix .o,$(T3XFILES))

export OFILES := $(OFILES_BIN) $(OFILES_SOURCES)

export HFILES	:=	$(PICAFILES:.v.pica=_shbin.h) $(SHLISTFILES:.shlist=_shbin.h) \
			$(addsuffix .h,$(subst .,_,$(BINFILES))) \
			$(GFXFILES:.t3s=.h)

export INCLUDE	:=	$(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
			$(foreach dir,$(LIBDIRS),-I$(dir)/include) \
			-I$(CURDIR)/$(BUILD)

export LIBPATHS	:=	$(foreach dir,$(LIBDIRS),-L$(dir)/lib)

export _3DSXDEPS	:=	$(if $(NO_SMDH),,$(OUTPUT).smdh)

ifeq ($(strip $(ICON)),)
	icons := $(wildcard *.png)
	ifneq (,$(findstring $(TARGET).png,$(icons)))
		export APP_ICON := $(TOPDIR)/$(TARGET).png
	else
		ifneq (,$(findstring icon.png,$(icons)))
			export APP_ICON := $(TOPDIR)/icon.png
		endif
	endif
else
	export APP_ICON := $(TOPDIR)/$(ICON)
endif

ifeq ($(strip $(NO_SMDH)),)
	export _3DSXFLAGS += --smdh=$(CURDIR)/$(TARGET).smdh
endif

ifneq ($(ROMFS),)
	export _3DSXFLAGS += --romfs=$(CURDIR)/$(ROMFS)
endif

.PHONY: all clean

#---------------------------------------------------------------------------------
all: $(BUILD) $(GFXBUILD) $(DEPSDIR) $(ROMFS_T3XFILES) $(T3XHFILES)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

$(BUILD):
	@mkdir -p $@

ifneq ($(GFXBUILD),$(BUILD))
$(GFXBUILD):
	@mkdir -p $@
endif

ifneq ($(DEPSDIR),$(BUILD))
$(DEPSDIR):
	@mkdir -p $@
endif

#---------------------------------------------------------------------------------
clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).3dsx $(OUTPUT).smdh $(TARGET).elf $(GFXBUILD)

#---------------------------------------------------------------------------------
$(GFXBUILD)/%.t3x	$(BUILD)/%.h	:	%.t3s
#---------------------------------------------------------------------------------
	@echo $(notdir $<)
	@tex3ds -i $< -H $(BUILD)/$*.h -d $(DEPSDIR)/$*.d -o $(GFXBUILD)/$*.t3x

#---------------------------------------------------------------------------------
else

#---------------------------------------------------------------------------------
# main targets
#---------------------------------------------------------------------------------
$(OUTPUT).3dsx	:	$(OUTPUT).elf $(_3DSXDEPS)

$(OFILES_SOURCES) : $(HFILES)

$(OUTPUT).elf	:	$(OFILES)

# (frontend.c shows VERSION: rebuilt when it isn't the one it was built with)
frontend.o	:	version.stamp
version.stamp	:	FORCE
	@if [ "$$(cat $@ 2>/dev/null)" != '$(VERSION)' ]; then echo '$(VERSION)' > $@; fi
.PHONY	:	FORCE
FORCE	:

#---------------------------------------------------------------------------------
# you need a rule like this for each extension you use as binary data
#---------------------------------------------------------------------------------
%.bin.o	%_bin.h :	%.bin
#---------------------------------------------------------------------------------
	@echo $(notdir $<)
	@$(bin2o)

#---------------------------------------------------------------------------------
.PRECIOUS	:	%.t3x %.shbin
#---------------------------------------------------------------------------------
%.t3x.o	%_t3x.h :	%.t3x
#---------------------------------------------------------------------------------
	$(SILENTMSG) $(notdir $<)
	$(bin2o)

#---------------------------------------------------------------------------------
%.shbin.o %_shbin.h : %.shbin
#---------------------------------------------------------------------------------
	$(SILENTMSG) $(notdir $<)
	$(bin2o)

-include $(DEPSDIR)/*.d

#---------------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------------
