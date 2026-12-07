# vaf-install -- one payload for the image and the icon.
#
#   make                  -> build/vaf-install.bin
#   make WITH_ELF=1       -> also build/vaf-install.elf
#   make ARCHIVE_URL=... [ARCHIVE_URL_2=...]  -> download URLs baked in
#   make WITH_SAVE=1      -> also write localstorage.aes into the console's save
#   make WITH_GUARD=1     -> also lock the patch folder against the console
#
# The bin is the payload laid out by src/bin.ld, which a bin loader on port 9090
# takes: it wants ELF magic and a payload that needs no relocations, not a copy
# of the sections. The elf for elfldr on port 9021 is only built with WITH_ELF=1.
#
# The payload is freestanding: no SDK, no libc, the host gcc and the small
# runtime in src/ps4. Everything the console's own libraries provide (network,
# HTTPS, the save layer) is looked up at run time.

CC ?= gcc
ARCHIVE_URL ?=

GCC_INCLUDE := $(shell $(CC) -print-file-name=include)
RUNTIME := src/ps4

SRCS := $(sort $(wildcard src/*.c)) \
        $(sort $(wildcard $(RUNTIME)/*.c))
HDRS := $(sort $(wildcard src/*.h)) \
        $(sort $(wildcard $(RUNTIME)/*.h)) \
        $(sort $(wildcard $(RUNTIME)/include/*.h)) \
        $(sort $(wildcard $(RUNTIME)/include/sys/*.h)) \
        $(sort $(wildcard $(RUNTIME)/include/ps4/*.h))

BUILD := build
ELF := $(BUILD)/vaf-install.elf
BIN := $(BUILD)/vaf-install.bin
BIN_SCRIPT := src/bin.ld

CFLAGS := -std=c99 -O2 -Wall -Wextra \
          -ffreestanding -fno-stack-protector \
          -fno-asynchronous-unwind-tables -fno-unwind-tables -fPIE \
          -nostdinc -isystem $(GCC_INCLUDE) \
          -Isrc -I$(RUNTIME)/include -I$(RUNTIME)

# The save step is left out of the default payload: writing into the console's
# Vue save is only wanted for the save-based install. WITH_SAVE=1 adds the code
# back as a step of its own.
ifneq ($(WITH_SAVE),)
CFLAGS += -DWITH_SAVE=1
else
SRCS := $(filter-out src/save.c,$(SRCS))
endif

# The update guard is a step of its own, off unless it is asked for: it locks
# /user/patch/CUSA00960 so the console cannot replace the patch.
ifneq ($(WITH_GUARD),)
CFLAGS += -DWITH_GUARD=1
else
SRCS := $(filter-out src/guard.c,$(SRCS))
endif

ifneq ($(ARCHIVE_URL),)
CFLAGS += -DARCHIVE_URL='"$(ARCHIVE_URL)"'
endif

# Tried after ARCHIVE_URL. A plain http URL on the local network is what a
# console whose TLS stack cannot do ECDSA certificates needs.
ifneq ($(ARCHIVE_URL_2),)
CFLAGS += -DARCHIVE_URL_2='"$(ARCHIVE_URL_2)"'
endif

# ET_DYN with no interpreter, and only R_X86_64_RELATIVE relocations, because
# that is all elfldr applies.
LDFLAGS := -nostdlib -nostartfiles -static-pie \
           -Wl,-e,_start -Wl,--build-id=none \
           -Wl,-z,max-page-size=0x1000 -Wl,-z,noexecstack

# The same code at address 0, linked as a plain executable with src/bin.ld so
# that the image holds nothing the loader would have to relocate or clear.
BIN_CFLAGS := $(CFLAGS) -DBINLOADER=1
BIN_LDFLAGS := -nostdlib -nostartfiles -static \
               -Wl,-e,_start -Wl,--build-id=none \
               -Wl,-T,$(BIN_SCRIPT) \
               -Wl,-z,max-page-size=0x1000 -Wl,-z,noexecstack \
               -Wl,--no-warn-rwx-segments

# The elf is optional: only a bin loader is needed for the usual install, and
# elfldr takes the bin as well.
ifeq ($(WITH_ELF),)
ARTIFACTS := $(BIN)
BIN_DEPS :=
else
ARTIFACTS := $(ELF) $(BIN)
BIN_DEPS := $(ELF)
endif

all: $(ARTIFACTS)

$(ELF): $(SRCS) $(HDRS)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(SRCS) $(LDFLAGS) -o $@

$(BIN): $(SRCS) $(HDRS) $(BIN_SCRIPT) $(BIN_DEPS)
	@mkdir -p $(BUILD)
ifeq ($(ARCHIVE_URL),)
	@echo "warning: no ARCHIVE_URL given -- the payload installs from the local files only" >&2
endif
ifneq ($(WITH_ELF),)
	@if readelf -rW $(ELF) | grep -q 'R_X86_64'; then \
	  echo "error: the payload still needs relocations, the loader applies none" >&2; \
	  exit 1; \
	fi
endif
	$(CC) $(BIN_CFLAGS) $(SRCS) $(BIN_LDFLAGS) -o $@
	@echo "==> $@ ($$(ls -lh $@ | awk '{print $$5}'))"

bin: $(BIN)

clean:
	rm -rf $(BUILD)

.PHONY: all bin clean
