# PS4 home-screen app (.pkg). Needs OO_PS4_TOOLCHAIN (OpenOrbis PS4 Toolchain), clang, ld.lld
# and cmake (only to embed the translations). Run `make` here; the package lands in build/.

TITLE       := Custom4Saber
VERSION     := 1.00
TITLE_ID    := BSCS00001
CONTENT_ID  := IV0000-BSCS00001_00-PS4CUSTOMSONGS00

TOOLCHAIN   := $(OO_PS4_TOOLCHAIN)
ROOT        := ../../..
BUILD       := build
OBJ         := $(BUILD)/obj
STAGE       := $(BUILD)/pkg
BIN         := $(TOOLCHAIN)/bin/linux
# PkgTool.Core is a .NET program; this lets it run without the ICU libraries.
export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT := 1
# The bundled PkgTool.Core needs OpenSSL 1.1. On newer systems point PKGTOOL at a wrapper that runs
# it with a libssl1.1 of its own (see README): make PKGTOOL=/path/to/pkgtool.sh
PKGTOOL     ?= $(BIN)/PkgTool.Core

LIBS        := -lc -lkernel -lc++ -lSceVideoOut -lSceSysmodule -lSceFreeType -lScePad -lSceUserService \
               -lSceSystemService -lSceNet -lSceNetCtl -lSceHttp -lSceImeDialog -lSceAudioOut

COMMON      := --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O2 -D_GNU_SOURCE \
               -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include \
               -DMINIZ_NO_STDIO -DMINIZ_NO_TIME -I$(ROOT)/third_party/miniz
CFLAGS      := $(COMMON)
CXXFLAGS    := $(COMMON) -std=gnu++17 -Wall -Wextra -isystem $(TOOLCHAIN)/include/c++/v1 \
               -DJSON_HAS_FILESYSTEM=0 -DJSON_HAS_EXPERIMENTAL_FILESYSTEM=0 \
               -I$(ROOT)/core/include -I$(ROOT)/third_party/json -I$(ROOT)/third_party/stb -I$(ROOT)/third_party/minimp3 -I$(ROOT)/platform/posix -I../common
LDFLAGS     := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x --eh-frame-hdr -L$(TOOLCHAIN)/lib $(LIBS) \
               $(TOOLCHAIN)/lib/crt1.o

CORE_SRC    := $(wildcard $(ROOT)/core/src/*.cpp)
SRC         := $(CORE_SRC) ../common/sce_http_client.cpp gfx.cpp covers.cpp audio.cpp main.cpp
OBJS        := $(addprefix $(OBJ)/,$(notdir $(SRC:.cpp=.o))) $(OBJ)/assets.o $(OBJ)/miniz.o

vpath %.cpp $(ROOT)/core/src $(ROOT)/platform/posix ../common .

.PHONY: all clean
all: $(BUILD)/$(CONTENT_ID).pkg

$(OBJ) $(STAGE)/sce_sys/about $(STAGE)/sce_module:
	mkdir -p $@

# -MMD writes the headers each object depends on, so a changed header rebuilds its users.
# Without it a changed struct layout leaves stale objects and the app crashes at run time.
$(OBJ)/%.o: %.cpp | $(OBJ)
	clang++ $(CXXFLAGS) -MMD -MP -c -o $@ $<

-include $(OBJS:.o=.d)

LANG_FILES  := $(wildcard $(ROOT)/lang/*.json)
$(OBJ)/assets.cpp: $(LANG_FILES) $(ROOT)/cmake/embed_assets.cmake | $(OBJ)
	cmake -DLANG_DIR=$(abspath $(ROOT)/lang) -DOUT=$(abspath $@) \
	      -P $(ROOT)/cmake/embed_assets.cmake

$(OBJ)/assets.o: $(OBJ)/assets.cpp
	clang++ $(CXXFLAGS) -c -o $@ $<

$(OBJ)/miniz.o: $(ROOT)/third_party/miniz/miniz.c | $(OBJ)
	clang $(CFLAGS) -c -o $@ $<

$(STAGE)/eboot.bin: $(OBJS) | $(STAGE)/sce_sys/about
	ld.lld $(OBJS) -o $(BUILD)/app.elf $(LDFLAGS)
	$(BIN)/create-fself -in=$(BUILD)/app.elf -out=$(BUILD)/app.oelf --eboot $@ --paid 0x3800000000000011

# System modules every OpenOrbis app ships; they come from the toolchain, not from this repository.
$(STAGE)/sce_sys/about/right.sprx: | $(STAGE)/sce_sys/about
	cp $(TOOLCHAIN)/samples/hello_world/sce_sys/about/right.sprx $@
$(STAGE)/sce_module/libc.prx: | $(STAGE)/sce_module
	cp $(TOOLCHAIN)/samples/hello_world/sce_module/libc.prx $@
$(STAGE)/sce_module/libSceFios2.prx: | $(STAGE)/sce_module
	cp $(TOOLCHAIN)/samples/hello_world/sce_module/libSceFios2.prx $@
# Fonts of the app: Noto Sans (Latin, Greek, Cyrillic), Noto Sans CJK JP (Japanese, Chinese,
# Korean; about 16 MiB), symbols, mathematics and one-colour emoji.
FONTS := $(wildcard $(ROOT)/third_party/noto/*.ttf) $(ROOT)/third_party/noto-cjk/NotoSansCJKjp-Regular.otf
FONT_ASSETS := $(addprefix assets/,$(notdir $(FONTS)))
vpath %.ttf $(ROOT)/third_party/noto
vpath %.otf $(ROOT)/third_party/noto-cjk
$(STAGE)/assets/%.ttf: %.ttf
	mkdir -p $(dir $@) && cp $< $@
$(STAGE)/assets/%.otf: %.otf
	mkdir -p $(dir $@) && cp $< $@

$(STAGE)/sce_sys/icon0.png: sce_sys/icon0.png | $(STAGE)/sce_sys/about
	cp $< $@

$(STAGE)/sce_sys/param.sfo: Makefile | $(STAGE)/sce_sys/about
	$(PKGTOOL) sfo_new $@
	$(PKGTOOL) sfo_setentry $@ APP_TYPE --type Integer --maxsize 4 --value 1
	$(PKGTOOL) sfo_setentry $@ APP_VER --type Utf8 --maxsize 8 --value '$(VERSION)'
	$(PKGTOOL) sfo_setentry $@ ATTRIBUTE --type Integer --maxsize 4 --value 0
	$(PKGTOOL) sfo_setentry $@ CATEGORY --type Utf8 --maxsize 4 --value 'gd'
	$(PKGTOOL) sfo_setentry $@ CONTENT_ID --type Utf8 --maxsize 48 --value '$(CONTENT_ID)'
	$(PKGTOOL) sfo_setentry $@ DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
	$(PKGTOOL) sfo_setentry $@ SYSTEM_VER --type Integer --maxsize 4 --value 0
	$(PKGTOOL) sfo_setentry $@ TITLE --type Utf8 --maxsize 128 --value '$(TITLE)'
	$(PKGTOOL) sfo_setentry $@ TITLE_ID --type Utf8 --maxsize 12 --value '$(TITLE_ID)'
	$(PKGTOOL) sfo_setentry $@ VERSION --type Utf8 --maxsize 8 --value '$(VERSION)'

PKG_FILES := eboot.bin sce_sys/about/right.sprx sce_sys/param.sfo sce_sys/icon0.png sce_module/libc.prx \
             sce_module/libSceFios2.prx $(FONT_ASSETS)

# The game plugin travels in the package; the app puts it into /data/GoldHEN/plugins at start.
# Build the plugin first, or give its file: make PLUGIN_PRX=/path/to/plugin.prx
PLUGIN_PRX ?= ../plugin/bin/custom4saber.prx
ifneq ($(wildcard $(PLUGIN_PRX)),)
PKG_FILES += assets/custom4saber.prx
$(STAGE)/assets/custom4saber.prx: $(PLUGIN_PRX)
	mkdir -p $(dir $@) && cp $< $@
else
$(warning $(PLUGIN_PRX) not found: the package is built WITHOUT the game plugin)
endif

$(BUILD)/$(CONTENT_ID).pkg: $(addprefix $(STAGE)/,$(PKG_FILES))
	cd $(STAGE) && $(BIN)/create-gp4 -out pkg.gp4 --content-id=$(CONTENT_ID) --files "$(PKG_FILES)"
	cd $(STAGE) && $(PKGTOOL) pkg_build pkg.gp4 ..

clean:
	rm -rf $(BUILD)
