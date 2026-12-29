.SUFFIXES:

ifeq ($(strip $(PSL1GHT)),)
$(error "Configure a variavel PSL1GHT no ambiente")
endif

include $(PSL1GHT)/ppu_rules

TARGET		:= bt3_ps3
BUILD		:= ../../port/build/ps3
SOURCES		:= src
INCLUDES	:= include ../../include ../../port/include ../../port/src

CFLAGS		:= -g -O2 -Wall -fsigned-char -fno-strict-aliasing -DPORT_BIG_ENDIAN -DPORT_PS3 $(MACHDEP)
CXXFLAGS	:= $(CFLAGS) -fno-exceptions -fno-rtti
LDFLAGS += -Wl,-Map,$(BUILD)/$(TARGET).map -L$(PSL1GHT)/ppu/lib

LIBS		:= -lrt -llv2 -lio -lsysutil -lsysmodule -lm

CFILES		:= $(foreach dir,$(SOURCES),$(wildcard $(dir)/*.c))
CXXFILES	:= $(foreach dir,$(SOURCES),$(wildcard $(dir)/*.cpp))
OFILES		:= $(CFILES:src/%.c=$(BUILD)/%.o) $(CXXFILES:src/%.cpp=$(BUILD)/%.o)
INCLUDE		:= $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir))

.PHONY: all clean

all: $(BUILD)/EBOOT.BIN

$(BUILD)/EBOOT.BIN: $(BUILD)/$(TARGET).elf
	@echo "[FSELF] $@"
	@$(FSELF) $< $@

$(BUILD)/$(TARGET).elf: $(OFILES)
	@mkdir -p $(@D)
	@echo "[LD] $@"
	@$(CC) $(OFILES) $(LDFLAGS) $(LIBPATHS) $(LIBS) -o $@

$(BUILD)/%.o: src/%.c
	@mkdir -p $(@D)
	@echo "[CC] $<"
	@$(CC) $(CFLAGS) $(INCLUDE) -I$(PSL1GHT)/ppu/include -c $< -o $@

$(BUILD)/%.o: src/%.cpp
	@mkdir -p $(@D)
	@echo "[CXX] $<"
	@$(CXX) $(CXXFLAGS) $(INCLUDE) -I$(PSL1GHT)/ppu/include -c $< -o $@

clean:
	@rm -rf $(BUILD)

PKGFILES:= $(BUILD)/../BT3PS3000
TITLE:= Dragon Ball Z: Budokai Tenkaichi 3
APPID:= BT3PS3000
CONTENTID:= UP0001-$(APPID)_00-0000000000000000

pkg:
@mkdir -p $(PKGFILES)/USRDIR
@cp -f $(BUILD)/EBOOT.BIN $(PKGFILES)/USRDIR/EBOOT.BIN
@$(SFO) --title "$(TITLE)" --appid "$(APPID)" -f $(SFOXML) $(PKGFILES)/PARAM.SFO
@PYTHONPATH=$(PSL1GHT)/../tools/ps3py $(PKG) --contentid $(CONTENTID) $(PKGFILES)/ $(BUILD)/../$(APPID).pkg
