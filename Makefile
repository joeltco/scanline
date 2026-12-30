.SUFFIXES:
ifeq ($(strip $(DEVKITPPC)),)
$(error "Please set DEVKITPPC in your environment.")
endif
include $(DEVKITPPC)/wii_rules

TARGET   ?= scanline
BUILD    ?= build
SOURCES  := source
DATA     := data
INCLUDES :=

ifndef CRASH_BUILD
export CRASH_BUILD := $(TARGET)-$(shell date -u +%s%N)
endif
CFLAGS   = -DCRASH_BUILD=\"$(CRASH_BUILD)\" $(EXTRA_FLAGS) -g -Os -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -Wall $(MACHDEP) $(INCLUDE)
CXXFLAGS = $(CFLAGS)
LDFLAGS  = $(EXTRA_LDFLAGS) -g $(MACHDEP) -Wl,--gc-sections,-Map,$(notdir $@).map
LIBS     := -lbearssl -lfat -lwiiuse -lbte -logc -lpng -lz -lm
LIBDIRS  :=

ifneq ($(BUILD),$(notdir $(CURDIR)))
export OUTPUT  := $(CURDIR)/$(TARGET)
export VPATH   := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) $(foreach dir,$(DATA),$(CURDIR)/$(dir))
export DEPSDIR := $(CURDIR)/$(BUILD)
CFILES   := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
BINFILES := $(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))
export LD := $(CC)
export OFILES_BIN     := $(addsuffix .o,$(BINFILES))
export OFILES_SOURCES := $(CFILES:.c=.o)
export OFILES         := $(OFILES_BIN) $(OFILES_SOURCES)
export HFILES         := $(addsuffix .h,$(subst .,_,$(BINFILES)))
export INCLUDE  := $(foreach dir,$(INCLUDES), -iquote $(CURDIR)/$(dir)) -I$(CURDIR)/$(BUILD) -I$(LIBOGC_INC) -I$(DEVKITPRO)/portlibs/ppc/include -I/src/deps/bearssl-0.6/inc -I/src/source
export LIBPATHS := -L/src/deps/bearssl-0.6/ppc -L/src/build-fat -L$(LIBOGC_LIB) -L$(DEVKITPRO)/portlibs/ppc/lib
.PHONY: $(BUILD) clean
$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile
	@if [ "$(SOURCES)" = source ]; then mkdir -p crash-symbols && cp "$(OUTPUT).elf" "crash-symbols/$(CRASH_BUILD).elf" && sha256sum "$(OUTPUT).dol" > "crash-symbols/$(CRASH_BUILD).sha256"; fi
clean:
	@rm -fr $(BUILD) $(OUTPUT).elf $(OUTPUT).dol
else
.DEFAULT_GOAL := $(OUTPUT).dol
main.o wii_crashlog.o pin.o sfx.o usbpad.o launch.o: CFLAGS += -Os
.PHONY: force-crash-id
wii_crashlog.o: force-crash-id
DEPENDS := $(OFILES:.o=.d)
$(OUTPUT).dol: $(OUTPUT).elf
$(OUTPUT).elf: $(OFILES)
$(OFILES_SOURCES) : $(HFILES)
%.bin.o %_bin.h : %.bin
	@echo $(notdir $<)
	@$(bin2o)
-include $(DEPENDS)
endif
