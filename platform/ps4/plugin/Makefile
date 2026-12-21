# Custom4Saber game plugin for GoldHEN (Beat Saber 2.04).
# Needs OO_PS4_TOOLCHAIN (OpenOrbis PS4 Toolchain) and GOLDHEN_SDK (GoldHEN Plugins SDK, built:
# libGoldHEN_Hook.a and build/crtprx.o), clang and ld.lld. Run `make`; the plugin lands in bin/.

TOOLCHAIN  := $(OO_PS4_TOOLCHAIN)
GH_SDK     := $(GOLDHEN_SDK)

NAME    := custom4saber
INTDIR  := build
OUTDIR  := bin
TARGET  := $(OUTDIR)/$(NAME).prx
ELF     := $(INTDIR)/$(NAME).elf
OELF    := $(INTDIR)/$(NAME).oelf

LIBS    := -lSceLibcInternal -lGoldHEN_Hook -lkernel -lSceSysmodule -lSceSystemService -lSceUserService

CC      := clang
LD      := ld.lld

CFLAGS  := -D__FINAL__=1 --target=x86_64-pc-freebsd12-elf -fPIC -funwind-tables -O1 -c \
           -Wall -fno-omit-frame-pointer -isysroot $(TOOLCHAIN) -isystem $(TOOLCHAIN)/include -I$(GH_SDK)/include
LDFLAGS := -m elf_x86_64 -pie --script $(TOOLCHAIN)/link.x -e _init --eh-frame-hdr -L$(TOOLCHAIN)/lib -L$(GH_SDK) $(LIBS)

OBJS    := $(INTDIR)/main.o

.PHONY: all clean
all: $(TARGET)

$(INTDIR) $(OUTDIR):
	mkdir -p $@

$(INTDIR)/main.o: main.c customdata.c customdata_targets.h fields.h lightid_tables.h | $(INTDIR)
	$(CC) $(CFLAGS) -o $@ $<

$(TARGET): $(OBJS) | $(OUTDIR)
	$(LD) $(GH_SDK)/build/crtprx.o $(OBJS) -o $(ELF) $(LDFLAGS)
	$(TOOLCHAIN)/bin/linux/create-fself -in=$(ELF) -out=$(OELF) --lib=$(TARGET) --paid 0x3800000000000011

clean:
	rm -rf $(INTDIR) $(OUTDIR)
