.PHONY: all clean iso run

CC=gcc
CFLAGS=-m32 -ffreestanding -fno-builtin -fno-stack-protector -O2 -Wall
LDFLAGS=-m elf_i386 -T src/grub/linker.ld
OBJCPY=objcopy

all: iso

build/kernel.bin: src/grub/entry.S src/grub/kernel.c
	mkdir -p build
	$(CC) $(CFLAGS) -c src/grub/kernel.c -o build/kernel.o
	$(CC) $(CFLAGS) -c src/grub/entry.S -o build/entry.o
	ld $(LDFLAGS) -o build/kernel.elf build/entry.o build/kernel.o
	$(OBJCPY) -O binary build/kernel.elf build/kernel.bin

iso: build/kernel.bin
	mkdir -p iso/boot/grub
	cp build/kernel.elf iso/boot/
	cp iso/grub.cfg iso/boot/grub/
	grub-mkrescue -o mini-os.iso iso

run: iso
	qemu-system-x86_64 -cdrom mini-os.iso -m 512M -serial stdio

clean:
	rm -rf build mini-os.iso iso/boot
