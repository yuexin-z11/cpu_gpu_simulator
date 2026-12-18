# rebuilds programs/bin/*.elf; needs a RISC-V GCC that targets rv32im,
# e.g. riscv64-unknown-elf-gcc (precompiled binaries are already in bin/)
# rv32im_zicsr: GCC 12+ needs Zicsr for the csrr in socsim.h

CROSS   ?= riscv64-unknown-elf-
CC      := $(CROSS)gcc
CFLAGS  := -march=rv32im_zicsr -mabi=ilp32 -O2 -ffreestanding -nostdlib -static \
           -fno-builtin -Isrc
LDFLAGS := -T src/common/link.ld -Wl,--no-warn-rwx-segments

PROGRAMS := vecadd vecadd_strided branchy branchy_aligned matmul pipeline pipeline_sync

all: $(PROGRAMS:%=bin/%.elf)

bin/%.elf: src/%.c src/common/crt0.S src/common/socsim.h src/common/link.ld
	$(CC) $(CFLAGS) $(LDFLAGS) src/common/crt0.S $< -o $@

clean:
	rm -f bin/*.elf

.PHONY: all clean
