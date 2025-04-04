# Compiler & linker
ASM           = nasm
LIN           = ld
CC            = gcc

# Directory
SOURCE_FOLDER = src
OUTPUT_FOLDER = bin
ISO_NAME      = OS2025

# Flags
WARNING_CFLAG = -Wall -Wextra -Werror
DEBUG_CFLAG   = -fshort-wchar -g
STRIP_CFLAG   = -nostdlib -fno-stack-protector -nostartfiles -nodefaultlibs -ffreestanding
CFLAGS        = $(DEBUG_CFLAG) $(WARNING_CFLAG) $(STRIP_CFLAG) -m32 -c -I$(SOURCE_FOLDER)
AFLAGS        = -f elf32 -g -F dwarf
LFLAGS        = -T $(SOURCE_FOLDER)/linker.ld -melf_i386


run: all
	@qemu-system-i386 -s -cdrom $(OUTPUT_FOLDER)/$(ISO_NAME).iso
all: build
build: iso
clean:
	rm -rf *.o *.iso $(OUTPUT_FOLDER)/kernel



kernel:
	@mkdir -p $(OUTPUT_FOLDER)/codec/cpu
	@mkdir -p $(OUTPUT_FOLDER)/codec/ch1
	@$(ASM) $(AFLAGS) $(SOURCE_FOLDER)/kernel-entrypoint.s -o $(OUTPUT_FOLDER)/kernel-entrypoint.o
	@$(ASM) $(AFLAGS) $(SOURCE_FOLDER)/intsetup.s -o $(OUTPUT_FOLDER)/intsetup.o
	@$(CC) $(CFLAGS) $(SOURCE_FOLDER)/kernel.c -o $(OUTPUT_FOLDER)/kernel.o
	@$(CC) $(CFLAGS) $(SOURCE_FOLDER)/codec/cpu/gdt.c -o $(OUTPUT_FOLDER)/codec/cpu/gdt.o
	@$(CC) $(CFLAGS) $(SOURCE_FOLDER)/codec/cpu/idt.c -o $(OUTPUT_FOLDER)/codec/cpu/idt.o
	@$(CC) $(CFLAGS) $(SOURCE_FOLDER)/codec/ch1/framebuffer.c -o $(OUTPUT_FOLDER)/codec/ch1/framebuffer.o
	@$(CC) $(CFLAGS) $(SOURCE_FOLDER)/codec/ch1/portio.c -o $(OUTPUT_FOLDER)/codec/ch1/portio.o
	@$(CC) $(CFLAGS) $(SOURCE_FOLDER)/codec/ch1/interrupt.c -o $(OUTPUT_FOLDER)/codec/ch1/interrupt.o
	@$(CC) $(CFLAGS) $(SOURCE_FOLDER)/codec/ch1/keyboard.c -o $(OUTPUT_FOLDER)/codec/ch1/keyboard.o

	@echo Linking object files and generating elf32...
	@$(LIN) $(LFLAGS) bin/*.o bin/codec/ch1/*.o bin/codec/cpu/*.o -o $(OUTPUT_FOLDER)/kernel
	@rm -f *.o

iso: kernel
	@echo Creating iso image...
	@mkdir -p $(OUTPUT_FOLDER)/iso/boot/grub
	@cp $(OUTPUT_FOLDER)/kernel     $(OUTPUT_FOLDER)/iso/boot/
	@cp other/grub1                 $(OUTPUT_FOLDER)/iso/boot/grub/
	@cp $(SOURCE_FOLDER)/menu.lst   $(OUTPUT_FOLDER)/iso/boot/grub/
	@genisoimage -R -b boot/grub/grub1 -no-emul-boot -boot-load-size 4 -A os -input-charset utf8 -quiet -boot-info-table -o $(OUTPUT_FOLDER)/OS2025.iso $(OUTPUT_FOLDER)/iso
	@rm -r $(OUTPUT_FOLDER)/iso/
	@echo Build successful!
