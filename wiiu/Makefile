#-------------------------------------------------------------------------------
# SaveRelay for Wii U - builds saverelay.wuhb (Aroma) and saverelay.rpx
# Needs devkitPro with wut, plus libmocha (see README).
#-------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif

TOPDIR ?= $(CURDIR)

APP_NAME        := SaveRelay
APP_SHORTNAME   := SaveRelay
APP_AUTHOR      := SaveRelay contributors
APP_ICON        := $(TOPDIR)/meta/icon.png
APP_TV_SPLASH   := $(TOPDIR)/meta/tv-splash.png
APP_DRC_SPLASH  := $(TOPDIR)/meta/drc-splash.png

include $(DEVKITPRO)/wut/share/wut_rules

TARGET   := saverelay
BUILD    := build
SOURCES  := source source/shared
DATA     :=
INCLUDES := source source/shared

CFLAGS   := -g -Wall -O2 -ffunction-sections $(MACHDEP)
CFLAGS   += $(INCLUDE) -D__WIIU__ -D__WUT__ $(EXTRA_CFLAGS)
# Releases are built with EXTRA_CFLAGS=-DSR_GPU: the graphics chip shows each frame (60 fps,
# no tearing). Without it you get the older processor-only drawing, kept as a fallback.
CXXFLAGS := $(CFLAGS)
ASFLAGS  := -g $(ARCH)
LDFLAGS   = -g $(ARCH) $(RPXSPECS) -Wl,-Map,$(notdir $*.map)

LIBS     := -lmocha -lwut -lm
LIBDIRS  := $(PORTLIBS) $(WUT_ROOT) $(WUT_ROOT)/usr

ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT   := $(CURDIR)/$(TARGET)
export TOPDIR   := $(CURDIR)
export VPATH    := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) $(foreach dir,$(DATA),$(CURDIR)/$(dir))
export DEPSDIR  := $(CURDIR)/$(BUILD)

CFILES   := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
export LD       := $(CXX)   # libmocha is C++, so link with the C++ driver
export OFILES   := $(CFILES:.c=.o)
export INCLUDE  := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                   $(foreach dir,$(LIBDIRS),-I$(dir)/include) -I$(CURDIR)/$(BUILD)
export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

.PHONY: $(BUILD) clean all

all: $(BUILD)

$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).wuhb $(TARGET).rpx $(TARGET).elf

else
.PHONY: all

DEPENDS := $(OFILES:.o=.d)

all : $(OUTPUT).wuhb

$(OUTPUT).wuhb : $(OUTPUT).rpx
$(OUTPUT).rpx  : $(OUTPUT).elf
$(OUTPUT).elf  : $(OFILES)

-include $(DEPENDS)

endif
