ORBISC      := build/orbisc
ORBIS_CLI   := build/orbis
KERNEL_SRC  := examples/hello/kernel.orb
KERNEL_SSA  := build/kernel.ssa
KERNEL_ASM  := build/kernel.s
KERNEL_OBJ  := build/kernel.o
KERNEL_ELF  := build/kernel.elf
ISO_FILE    := build/orbis.iso
ISO_ROOT    := build/iso_root

LIMINE_DIR  ?= /usr/share/limine

CC          := gcc
AS          := as
LD          := ld
QBE         := qbe
XORRISO     := xorriso
LIMINE_TOOL := limine
QEMU        := qemu-system-x86_64

RUNTIME_CFLAGS := -std=c11 -O2 -g -Wall -Wextra -Werror \
	-ffreestanding -fno-stack-protector -fno-stack-check -fno-lto \
	-fno-PIC -mno-80387 -mno-mmx -mno-sse -mno-sse2 -mno-red-zone \
	-mcmodel=kernel -Iruntime

RUNTIME_SRCS := runtime/boot.c runtime/io.c runtime/fb.c runtime/console.c runtime/keyboard.c runtime/interrupts.c runtime/pmm.c runtime/vmm.c runtime/elf.c runtime/ramfs.c runtime/rtc.c runtime/pci.c runtime/ata.c runtime/sched.c runtime/smp.c runtime/sync.c runtime/gc.c
RUNTIME_ASMS := runtime/isr_stubs.s runtime/sched_switch.s
RUNTIME_OBJS := $(patsubst runtime/%.c,build/rt_%.o,$(RUNTIME_SRCS)) \
	$(patsubst runtime/%.s,build/rt_%.o,$(RUNTIME_ASMS))

LDFLAGS := -m elf_x86_64 -nostdlib -static -z max-page-size=0x1000 \
	--gc-sections -T runtime/linker.ld

.PHONY: all orbisc orbis-cli runtime iso elf-demo run test test-gc clean

all: iso

build:
	@mkdir -p build

$(ORBISC): build $(shell find cmd internal -name '*.go' 2>/dev/null)
	go build -o $(ORBISC) ./cmd/orbisc

orbisc: $(ORBISC)

$(ORBIS_CLI): build cmd/orbis/main.go
	go build -o $(ORBIS_CLI) ./cmd/orbis

orbis-cli: $(ORBIS_CLI)

build/rt_%.o: runtime/%.c runtime/gc.h runtime/io.h runtime/fb.h runtime/console.h runtime/font8x16.h runtime/keyboard.h runtime/interrupts.h runtime/pmm.h runtime/vmm.h runtime/elf.h runtime/ramfs.h runtime/rtc.h runtime/pci.h runtime/ata.h runtime/sched.h runtime/smp.h runtime/sync.h runtime/limine.h | build
	$(CC) $(RUNTIME_CFLAGS) -c $< -o $@

build/rt_%.o: runtime/%.s | build
	$(AS) --64 -o $@ $<

runtime: $(RUNTIME_OBJS)

$(KERNEL_SSA): $(ORBISC) $(KERNEL_SRC) $(wildcard std/*.orb) | build
	./$(ORBISC) -I std -o $(KERNEL_SSA) $(KERNEL_SRC)

$(KERNEL_ASM): $(KERNEL_SSA) | build
	$(QBE) -t amd64_sysv -o $(KERNEL_ASM) $(KERNEL_SSA)

$(KERNEL_OBJ): $(KERNEL_ASM) | build
	$(AS) --64 -o $(KERNEL_OBJ) $(KERNEL_ASM)

$(KERNEL_ELF): $(KERNEL_OBJ) $(RUNTIME_OBJS) runtime/linker.ld | build
	$(LD) $(LDFLAGS) -o $(KERNEL_ELF) $(RUNTIME_OBJS) $(KERNEL_OBJ)

iso: $(KERNEL_ELF) tools/limine.conf
	@rm -rf $(ISO_ROOT)
	@mkdir -p $(ISO_ROOT)/boot/limine $(ISO_ROOT)/EFI/BOOT
	cp -v $(KERNEL_ELF) $(ISO_ROOT)/boot/kernel.elf
	cp -v tools/limine.conf $(ISO_ROOT)/boot/limine/limine.conf
	cp -v $(LIMINE_DIR)/limine-bios.sys \
		$(LIMINE_DIR)/limine-bios-cd.bin \
		$(LIMINE_DIR)/limine-uefi-cd.bin \
		$(ISO_ROOT)/boot/limine/
	cp -v $(LIMINE_DIR)/BOOTX64.EFI $(ISO_ROOT)/EFI/BOOT/
	cp -v $(LIMINE_DIR)/BOOTIA32.EFI $(ISO_ROOT)/EFI/BOOT/
	$(XORRISO) -as mkisofs -R -r -J \
		-b boot/limine/limine-bios-cd.bin \
		-no-emul-boot -boot-load-size 4 -boot-info-table -hfsplus \
		-apm-block-size 2048 --efi-boot boot/limine/limine-uefi-cd.bin \
		-efi-boot-part --efi-boot-image --protective-msdos-label \
		$(ISO_ROOT) -o $(ISO_FILE)
	$(LIMINE_TOOL) bios-install $(ISO_FILE)

run: iso
	$(QEMU) -cdrom $(ISO_FILE) -serial stdio -display none -no-reboot

elf-demo: $(ORBISC) $(RUNTIME_OBJS) $(patsubst runtime/%.s,build/rt_%.o,$(RUNTIME_ASMS)) examples/elf_loader/hello_user.s tools/user.ld examples/elf_loader/kernel.orb
	$(AS) --64 -o build/hello_user.o examples/elf_loader/hello_user.s
	$(LD) -m elf_x86_64 -nostdlib -static -z max-page-size=0x1000 -T tools/user.ld -o build/hello_user.elf build/hello_user.o
	./$(ORBISC) -I std -o build/elf_demo.ssa examples/elf_loader/kernel.orb
	$(QBE) -t amd64_sysv -o build/elf_demo.s build/elf_demo.ssa
	$(AS) --64 -o build/elf_demo.o build/elf_demo.s
	$(LD) $(LDFLAGS) -o build/elf_demo.elf $(RUNTIME_OBJS) build/elf_demo.o
	@rm -rf build/elf_iso_root
	@mkdir -p build/elf_iso_root/boot/limine build/elf_iso_root/EFI/BOOT
	cp build/elf_demo.elf build/elf_iso_root/boot/kernel.elf
	cp build/hello_user.elf build/elf_iso_root/boot/hello_user.elf
	@printf 'timeout: 0\nserial: yes\n\n/Orbis ELF64 Loader Demo\n    protocol: limine\n    path: boot():/boot/kernel.elf\n    module_path: boot():/boot/hello_user.elf\n' > build/elf_iso_root/boot/limine/limine.conf
	cp $(LIMINE_DIR)/limine-bios.sys $(LIMINE_DIR)/limine-bios-cd.bin $(LIMINE_DIR)/limine-uefi-cd.bin build/elf_iso_root/boot/limine/
	cp $(LIMINE_DIR)/BOOTX64.EFI $(LIMINE_DIR)/BOOTIA32.EFI build/elf_iso_root/EFI/BOOT/
	$(XORRISO) -as mkisofs -R -r -J \
		-b boot/limine/limine-bios-cd.bin \
		-no-emul-boot -boot-load-size 4 -boot-info-table -hfsplus \
		-apm-block-size 2048 --efi-boot boot/limine/limine-uefi-cd.bin \
		-efi-boot-part --efi-boot-image --protective-msdos-label \
		build/elf_iso_root -o build/elf_demo.iso
	$(LIMINE_TOOL) bios-install build/elf_demo.iso

test:
	go test ./...

test-gc: | build
	$(CC) -std=c11 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
		-Iruntime -DORBIS_HOST_TEST runtime/gc.c runtime/gc_test.c -o build/gc_test
	./build/gc_test

clean:
	rm -rf build
