#include <stdint.h>
#include "../header/filesystem/ext2.h"

#define BLOCK_COUNT 16

#define READ 0 
#define READ_DIR 1 
#define WRITE 2 
#define DELETE 3
#define GET 4
#define PUT 5 
#define PUTS 6 
#define KEYBOARD 7
#define CLEAR 8

#define MAX_COMMAND_SIZE 1024

static char path[1024];
static int path_size = 0;
static uint32_t current_dir = 1;
static char command[MAX_COMMAND_SIZE];
static int command_size = 0;

void syscall(uint32_t eax, uint32_t ebx, uint32_t ecx, uint32_t edx) {
    __asm__ volatile("mov %0, %%ebx" : /* <Empty> */ : "r"(ebx));
    __asm__ volatile("mov %0, %%ecx" : /* <Empty> */ : "r"(ecx));
    __asm__ volatile("mov %0, %%edx" : /* <Empty> */ : "r"(edx));
    __asm__ volatile("mov %0, %%eax" : /* <Empty> */ : "r"(eax));
    // Note : gcc usually use %eax as intermediate register,
    //        so it need to be the last one to mov
    __asm__ volatile("int $0x30");
}

void get_command() {
    command_size = 0;
    while(true) {
        char c;
        syscall(GET, (uint32_t) &c, 0, 0);
        if (c) {
            if (c == '\n' || command_size + 1 >= MAX_COMMAND_SIZE){
                syscall(PUTS, (uint32_t) "\n", 1, 0xF);
                break;
            }
            if (c == '\b') {
                if (command_size == 0) continue;
                syscall(PUTS, (uint32_t) "\b", 1, 0xF);
                command_size--;
            } else {
                syscall(PUTS, (uint32_t) &c, 1, 0xF);
                command[command_size++] = c;
            }
        }
    }
    command[command_size] = '\0';
}

void change_directory() {
    struct BlockBuffer bl[2] = {0};
     struct EXT2DriverRequest req = {
        .buf = &bl,
        .parent_inode = current_dir,
        .buffer_size = BLOCK_SIZE * BLOCK_COUNT,
        .name_len = command_size - 3,  // "cd " = 3 chars
        .name = command + 3            // Skip "cd "
    };

    int8_t result;
    syscall(READ_DIR, (uint32_t) &req, (uint32_t) &result, 0);

    if (result == 0) {
        struct EXT2Inode *inode = (struct EXT2Inode *) (req.buf);
        struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *) inode->i_block[0];
        current_dir = entry->inode;
        memcpy(path + path_size, get_entry_name(entry), entry->name_len);
    } else {
        syscall(PUTS, (uint32_t) "Directory not found\n", 20, 0xC);
    }
}

void run_command() {
    if (strncmp(command, "clear", 5) == 0) {
        syscall(CLEAR, 0, 0, 0);
    } else if (strncmp(command, "cd", 2) == 0) {
        change_directory();
    } else {
        syscall(PUTS, (uint32_t) "Command not found\n", 18, 0xF);
    }
}

int main(void) {
    struct BlockBuffer bl[2] = {0};
    struct EXT2DriverRequest request = {
        .buf = &bl,
        .name = "shell",
        .parent_inode = 1,
        .buffer_size = BLOCK_SIZE * BLOCK_COUNT,
        .name_len = 5
    };
    int32_t retcode;
    syscall(READ, (uint32_t) &request, (uint32_t) &retcode, 0);

    syscall(KEYBOARD, 0, 0, 0);

    while (true) {
        syscall(PUTS, (uint32_t) "owo@OS", 6, 0xF);
        syscall(PUTS, (uint32_t) ": ", 2, 0xF);
        get_command();
        run_command();
    }

    return 0;
}