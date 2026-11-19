# vaf-install -- one payload for the image, the save and the icon.
#
#   make                  -> vaf-install.elf
#   make check            -> build, then check the ELF is shaped the way elfldr loads it
#   make ARCHIVE_URL=...  -> build with another download URL baked in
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

ELF := vaf-install.elf

CFLAGS := -std=c99 -O2 -Wall -Wextra \
          -ffreestanding -fno-stack-protector \
          -fno-asynchronous-unwind-tables -fno-unwind-tables -fPIE \
          -nostdinc -isystem $(GCC_INCLUDE) \
          -Isrc -I$(RUNTIME)/include -I$(RUNTIME)

ifneq ($(ARCHIVE_URL),)
CFLAGS += -DVAF_ARCHIVE_URL='"$(ARCHIVE_URL)"'
endif

# ET_DYN with no interpreter, and only R_X86_64_RELATIVE relocations, because
# that is all elfldr applies.
LDFLAGS := -nostdlib -nostartfiles -static-pie \
           -Wl,-e,_start -Wl,--build-id=none \
           -Wl,-z,max-page-size=0x1000 -Wl,-z,noexecstack

all: $(ELF)

$(ELF): $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) $(SRCS) $(LDFLAGS) -o $@

check: $(ELF)
	python3 tools/check_elf.py $(ELF)

clean:
	rm -f $(ELF)

.PHONY: all check test clean

test:
	./tools/test.sh
