#include <stdint.h>
#include "../header/filesystem/ext2.h"
#include "../header/stdlib/string.h"    // untuk strlen()
#include "../header/text/framebuffer.h"   // untuk puts()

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

static uint32_t current_dir_inode = 1;
// struct FAT32DirectoryTable current_dir;
char command[MAX_COMMAND_SIZE];
int command_size = 0;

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
            if (c == '\b' && command_size > 0) {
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

static void do_mkdir(const char *dirname) {
    // Hitung panjang nama
    uint8_t name_len = strlen(dirname);

    // Siapkan request: buffer_size = 0 → driver tahu ini direktori
    struct EXT2DriverRequest req = {
        .buf           = NULL,
        .name          = (char*)dirname,
        .name_len      = name_len,
        .parent_inode  = current_dir_inode,
        .buffer_size   = 0,
        .is_directory  = true
    };

    // Panggil syscall WRITE untuk buat direktori
    int32_t retcode = 0;
    syscall(WRITE, (uint32_t)&req, (uint32_t)&retcode, 0);

    // Tampilkan hasilnya
    if (retcode == 0) {
        syscall(PUTS, (uint32_t)"[mkdir] OK\n", 10, 0xF);
    } else {
        syscall(PUTS, (uint32_t)"[mkdir] ERR\n", 11, 0xF);
    }
}

void run_command() {
    if (strncmp(command, "clear", 5) == 0) {
        syscall(CLEAR, 0, 0, 0);
    } else if (strncmp(command, "ls", 2) == 0) {
        // 1) siapkan buffer dan request untuk READ_DIR
        struct BlockBuffer bls[BLOCK_COUNT] = {0};
        struct EXT2DriverRequest req = {
            .buf          = bls,
            .name         = ".",
            .name_len     = 1,
            .parent_inode = current_dir_inode,        // root
            .buffer_size  = BLOCK_SIZE * BLOCK_COUNT
        };
        int32_t retcode = 0;
        // 2) panggil syscall untuk baca direktori
        syscall(READ_DIR, (uint32_t)&req, (uint32_t)&retcode, 0);
        if (retcode != 0) {
            // kalau gagal, hentikan dan laporkan
            syscall(PUTS, (uint32_t)"[ls] READ_DIR ERR\n", 18, 0xF);
            return;
        }

        // 2) parsing buffer: dapatkan pointer ke data block pertama
        uint8_t *dir_ptr = bls[0].buf;
        // 3) cari offset entri pertama setelah "." dan ".."
        uint32_t offset = get_dir_first_child_offset(dir_ptr);
        struct EXT2DirectoryEntry *entry = get_directory_entry(dir_ptr, offset);

        // 4) loop sampai inode==0
        while (entry && entry->inode != 0) {
            // cetak nama (tidak perlu null-terminate, PUTS pakai length)
            syscall(PUTS, (uint32_t)get_entry_name(entry), entry->name_len, 0xF);
            syscall(PUTS, (uint32_t)"\n", 1, 0xF);
            entry = get_next_directory_entry(entry);
        }
    } else if (strncmp(command, "cat ", 4) == 0) {
        char *file = command + 4;
        uint8_t file_len = strlen(file);

        // 2) siapkan satu BlockBuffer untuk konten
        struct BlockBuffer data = {0};
        struct EXT2DriverRequest req = {
            .buf           = &data,
            .name          = file,
            .name_len      = file_len,
            .parent_inode  = current_dir_inode,                       // root
            .buffer_size   = BLOCK_SIZE * BLOCK_COUNT,
            .is_directory  = false
        };
        int32_t ret = 0;

        // 3) panggil syscall READ
        syscall(READ,(uint32_t)&req,(uint32_t)&ret, 0);

        // 4) jika error, laporkan
        if (ret != 0) {
            syscall(PUTS, (uint32_t)"[cat] READ ERR\n", 16, 0xF);
            return;
        }

        // 5) cetak kontennya (data.buf sudah di–zero, jadi strlen mengukur panjang sebenarnya)
        uint32_t len = strlen((char*)data.buf);
        if (len > 0) {
            syscall(PUTS,(uint32_t)data.buf,len,0xF);
        }
    }  else if (strncmp(command, "mkdir ", 6) == 0) {
        char *dirname = command + 6;
        do_mkdir(dirname);
   }  else {
        syscall(PUTS, (uint32_t) "Command not found\n", 18, 0xF);
    }
}

int main(void) {
    syscall(KEYBOARD, 0, 0, 0);
    {
        struct BlockBuffer write_buf[BLOCK_COUNT] = {0};
        const char *msg = "Hello from Ext2 FS!\n";
        // copy pesan ke buffer driver
        memcpy(write_buf[0].buf, msg, strlen(msg));
        struct EXT2DriverRequest wr_req = {
            .buf          = write_buf,
            .name         = "hello.txt",
            .name_len     = strlen("hello.txt"),
            .parent_inode = current_dir_inode,
            .buffer_size  = strlen(msg),
        };
        int32_t wret;
        syscall(WRITE, (uint32_t)&wr_req, (uint32_t)&wret, 0);
        // (abaikan wret==0 atau !=0 untuk testing awal)
    }
    {
        struct BlockBuffer write_buf[BLOCK_COUNT] = {0};
        const char *msg = "Hello from\n babimo!\n";
        // copy pesan ke buffer driver
        memcpy(write_buf[0].buf, msg, strlen(msg));
        struct EXT2DriverRequest wr_req = {
            .buf          = write_buf,
            .name         = "babimo",
            .name_len     = strlen("babimo"),
            .parent_inode = current_dir_inode,
            .buffer_size  = strlen(msg),
        };
        int32_t wret;
        syscall(WRITE, (uint32_t)&wr_req, (uint32_t)&wret, 0);
        // (abaikan wret==0 atau !=0 untuk testing awal)
    }
    while (true) {
        syscall(PUTS, (uint32_t) "owo@OS", 6, 0xF);
        syscall(PUTS, (uint32_t) ": ", 2, 0xF);
        get_command();
        run_command();
    }
    return 0;
}