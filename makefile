# Project name and directories
PROJECT_NAME  = OS2025
SRC_DIR       = src
BUILD_DIR     = bin
INCLUDE_DIR   = src
DISK_NAME     = storage

# Tools
CC      = gcc
ASM     = nasm
LINKER  = ld
GENISO  = genisoimage

# Source files - automatically find all .c and .s files
C_SOURCES := $(shell find $(SRC_DIR) \( -path "$(SRC_DIR)/external" -o -path "$(SRC_DIR)/user" \) -prune -o -name "*.c" -print)
ASM_SOURCES := $(shell find $(SRC_DIR) \( -path "$(SRC_DIR)/external" -o -path "$(SRC_DIR)/user" \) -prune -o -name "*.s" -print)

# Object files
C_OBJECTS   := $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.o,$(C_SOURCES))
ASM_OBJECTS := $(patsubst $(SRC_DIR)/%.s,$(BUILD_DIR)/%.o,$(ASM_SOURCES))
ALL_OBJECTS := $(C_OBJECTS) $(ASM_OBJECTS)

# Flags
WARNING_CFLAGS = -Wall -Wextra -Werror
DEBUG_CFLAGS   = -fshort-wchar -g
STRIP_CFLAGS   = -nostdlib -fno-stack-protector -nostartfiles -nodefaultlibs -ffreestanding
CFLAGS         = $(DEBUG_CFLAGS) $(WARNING_CFLAGS) $(STRIP_CFLAGS) -m32 -c -I$(INCLUDE_DIR)
ASMFLAGS       = -f elf32 -g -F dwarf
LDFLAGS        = -T $(SRC_DIR)/linker.ld -melf_i386
ISOFLAGS       = -R -b boot/grub/grub1 -no-emul-boot -boot-load-size 4 -A os -input-charset utf8 -quiet -boot-info-table

# Targets
.PHONY: all clean build iso run

all: clean disk insert-shell insert-clock run 

# Create directories for object files
$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $< -o $@

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.s
	@mkdir -p $(dir $@)
	$(ASM) $(ASMFLAGS) $< -o $@

# Link everything together
$(BUILD_DIR)/kernel: $(ALL_OBJECTS)
	@echo "Linking object files to generate elf32..."
	$(LINKER) $(LDFLAGS) $(ALL_OBJECTS) -o $@

# Build kernel
kernel: $(BUILD_DIR)/kernel

# Create ISO image
iso: kernel
	@mkdir -p $(BUILD_DIR)/iso/boot/grub
	@cp $(BUILD_DIR)/kernel $(BUILD_DIR)/iso/boot/
	@cp other/grub1 $(BUILD_DIR)/iso/boot/grub/
	@cp $(SRC_DIR)/menu.lst $(BUILD_DIR)/iso/boot/grub/
	@cd $(BUILD_DIR) && $(GENISO) $(ISOFLAGS) -o $(PROJECT_NAME).iso iso
	@echo "ISO created: $(BUILD_DIR)/$(PROJECT_NAME).iso"
	@rm -r $(BUILD_DIR)/iso/

# Build everything
build: clean disk insert-shell insert-clock iso

# Run in QEMU
run: build
	@echo "Starting QEMU..."
	@qemu-system-i386 -s -S -drive file=bin/storage.bin,format=raw,if=ide,index=0,media=disk -cdrom $(BUILD_DIR)/$(PROJECT_NAME).iso

# Clean build files
clean:
	@echo "Cleaning build files..."
	@rm -rf $(BUILD_DIR)/*

# Create disk image

disk:
	@qemu-img create -f raw $(BUILD_DIR)/$(DISK_NAME).bin 4M

inserter:
	@$(CC) -I$(INCLUDE_DIR) -Wno-builtin-declaration-mismatch -g -I$(SRC_DIR) \
			$(SRC_DIR)/stdlib/string.c \
			$(SRC_DIR)/ext2.c \
			$(SRC_DIR)/external/external-inserter.c \
			-o $(BUILD_DIR)/inserter

user-shell:
	@$(ASM) $(ASMFLAGS) $(SRC_DIR)/user/crt0.s -o crt0.o
	@$(CC)  $(CFLAGS) -fno-pie $(SRC_DIR)/user/user-shell.c -o user-shell.o
	@$(CC)  $(CFLAGS) -fno-pie $(SRC_DIR)/stdlib/string.c -o string.o 
	@$(CC)  $(CFLAGS) -fno-pie $(SRC_DIR)/ext2.c -o ext2.o
	@$(CC)  $(CFLAGS) -fno-pie $(SRC_DIR)/disk.c -o disk.o
	@$(CC)  $(CFLAGS) -fno-pie $(SRC_DIR)/portio.c -o portio.o
	@$(LINKER) -T $(SRC_DIR)/user/user-linker.ld -melf_i386 --oformat=binary \
			crt0.o user-shell.o string.o ext2.o disk.o portio.o -o $(BUILD_DIR)/shell
	@echo Linking object shell object files and generate flat binary...
	@$(LINKER) -T $(SRC_DIR)/user/user-linker.ld -melf_i386 --oformat=elf32-i386 \
			crt0.o user-shell.o string.o ext2.o disk.o portio.o -o $(BUILD_DIR)/shell_elf
	@echo Linking object shell object files and generate ELF32 for debugging...
	@size --target=binary $(BUILD_DIR)/shell
	@rm -f *.o


insert-shell: inserter user-shell
	@echo Inserting shell into root directory... 
	@cd $(BUILD_DIR); ./inserter shell 1 $(DISK_NAME).bin

clock:
	@$(ASM) $(ASMFLAGS) $(SRC_DIR)/user/crt0.s -o crt0.o
	@$(CC)  $(CFLAGS) -fno-pie $(SRC_DIR)/clock.c -o clock.o
	@$(CC)  $(CFLAGS) -fno-pie $(SRC_DIR)/portio.c -o portio.o
	@$(CC)  $(CFLAGS) -fno-pie $(SRC_DIR)/stdlib/string.c -o string.o
	@$(LINKER) -T $(SRC_DIR)/user/user-linker.ld -melf_i386 --oformat=binary \
        crt0.o clock.o portio.o string.o -o $(BUILD_DIR)/clock
	@echo Linking object clock object files and generate flat binary...
	@$(LINKER) -T $(SRC_DIR)/user/user-linker.ld -melf_i386 --oformat=elf32-i386 \
        crt0.o clock.o portio.o string.o -o $(BUILD_DIR)/clock_elf
	@echo Linking object clock object files and generate ELF32 for debugging...
	@size --target=binary $(BUILD_DIR)/clock
	@rm -f *.o

insert-clock: inserter clock
	@echo Inserting clock into root directory...
	@cd $(BUILD_DIR); ./inserter clock 1 $(DISK_NAME).bin