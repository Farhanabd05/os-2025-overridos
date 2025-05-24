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

static char path[1024];
static int path_size = 0;
static uint32_t current_dir_inode = 1;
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
    size_t name_len = command_size - 3;    // panjang nama argumen setelah "cd "
    char *name = command + 3;              // ptr ke argumen

    // → nanti kita isi kode untuk naik ke parent
    if (name_len == 2 && name[0]=='.' && name[1]=='.') {
        uint32_t parent = ext2_get_parent_inode(current_dir_inode);
        if (parent == current_dir_inode) {
            syscall(PUTS, (uint32_t)"Already at root\n", 16, 0xC);
        } else {
            current_dir_inode = parent;
            syscall(PUTS, (uint32_t)"Changed to parent directory\n", 28, 0xF);
        }
        return;  // <- **penting**: hindari jatuh ke kode READ_DIR berikutnya
    } else {
        // → masuk ke logika default yang sudah ada
        struct BlockBuffer bl[2] = {0};
         struct EXT2DriverRequest req = {
            .buf = &bl,
            .parent_inode = current_dir_inode,
            .buffer_size = BLOCK_SIZE * BLOCK_COUNT,
            .name_len = name_len,  // "cd " = 3 chars
            .name = name            // Skip "cd "
        };
    
        int8_t result;
        syscall(READ_DIR, (uint32_t) &req, (uint32_t) &result, 0);
    
        if (result == 0) {
            struct EXT2Inode *inode = (struct EXT2Inode *) (req.buf);
            struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *) inode->i_block[0];
            current_dir_inode = entry->inode;
            memcpy(path + path_size, get_entry_name(entry), entry->name_len);
        } else {
            syscall(PUTS, (uint32_t) "Directory not found\n", 20, 0xC);
        }
    }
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

// stub untuk perintah cp
static void do_cp(const char *src, const char *dst) {
    // nanti kita isi logika copy-nya
    void *src_buf = (void*)src;
    if (src_buf == NULL) {
        syscall(PUTS, (uint32_t)"[cp] src_buf NULL\n", 18, 0xF);
        return;
    }
    void *dst_buf = (void*)dst;
    if (dst_buf == NULL) {
        syscall(PUTS, (uint32_t)"[cp] dst_buf NULL\n", 18, 0xF);
        return;
    }
        // 1) siapkan buffer untuk baca (BLOCK_COUNT sudah didefinisikan)
    struct BlockBuffer buf[BLOCK_COUNT] = {0};

    // 2) siapkan request READ untuk file src
    struct EXT2DriverRequest req = {
        .buf           = buf,
        .name          = (char*)src,
        .name_len      = strlen(src),
        .parent_inode  = current_dir_inode,
        .buffer_size   = BLOCK_SIZE * BLOCK_COUNT,
        .is_directory  = false
    };

    // 3) panggil syscall READ
    int32_t rret = 0;
    syscall(READ, (uint32_t)&req, (uint32_t)&rret, 0);

    // 4) laporkan hasilnya
    if (rret != 0) {
        syscall(PUTS, (uint32_t)"[cp] READ ERR\n", 14, 0xF);
        return;
    }
    syscall(PUTS, (uint32_t)"[cp] READ OK\n", 13, 0xF);
    // READ succeeded
    syscall(PUTS, (uint32_t)"[cp] READ OK\n", 13, 0xF);

    // 5) siapkan request WRITE untuk file dst
    struct EXT2DriverRequest wreq = {
        .buf           = buf,
        .name          = (char*)dst,
        .name_len      = strlen(dst),
        .parent_inode  = current_dir_inode,
        .buffer_size   = BLOCK_SIZE * BLOCK_COUNT,
        .is_directory  = false
    };
    int32_t wret = 0;
    syscall(WRITE, (uint32_t)&wreq, (uint32_t)&wret, 0);

    // 6) laporkan hasil WRITE
    if (wret != 0) {
        syscall(PUTS, (uint32_t)"[cp] WRITE ERR\n", 14, 0xF);
        return;
    }
    syscall(PUTS, (uint32_t)"[cp] WRITE OK\n", 14, 0xF);

}

// stub untuk perintah rm
static void do_rm(const char *name) {
    uint8_t name_len = strlen(name);

    // Siapkan request: buf = NULL (driver tahu ini delete)
    struct EXT2DriverRequest req = {
        .buf           = NULL,
        .name          = (char*)name,
        .name_len      = name_len,
        .parent_inode  = current_dir_inode,
        .buffer_size   = 0,
        .is_directory  = false
    };

    int32_t retcode = 0;
    // Panggil syscall DELETE
    syscall(DELETE, (uint32_t)&req, (uint32_t)&retcode, 0);

    // Tampilkan hasilnya
    if (retcode == 0) {
        syscall(PUTS, (uint32_t)"[rm] OK\n", 8, 0xF);
    } else {
        syscall(PUTS, (uint32_t)"[rm] ERR\n", 9, 0xF);
    }
}

static void do_mv(const char *src, const char *dst) {
    // nanti kita isi logika move-nya
    void *src_buf = (void*)src;
    if (src_buf == NULL) {
        syscall(PUTS, (uint32_t)"[cp] src_buf NULL\n", 18, 0xF);
        return;
    }
    void *dst_buf = (void*)dst;
    if (dst_buf == NULL) {
        syscall(PUTS, (uint32_t)"[cp] dst_buf NULL\n", 18, 0xF);
        return;
    }
    do_cp(src, dst);
    do_rm(src);
}

static void do_find(const char *target) {
    void *target_buf = (void*)target;
    if (target_buf == NULL) {
        syscall(PUTS, (uint32_t)"[find] target_buf NULL\n", 22, 0xF);
        return;
    }
    // 1) Baca semua entry di direktori current_dir_inode
    struct BlockBuffer bls[BLOCK_COUNT] = {0};
    struct EXT2DriverRequest req = {
        .buf          = bls,
        .name         = ".",
        .name_len     = 1,
        .parent_inode = current_dir_inode,
        .buffer_size  = BLOCK_SIZE * BLOCK_COUNT
    };
    int32_t rc = 0;
    syscall(READ_DIR, (uint32_t)&req, (uint32_t)&rc, 0);
    if (rc != 0) {
        syscall(PUTS, (uint32_t)"[find] READ_DIR ERR\n", 21, 0xF);
        return;
    }

    // 2) Iterasi directory entries
    uint8_t *dir_buf = bls[0].buf;
    uint32_t buf_size = BLOCK_SIZE * BLOCK_COUNT;
    uint32_t offset   = get_dir_first_child_offset(dir_buf);
    bool found = false;
    while (offset < buf_size) {
        struct EXT2DirectoryEntry *e = get_directory_entry(dir_buf, offset);
        if (e->rec_len == 0) {
                break;
        }
        if (e->inode != 0) {
            char *name = get_entry_name(e);
            uint16_t len = e->name_len;
            // 3) Jika cocok dengan target, print
            if (len == strlen(target) &&
                strncmp(name, target, len) == 0)
            {
                syscall(PUTS, (uint32_t)name, len, 0xF);
                syscall(PUTS, (uint32_t)"\n", 1, 0xF);
                found = true;
            }
        }
        offset += e->rec_len;
    }
    if (!found) {
        syscall(PUTS, (uint32_t)"[find] not found\n", 17, 0xF);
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
        uint32_t buf_size = BLOCK_SIZE * BLOCK_COUNT;
        // mulai scan setelah "." dan ".."
        uint32_t offset = get_dir_first_child_offset(dir_ptr);

        // scan sampai akhir buffer, skip entry kosong
        while (offset < buf_size) {
            struct EXT2DirectoryEntry *entry = get_directory_entry(dir_ptr, offset);
            // guard: kalau rec_len 0, berarti data korup atau habis, keluar loop
            if (entry->rec_len == 0) {
                break;
            }
            if (entry->inode != 0) {
                syscall(PUTS, (uint32_t)get_entry_name(entry), entry->name_len, 0xF);
                syscall(PUTS, (uint32_t)"\n", 1, 0xF);
            }
            offset += entry->rec_len;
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
    } else if (strncmp(command, "cp ", 3) == 0) {
        // parse argumen: cp SRC DST
        char *space = strrchr(command + 3, ' ');
        if (!space) {
            syscall(PUTS, (uint32_t)"usage: cp SOURCE DEST\n", 21, 0xF);
        } else {
            *space = '\0';
            const char *src = command + 3;
            const char *dst = space + 1;
            do_cp(src, dst);
        }
    }  else if (strncmp(command, "rm ", 3) == 0) {
        // parse argumen: rm FILE
        const char *name = command + 3;
        if (*name == '\0') {
            syscall(PUTS, (uint32_t)"usage: rm FILE\n", 16, 0xF);
        } else {
            do_rm(name);
        }
    } else if (strncmp(command, "mv ", 3) == 0) {
        // parse argumen: mv SRC DST - hanya boleh 2 parameter
        char *args = command + 3;
        
        // Count spaces to determine number of arguments
        int space_count = 0;
        char *ptr = args;
        bool in_word = false;
        
        // Count words by counting transitions from space to non-space
        while (*ptr) {
            if (*ptr != ' ') {
                if (!in_word) {
                    space_count++;
                    in_word = true;
                }
            } else {
                in_word = false;
            }
            ptr++;
        }
        
        if (space_count != 2) {
            syscall(PUTS, (uint32_t)"Error: mv requires exactly 2 arguments\n", 39, 0xF);
            syscall(PUTS, (uint32_t)"usage: mv SOURCE DEST\n", 22, 0xF);
            return;
        }
        
        // Original parsing logic (now safe because we validated argument count)
        char *space = strrchr(command + 3, ' ');
        *space = '\0';
        const char *src = command + 3;
        const char *dst = space + 1;
        
        do_mv(src, dst);
    } else if (strncmp(command, "find ", 5) == 0) {
        const char *name = command + 5;
        if (*name == '\0') {
            syscall(PUTS, (uint32_t)"usage: find NAME\n", 18, 0xF);
        } else {
            do_find(name);
        }
    } else if (strncmp(command, "cd", 2) == 0) {
        change_directory();
    } else { 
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