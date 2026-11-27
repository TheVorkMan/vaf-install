# vaf-install -- one payload for the image, the save and the icon.
#
#   make                  -> build/vaf-install.elf, no download URL, local files only
#   make ARCHIVE_URL=... [ARCHIVE_URL_2=...]  -> download URLs baked in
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

CFLAGS := -std=c99 -O2 -Wall -Wextra \
          -ffreestanding -fno-stack-protector \
          -fno-asynchronous-unwind-tables -fno-unwind-tables -fPIE \
          -nostdinc -isystem $(GCC_INCLUDE) \
          -Isrc -I$(RUNTIME)/include -I$(RUNTIME)

ifneq ($(ARCHIVE_URL),)
CFLAGS += -DVAF_ARCHIVE_URL='"$(ARCHIVE_URL)"'
endif

# Tried after ARCHIVE_URL. A plain http URL on the local network is what a
# console whose TLS stack cannot do ECDSA certificates needs.
ifneq ($(ARCHIVE_URL_2),)
CFLAGS += -DVAF_ARCHIVE_URL_2='"$(ARCHIVE_URL_2)"'
endif

# ET_DYN with no interpreter, and only R_X86_64_RELATIVE relocations, because
# that is all elfldr applies.
LDFLAGS := -nostdlib -nostartfiles -static-pie \
           -Wl,-e,_start -Wl,--build-id=none \
           -Wl,-z,max-page-size=0x1000 -Wl,-z,noexecstack

all: $(ELF)

$(ELF): $(SRCS) $(HDRS)
	@mkdir -p $(BUILD)
ifeq ($(ARCHIVE_URL),)
	@echo "warning: no ARCHIVE_URL given -- the ELF installs from the local files only" >&2
endif
	$(CC) $(CFLAGS) $(SRCS) $(LDFLAGS) -o $@

clean:
	rm -rf $(BUILD)

.PHONY: all clean
