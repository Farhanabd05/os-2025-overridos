// #include <cstdint>
#include <stdint.h>
#include "../header/filesystem/ext2.h"
#include "../header/stdlib/string.h"    // untuk strlen()
#include "../header/text/framebuffer.h"   // untuk puts()
#include "../header/process/process.h" // untuk ProcessControlBlock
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

static char path[1024] = "OverridOS@/:";
static int path_size = 12; // strlen("OverridOS@/:")
uint32_t current_dir_inode = 1;
static char command[MAX_COMMAND_SIZE];
static int command_size = 0;
static bool is_tab_chaining = false;
static int autocomplete_index = 0;
static int last_autocomplete_index = 0;
static int initial_command_size = 0;
static char autocomplete[1024][30];

void user_syscall(uint32_t eax, uint32_t ebx, uint32_t ecx, uint32_t edx) {
    __asm__ volatile("mov %0, %%ebx" : /* <Empty> */ : "r"(ebx));
    __asm__ volatile("mov %0, %%ecx" : /* <Empty> */ : "r"(ecx));
    __asm__ volatile("mov %0, %%edx" : /* <Empty> */ : "r"(edx));
    __asm__ volatile("mov %0, %%eax" : /* <Empty> */ : "r"(eax));
    // Note : gcc usually use %eax as intermediate register,
    //        so it need to be the last one to mov
    __asm__ volatile("int $0x30");
}

void puts_2(char* val, uint32_t color)
{
    user_syscall(6, (uint32_t) val, strlen(val), color);
}

void puts_2_integer(int number){
    char buffer[20];
    int i = 0;
    do {
        buffer[i++] = '0' + (number % 10);
        number /= 10;
    } while (number != 0);

    buffer[i] = '\0';

    int len = i;
    for (int j = 0; j < len / 2; j++) {
        char temp = buffer[j];
        buffer[j] = buffer[len - j - 1];
        buffer[len - j - 1] = temp;
    }
    puts_2(buffer,0xF);
}

// Cek apakah `name` adalah direktori (READ_DIR sukses)
static bool is_directory(const char *name) {
    struct BlockBuffer bls[BLOCK_COUNT] = {0};
    struct EXT2DriverRequest req = {
        .buf          = bls,
        .name         = (char*)name,
        .name_len     = strlen(name),
        .parent_inode = current_dir_inode,
        .buffer_size  = BLOCK_SIZE * BLOCK_COUNT
    };
    int32_t retcode = 0;
    user_syscall(READ_DIR, (uint32_t)&req, (uint32_t)&retcode, 0);
    return (retcode == 0);
}

// Cek apakah `name` adalah file biasa (READ sukses)
static bool is_file(const char *name) {
    struct BlockBuffer buf = {0};
    struct EXT2DriverRequest req = {
        .buf          = &buf,
        .name         = (char*)name,
        .name_len     = strlen(name),
        .parent_inode = current_dir_inode,
        .buffer_size  = sizeof(buf)
    };
    int32_t retcode = 0;
    user_syscall(READ, (uint32_t)&req, (uint32_t)&retcode, 0);
    return (retcode == 0);
}


bool check_command(char *cmd) {
    int len = strlen(cmd);
    return (memcmp(command, cmd, len) == 0 && (command_size == len || memcmp(command + len, " ", 1) == 0));
}

int calculate_args(char *args) {
    // Count spaces to determine number of arguments
    int word_count = 0;
    char *ptr = args;
    bool in_word = false;
    
    // Count words by counting transitions from space to non-space
    while (*ptr) {
        if (*ptr != ' ') {
            if (!in_word) {
                word_count++;
                in_word = true;
            }
        } else {
            in_word = false;
        }
        ptr++;
    }

    return word_count;
}

int writing_args(char *args) {
    // Count spaces to determine number of arguments
    int word_count = 0;
    char *ptr = args;
    bool in_word = false;
    
    // Count words by counting transitions from space to non-space
    while (*ptr) {
        if (*ptr != ' ') {
            if (!in_word) {
                word_count++;
                in_word = true;
            }
        } else {
            in_word = false;
        }
        ptr++;
    }

    if (*(ptr - 1) == ' ' || word_count == 0) {
        word_count++;
    }

    return word_count;
}

char *last_args(char *args) {
    char *last = args;
    char *ptr = args;
    while (*ptr) {
        if (*ptr == ' ') {
            last = ptr + 1;
        }
        ptr++;
    }
    return last;
}

int autocomplete_type_expected() {
    if (check_command("cat") && writing_args(command) == 2) {
        return 1;
    } else if (check_command("cp") && writing_args(command) == 2) {
        return 3;
    } else if (check_command("rm") && writing_args(command) == 2) {
        return 1;
    } else if (check_command("mv") && writing_args(command) == 2) {
        return 3;
    } else if (check_command("cd") && writing_args(command) == 2) {
        return 2;
    } else if (check_command("stat") && writing_args(command) == 2) {
        return 3;
    } else if (check_command("exec") && writing_args(command) == 2) {
        return 1;
    } else if (check_command("cpdir") && writing_args(command) == 2) {
        return 2;
    } else if (check_command("rmdir") && writing_args(command) == 2) {
        return 2;
    }
    return 0;
}

void get_autocomplete(char *cmd) {
    autocomplete_index = 0;
    last_autocomplete_index = 0;

    if (writing_args(cmd) == 1) {
        initial_command_size = strlen(cmd);

        const char *pos_commands[] = {"clear", "ls", "cat", "mkdir", "cp", "rm", "mv", "find", "cd", "stat", "exec", "kill", "ps", "cpdir", "rmdir", "help"};
        int num_commands = 16;

        for (int i = 0; i < num_commands; i++) {
            // Check if the current command starts with the input 'cmd'
            if (strncmp(pos_commands[i], cmd, strlen(cmd)) == 0) {
                strcpy(autocomplete[last_autocomplete_index++], pos_commands[i]);
            }
        }
    } else {
        initial_command_size = strlen(last_args(cmd));

        struct BlockBuffer bls[BLOCK_COUNT] = {0};
        struct EXT2DriverRequest req = {
            .buf          = bls,
            .name         = ".",
            .name_len     = 1,
            .parent_inode = current_dir_inode,        // root
            .buffer_size  = BLOCK_SIZE * BLOCK_COUNT
        };
        int32_t retcode = 0;
        // 2) panggil user_syscall untuk baca direktori
        user_syscall(READ_DIR, (uint32_t)&req, (uint32_t)&retcode, 0);
        if (retcode != 0) {
            // kalau gagal, hentikan dan laporkan
            user_syscall(PUTS, (uint32_t)"[ls] READ_DIR ERR\n", 18, red);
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
                if (is_directory(get_entry_name(entry))) {
                    int type = autocomplete_type_expected();
                    if (type == 2 || type == 3) {
                        char *last = last_args(cmd);
                        if (strncmp(get_entry_name(entry), last, strlen(last)) == 0)
                            strcpy(autocomplete[last_autocomplete_index++], get_entry_name(entry));
                    }
                } else {
                    int type = autocomplete_type_expected();
                    if (type == 1 || type == 3) {
                        char *last = last_args(cmd);
                        if (strncmp(get_entry_name(entry), last, strlen(last)) == 0)
                            strcpy(autocomplete[last_autocomplete_index++], get_entry_name(entry));
                    }
                }
            }
            offset += entry->rec_len;
        }
    }

    if (last_autocomplete_index == 0) {
        return;
    }

    int i = initial_command_size;

    while (i < strlen(autocomplete[autocomplete_index])) {
        user_syscall(PUTS, (uint32_t)&autocomplete[autocomplete_index][i], 1, 0xF);
        command[command_size++] = autocomplete[autocomplete_index][i];
        command[command_size] = '\0';
        i++;
    }
}

void next_autocomplete() {
    if (last_autocomplete_index == 0) {
        return;
    }

    int prev_autocomplete_index = autocomplete_index;
    autocomplete_index = (autocomplete_index + 1) % last_autocomplete_index;
    int d = strlen(autocomplete[prev_autocomplete_index]) - initial_command_size;
    while (d > 0) {
        user_syscall(PUTS, (uint32_t) "\b", 1, 0xF);
        command[--command_size] = '\0';
        d--;
    }
    int i = initial_command_size;
    while (i < strlen(autocomplete[autocomplete_index])) {
        user_syscall(PUTS, (uint32_t)&autocomplete[autocomplete_index][i], 1, 0xF);
        command[command_size++] = autocomplete[autocomplete_index][i];
        command[command_size] = '\0';
        i++;
    }
}

void ps(){
    struct ProcessControlBlock list_pcb[PROCESS_COUNT_MAX];
    int countActive = 0;
    user_syscall(15, (uint32_t)&list_pcb, (uint32_t)&countActive, 0);
    puts_2("PID   Name    State\n",0xF);
    puts_2("===================\n",0xF);
    for(int i=0;i<countActive;i++){
        puts_2_integer(list_pcb[i].metadata.pid);
        puts_2("     ",0xF);
        puts_2(list_pcb[i].metadata.name, 0XF);
        if(list_pcb[i].metadata.state==READY){
            puts_2("   READY",0xF);
        }else if(list_pcb[i].metadata.state==RUNNING){
            puts_2("   RUNNING",0xF);
        }else{
            puts_2("   BLOCKED",0xF);
        }
        puts_2("\n",0xF);
    }
}

void exec(char* filename){
    
    // 1) Cari file executable di direktori current menggunakan EXT2
    struct BlockBuffer bls[BLOCK_COUNT] = {0};
    struct EXT2DriverRequest req = {
        .buf          = bls,
        .name         = ".",
        .name_len     = 1,
        .parent_inode = current_dir_inode,
        .buffer_size  = BLOCK_SIZE * BLOCK_COUNT
    };
    
    int32_t retcode = 0;
    user_syscall(READ_DIR, (uint32_t)&req, (uint32_t)&retcode, 0);

    if (retcode != 0) {
        return;
    }
    
    // 2) Scan directory entries untuk mencari file
    uint8_t *dir_buf = bls[0].buf;
    uint32_t offset = get_dir_first_child_offset(dir_buf);
    bool found = false;
    // struct EXT2DirectoryEntry *found_entry = NULL;
    while (offset < BLOCK_SIZE * BLOCK_COUNT) {
        struct EXT2DirectoryEntry *entry = get_directory_entry(dir_buf, offset);
        if (entry->rec_len == 0) break;
        
        if (entry->inode != 0 && entry->file_type == EXT2_FT_REG_FILE) {
            char *entry_name = get_entry_name(entry);
            // Note: entry_name might not be null-terminated, so we print with length
            // for (int i = 0; i < entry->name_len; i++) {
            //     char c[2] = {entry_name[i], '\0'};
            // }
            
            if (entry->name_len == strlen(filename) && 
                strncmp(entry_name, filename, entry->name_len) == 0) {
                found = true;
                // found_entry = entry; // Simpan entry yang ditemukan

                break;
            }
        }
        offset += entry->rec_len;
    }
    
    if (!found) {
        return;
    }
    
    // 3) Baca file untuk mendapatkan ukuran sebenarnya
    struct BlockBuffer file_buf[BLOCK_COUNT] = {0};
    struct EXT2DriverRequest file_req = {
        .buf          = file_buf,
        .name         = filename,
        .name_len     = strlen(filename),
        .parent_inode = current_dir_inode,
        .buffer_size  = BLOCK_SIZE * BLOCK_COUNT,
        .is_directory = false
    };
    
    int32_t read_ret = 0;
    user_syscall(READ, (uint32_t)&file_req, (uint32_t)&read_ret, 0);
    
    if (read_ret != 0) {
        return;
    }
    
    
    // Debug: Print first few bytes of the file to verify it's an ELF
    // for (int i = 0; i < 16 && i < BLOCK_SIZE; i++) {
    //     char hex[4];
    //     uint8_t byte = file_buf[0].buf[i];
    //     hex[0] = "0123456789ABCDEF"[byte >> 4];
    //     hex[1] = "0123456789ABCDEF"[byte & 0xF];
    //     hex[2] = ' ';
    //     hex[3] = '\0';
    //     puts_2(hex, 0x0A);
    // }
    // puts_2("\n", 0x0A);

    
    // 4) Siapkan request untuk syscall exec (syscall 13)
    // puts_2("DEBUG: Preparing exec syscall\n", 0x0A);
     struct EXT2DriverRequest exec_req = {
        .buf          = file_buf,
        .name         = filename,
        .name_len     = strlen(filename),
        .parent_inode = current_dir_inode,
        .buffer_size  = BLOCK_SIZE * BLOCK_COUNT,
        .is_directory = false
    };
    
    // puts_2("DEBUG: Calling exec syscall (13)\n", 0x0E);
    uint32_t exec_retcode = -1;
    user_syscall(13, (uint32_t)&exec_req, (uint32_t)&exec_retcode, 0);
    
    // // puts_2("DEBUG: Exec syscall returned code ", 0x0E);
    // puts_2_integer(exec_retcode);
    // puts_2("\n", 0x0E);
    
    // 5) Handle return codes
    if (exec_retcode == 1) {
        puts_2("Error: Number of active process is maximum\n", 0x07);
    } else if (exec_retcode == 2) {
        puts_2("Error: virtual address entrypoint is not valid\n", 0x07);
    } else if (exec_retcode == 3) {
        puts_2("Error: Memory available is not enough\n", 0x07);
    } else if (exec_retcode == 0) {
        puts_2("Process has been created and active\n", 0x07);
    } else {
        puts_2("Error: Unknown error occurred (code ", 0x07);
        puts_2_integer(exec_retcode);
        puts_2(")\n", 0x07);
    }
}

// ...existing code...
void get_command() {
    command_size = 0;
    command[0] = '\0';
    while(true) {
        char c;
        user_syscall(GET, (uint32_t) &c, 0, 0);
        if (c) {
            if (c == '\n' || command_size + 1 >= MAX_COMMAND_SIZE){
                user_syscall(PUTS, (uint32_t) "\n", 1, 0xF);
                is_tab_chaining = false;
                break;
            }
            if (c == '\t') {
                if (!is_tab_chaining) {
                    is_tab_chaining = true;
                    get_autocomplete(command);
                } else {
                    next_autocomplete();
                }
                continue;
            } else {
                is_tab_chaining = false;
            }
            if (c == '\b') {
                if (command_size == 0) continue;
                user_syscall(PUTS, (uint32_t) "\b", 1, 0xF);
                command[--command_size] = '\0';
                continue;
            }
            user_syscall(PUTS, (uint32_t) &c, 1, 0xF);
            command[command_size++] = c;
            command[command_size] = '\0';
        }
    }
    command[command_size] = '\0';
}

void change_directory() {
    size_t name_len = command_size - 3;
    char *name = command + 3;

    // Hilangkan spasi di depan argumen jika ada
    while (name_len > 0 && (*name == ' ')) {
        name++;
        name_len--;
    }

    struct BlockBuffer bl[BLOCK_COUNT] = {0};
    struct EXT2DriverRequest req = {
        .buf = bl,
        .parent_inode = current_dir_inode,
        .buffer_size = BLOCK_SIZE * BLOCK_COUNT,
        .name_len = name_len,
        .name = name
    };
    int8_t result;

    if(name_len == 1 && name[0] == '.') {
        return;
    }

    // Jika cd ..
    if (name_len == 2 && name[0] == '.' && name[1] == '.') {
        struct EXT2DriverRequest dir_req = {
            .buf = bl,
            .parent_inode = current_dir_inode,
            .buffer_size = BLOCK_SIZE * BLOCK_COUNT,
            .name_len = 1,
            .name = "."
        };
        int32_t dir_result;
        user_syscall(READ_DIR, (uint32_t)&dir_req, (uint32_t)&dir_result, 0);
        if (dir_result != 0) {
            user_syscall(PUTS, (uint32_t)"[cd] Failed to read directory\n", 30, 0xC);
            return;
        }
        uint8_t *dir_buf = bl[0].buf;
        struct EXT2DirectoryEntry *parent_entry = NULL;
        uint32_t offset = 0;
        while (offset < BLOCK_SIZE * BLOCK_COUNT) {
            struct EXT2DirectoryEntry *entry = get_directory_entry(dir_buf, offset);
            if (entry->rec_len == 0) break;
            if (entry->name_len == 2 && entry->inode != 0) {
                char *ename = get_entry_name(entry);
                if (ename[0] == '.' && ename[1] == '.') {
                    parent_entry = entry;
                    break;
                }
            }
            offset += entry->rec_len;
        }
        if (!parent_entry || parent_entry->inode == 0 || parent_entry->inode == current_dir_inode) {
            user_syscall(PUTS, (uint32_t)"Already at root\n", 16, 0xC);
            return;
        }
        
        current_dir_inode = parent_entry->inode;
        
        // Reset ke root jika kembali ke root inode
        if (current_dir_inode == 1) {
            path_size = 12; // "OverridOS@/:"
            path[11] = ':';
            path[12] = '\0';
        } else {
            // Jika tidak di root, hapus segmen direktori terakhir
            if (path_size > 12) { // minimal "OverridOS@/:"
                // Hapus trailing ':'
                if (path[path_size - 1] == ':') path_size--;
                // Hapus trailing '/' jika ada
                if (path[path_size - 1] == '/') path_size--;
                // Mundur sampai menemukan '/' (nama direktori sebelumnya)
                while (path_size > 11 && path[path_size - 1] != '/') {
                    path_size--;
                }
                // Tambahkan ':' di akhir
                path[path_size++] = ':';
                path[path_size] = '\0';
            }
        }
        
        return;
    }

    // Untuk cd ke direktori lain
    user_syscall(READ_DIR, (uint32_t)&req, (uint32_t)&result, 0);
    uint8_t *dir_buf = bl[0].buf;
    struct EXT2DirectoryEntry *entry = get_directory_entry(dir_buf, 0);

    if (!entry || entry->inode == 0 || result != 0) {
        user_syscall(PUTS, (uint32_t)"Directory not found\n", 20, 0xC);
        return;
    }

    current_dir_inode = entry->inode;

    // Update path dengan nama dari input (bukan dari entry)
    // Hapus trailing ':'
    if (path[path_size - 1] == ':') path_size--;
    // Tambahkan '/' jika belum ada
    if (path[path_size - 1] != '/') path[path_size++] = '/';
    // Gunakan nama dari input, bukan dari entry
    memcpy(path + path_size, name, name_len);
    path_size += name_len;
    // Tambahkan ':' di akhir
    path[path_size++] = ':';
    path[path_size] = '\0';
}

static void do_mkdir(const char *dirname) {
    // Hitung panjang nama
    uint8_t name_len = strlen(dirname);

    // valdasi nama
    if (name_len == 0 || name_len > 254) {
        user_syscall(PUTS, (uint32_t)"[mkdir] Nama direktori tidak valid\n", 36, 0xC);
        return;
    }

    // cek apakah ada simbol terlarang di namanya
    for(int i = 0; i < name_len; i++) {
        if (dirname[i] == '/' || dirname[i] == '\0' || dirname[i] == '.' || dirname[i] == ' ' || dirname[i] == '\n' || dirname[i] == '\r') {
            user_syscall(PUTS, (uint32_t)"[mkdir] Nama direktori mengandung simbol terlarang\n", 52, 0xC);
            return;
        }
    }

    // Siapkan request: buffer_size = 0 → driver tahu ini direktori
    struct EXT2DriverRequest req = {
        .buf           = NULL,
        .name          = (char*)dirname,
        .name_len      = name_len,
        .parent_inode  = current_dir_inode,
        .buffer_size   = 0,
        .is_directory  = true
    };

    // Panggil user_syscall WRITE untuk buat direktori
    int32_t retcode = 0;
    user_syscall(WRITE, (uint32_t)&req, (uint32_t)&retcode, 0);

    // Tampilkan hasilnya
    if (retcode == 0) {
        // user_syscall(PUTS, (uint32_t)"[mkdir] OK\n", 10, 0xF);
    } else if (retcode == 1) {
        user_syscall(PUTS, (uint32_t)"[mkdir] Entry dengan nama sudah ada\n", 36, 0xC);
    } else if (retcode == 2) {
        user_syscall(PUTS, (uint32_t)"[mkdir] Parent folder tidak dapat dibaca / invalid\n", 50, 0xC);
    } else {
        user_syscall(PUTS, (uint32_t)"[mkdir] Error selain kategori diatas\n", 38, 0xC);
    }
}

// stub untuk perintah cp
static void do_cp(const char *src, const char *dst, uint32_t src_parent_inode, uint32_t dst_parent_inode) {
    // nanti kita isi logika copy-nya
    void *src_buf = (void*)src;
    if (src_buf == NULL) {
        user_syscall(PUTS, (uint32_t)"[cp] src_buf NULL\n", 19, red);
        return;
    }
    void *dst_buf = (void*)dst;
    if (dst_buf == NULL) {
        user_syscall(PUTS, (uint32_t)"[cp] dst_buf NULL\n", 19, red);
        return;
    }
        // 1) siapkan buffer untuk baca (BLOCK_COUNT sudah didefinisikan)
    struct BlockBuffer buf[BLOCK_COUNT] = {0};

    // 2) siapkan request READ untuk file src
    struct EXT2DriverRequest req = {
        .buf           = buf,
        .name          = (char*)src,
        .name_len      = strlen(src),
        .parent_inode  = src_parent_inode,
        .buffer_size   = BLOCK_SIZE * BLOCK_COUNT,
        .is_directory  = false
    };

    // 3) panggil user_syscall READ
    int32_t rret = 0;
    user_syscall(READ, (uint32_t)&req, (uint32_t)&rret, 0);

    // 4) laporkan hasilnya
    if (rret != 0) {
        user_syscall(PUTS, (uint32_t)"[cp] READ ERR\n", 14, red);
        return;
    }

    // 5) siapkan request WRITE untuk file dst
    struct EXT2DriverRequest wreq = {
        .buf           = buf,
        .name          = (char*)dst,
        .name_len      = strlen(dst),
        .parent_inode  = dst_parent_inode,
        .buffer_size   = BLOCK_SIZE * BLOCK_COUNT,
        .is_directory  = false
    };
    int32_t wret = 0;
    user_syscall(WRITE, (uint32_t)&wreq, (uint32_t)&wret, 0);

    // 6) laporkan hasil WRITE
    if (wret == 0) {
        user_syscall(PUTS, (uint32_t)"[cp] OK\n", 8, 0xF);
    } else if (wret == 1) {
        user_syscall(PUTS, (uint32_t)"[ok] Entry dengan nama sudah ada\n", 36, 0xC);
    } else if (wret == 2) {
        user_syscall(PUTS, (uint32_t)"[ok] Parent folder tidak dapat dibaca / invalid\n", 50, 0xC);
    } else {
        user_syscall(PUTS, (uint32_t)"[ok] Error selain kategori diatas\n", 38, 0xC);
    }

}

void kill(char* pidStr){
    
    int pid = string_to_int(pidStr);
    struct ProcessControlBlock list_pcb[PROCESS_COUNT_MAX];
    int countActive = 0;
    user_syscall(15,(uint32_t)&list_pcb,(uint32_t)&countActive,0);
    
    for(int i=0;i<PROCESS_COUNT_MAX;i++){
        if(list_pcb[i].metadata.pid==(uint32_t)pid){
            if(list_pcb[i].metadata.active){
                user_syscall(14,pid,0,0);
                puts_2("Process Destroy Successful\n\n",0x07);
                return;
            }
        }
    }
    puts_2("Error: ",0x04);
    puts_2("No such Process with Match PID\n\n",0x07);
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
    // Panggil user_syscall DELETE
    user_syscall(DELETE, (uint32_t)&req, (uint32_t)&retcode, 0);

    // Tampilkan hasilnya
    if (retcode != 0) {
        user_syscall(PUTS, (uint32_t)"[rm] ERR\n", 9, red);
    }
}

static void find_in_dir(uint32_t dir_inode,
                        const char *path_prefix,
                        const char *target);

// Entry point: call this instead of old do_find()
static void do_find(const char *target) {
    if (!target || !*target) {
        user_syscall(PUTS, (uint32_t)"[find] missing target\n", 22, red);
        return;
    }
    // Start from root inode (1) with path prefix "/"
    find_in_dir(1, "OverridOS@/", target);
}

// Recursive helper: scans dir_inode, prints matches, descends into subdirectories
static void find_in_dir(uint32_t dir_inode,
                        const char *path_prefix,
                        const char *target)
{
    struct BlockBuffer bls[BLOCK_COUNT] = {0};
    struct EXT2DriverRequest req = {
        .buf           = bls,
        .name          = ".",
        .name_len      = 1,
        .parent_inode  = dir_inode,
        .buffer_size   = BLOCK_SIZE * BLOCK_COUNT
    };
    int32_t rc = 0;
    user_syscall(READ_DIR, (uint32_t)&req, (uint32_t)&rc, 0);
    if (rc != 0) return;  // cannot read this directory

    uint8_t *buf = bls[0].buf;
    uint32_t buf_size = BLOCK_SIZE * BLOCK_COUNT;
    uint32_t offset = get_dir_first_child_offset(buf);

    while (offset < buf_size) {
        struct EXT2DirectoryEntry *e = get_directory_entry(buf, offset);
        if (e->rec_len == 0) break;

        if (e->inode) {
            // Copy entry name into null-terminated buffer
            char name[256];
            memcpy(name, get_entry_name(e), e->name_len);
            name[e->name_len] = '\0';

            // Skip "." and ".."
            if (strcmp(name, ".") != 0 && strcmp(name, "..") != 0) {
                // Build full path: path_prefix + name
                char fullpath[512];
                strcpy(fullpath, path_prefix);
                strcat(fullpath, name);
                uint32_t len = strlen(fullpath);

                // Print if matches target
                if (strcmp(name, target) == 0) {
                    user_syscall(PUTS, (uint32_t)fullpath, len, 0xf);
                    user_syscall(PUTS, (uint32_t)"\n", 1, 0xf);
                }

                // If directory, recurse into it
                if (e->file_type == EXT2_FT_DIR) {
                    char next_prefix[512];
                    strcpy(next_prefix, path_prefix);
                    strcat(next_prefix, name);
                    strcat(next_prefix, "/");
                    find_in_dir(e->inode, next_prefix, target);
                }
            }
        }
        offset += e->rec_len;
    }
}


// stub untuk perintah rmdir
static void do_rmdir(const char *dirname) {
    uint8_t name_len = strlen(dirname);
    struct EXT2DriverRequest req = {
        .buf           = NULL,
        .name          = (char*)dirname,
        .name_len      = name_len,
        .parent_inode  = current_dir_inode,
        .buffer_size   = 0,
        .is_directory  = true
    };
    int32_t retcode = 0;
    user_syscall(DELETE, (uint32_t)&req, (uint32_t)&retcode, 0);

    if (retcode == 0) {
        // user_syscall(PUTS, (uint32_t)"[rmdir] OK\n", 11, 0xF);
    } else if (retcode == 1) {
        user_syscall(PUTS, (uint32_t)"[rmdir] Directory not found\n", 28, 0xC);
    } else if (retcode == 2) {
        user_syscall(PUTS, (uint32_t)"[rmdir] Directory not empty\n", 28, 0xC);
    } else if (retcode == -1) {
        user_syscall(PUTS, (uint32_t)"[rmdir] Invalid parent directory\n", 33, 0xC);
    } else {
        user_syscall(PUTS, (uint32_t)"[rmdir] Unknown error\n", 22, 0xC);
    }
}

void do_cpdir(const char *src_name,
              const char *dst_name,
              uint32_t src_parent_inode,
              uint32_t dst_parent_inode)
{
    int32_t ret;
    // 1) Cari src_name di src_parent_inode
    struct BlockBuffer src_bufs[BLOCK_COUNT] = {0};
    struct EXT2DriverRequest src_req = {
        .buf          = src_bufs,
        .name         = (char*)src_name,
        .name_len     = strlen(src_name),
        .parent_inode = src_parent_inode,
        .buffer_size  = BLOCK_SIZE * BLOCK_COUNT
    };
    user_syscall(READ_DIR, (uint32_t)&src_req, (uint32_t)&ret, 0);
    if (ret != 0) {
        user_syscall(PUTS,
            (uint32_t)"[cpdir] error: src not found or not dir\n",
            40, red);
        return;
    }
    struct EXT2DirectoryEntry *src_ent = get_directory_entry(src_bufs, 0);
    // pastikan benar-benar direktori
    if (src_ent->file_type != EXT2_FT_DIR) {
        user_syscall(PUTS,
            (uint32_t)"[cpdir] error: src is not a directory\n",
            35, red);
        return;
    }
    uint32_t src_inode = src_ent->inode;

    // 2) Buat dst_name di dst_parent_inode (jika belum ada)
    {
        struct BlockBuffer dst_bufs[BLOCK_COUNT] = {0};
        struct EXT2DriverRequest dst_req = {
            .buf          = dst_bufs,
            .name         = (char*)dst_name,
            .name_len     = strlen(dst_name),
            .parent_inode = dst_parent_inode,
            .buffer_size  = BLOCK_SIZE * BLOCK_COUNT
        };
        user_syscall(READ_DIR, (uint32_t)&dst_req, (uint32_t)&ret, 0);
        if (ret != 0) {
            // create
            uint32_t old_cwd = current_dir_inode;
            current_dir_inode = dst_parent_inode;
            do_mkdir(dst_name);
            current_dir_inode = old_cwd;
            // baca ulang buat dapat inode
            user_syscall(READ_DIR, (uint32_t)&dst_req, (uint32_t)&ret, 0);
            if (ret != 0) {
                user_syscall(PUTS,
                    (uint32_t)"[cpdir] error: failed creating dst\n",
                    35, red);
                return;
            }
        }
        struct EXT2DirectoryEntry *dst_ent = get_directory_entry(dst_bufs, 0);
        // jika ternyata bukan dir (harusnya tidak terjadi)
        if (dst_ent->file_type != EXT2_FT_DIR) {
            user_syscall(PUTS,
                (uint32_t)"[cpdir] error: dst exists but not dir\n",
                36, red);
            return;
        }
    }
    // ambil inode dst
    struct BlockBuffer dst_bufs2[BLOCK_COUNT] ={0};
    struct EXT2DriverRequest dst_req2 = {
        .buf          = dst_bufs2,
        .name         = (char*)dst_name,
        .name_len     = strlen(dst_name),
        .parent_inode = dst_parent_inode,
        .buffer_size  = BLOCK_SIZE * BLOCK_COUNT
    };
    user_syscall(READ_DIR, (uint32_t)&dst_req2, (uint32_t)&ret, 0);
    struct EXT2DirectoryEntry *dst_ent2 = get_directory_entry(dst_bufs2, 0);
    uint32_t dst_inode = dst_ent2->inode;

    // 3) Baca isi src_dir (pakai nama "." di parent=src_inode)
    struct BlockBuffer ch_bufs[BLOCK_COUNT] = {0};
    struct EXT2DriverRequest ch_req = {
        .buf          = ch_bufs,
        .name         = (char*)".",
        .name_len     = 1,
        .parent_inode = src_inode,
        .buffer_size  = BLOCK_SIZE * BLOCK_COUNT
    };
    user_syscall(READ_DIR, (uint32_t)&ch_req, (uint32_t)&ret, 0);
    if (ret != 0) {
        user_syscall(PUTS,
            (uint32_t)"[cpdir] error reading children\n",
            30, red);
        return;
    }

    // 4) Iterasi dan dispatch
    uint32_t offset = 0;
    struct EXT2DirectoryEntry *e;
    while ((e = get_directory_entry(ch_bufs, offset)) != NULL) {
        if (e->rec_len == 0) {
            break; // end of entries
        }
        if (e->inode != 0) {
            char *name = get_entry_name(e);
            // skip "." and ".."
            if (! (e->name_len == 1  && name[0] == '.')
             && ! (e->name_len == 2  && name[0] == '.' && name[1] == '.'))
            {
                if (e->file_type == EXT2_FT_DIR) {
                    // rekursi
                    do_cpdir(name, name, src_inode, dst_inode);
                } else {
                    // copy file
                    do_cp(name, name, src_inode, dst_inode);
                }
            }
        }
        offset += e->rec_len;
    }
}

static void do_mv(const char *src, const char *dst) {
    // nanti kita isi logika move-nya
    void *src_buf = (void*)src;
    if (src_buf == NULL) {
        user_syscall(PUTS, (uint32_t)"[cp] src_buf NULL\n", 18, red);
        return;
    }
    void *dst_buf = (void*)dst;
    if (dst_buf == NULL) {
        user_syscall(PUTS, (uint32_t)"[cp] dst_buf NULL\n", 18, red);
        return;
    }

    // dir to dir (move) or dir rename
    if (is_directory(src)) {
        // 1) mv src ..  → pindahkan src ke parent dari current_dir_inode
        if (strcmp(dst, "..") == 0) {
            // baca daftar entry di current directory
            struct BlockBuffer buf[BLOCK_COUNT] = {0};
            struct EXT2DriverRequest req = {
                .buf          = buf,
                .name         = (char*)".",
                .name_len     = 1,
                .parent_inode = current_dir_inode,
                .buffer_size  = BLOCK_SIZE * BLOCK_COUNT
            };
            int32_t ret = 0;
            user_syscall(READ_DIR,
                         (uint32_t)&req,
                         (uint32_t)&ret,
                         0);
            if (ret != 0) {
                user_syscall(PUTS, (uint32_t)"[mv] READ_DIR error\n", 21, red);
                return;
            }
            // cari entry ".."
            uint32_t parent_inode = 0, offset = 0;
            struct EXT2DirectoryEntry *e;
            while ((e = get_directory_entry(buf, offset)) != NULL) {
                char *ename = get_entry_name(e);
                if (e->name_len == 2 &&
                    ename[0] == '.' && ename[1] == '.') {
                    parent_inode = e->inode;
                    break;
                }
                offset += e->rec_len;
            }
            if (parent_inode == 0) {
                user_syscall(PUTS, (uint32_t)"[mv] parent not found\n", 23, red);
                return;
            }
            // copy‐recursive lalu hapus src
            do_cpdir(src, src,
                     current_dir_inode,
                     parent_inode);
            do_rmdir(src);
            return;
        }
        else if (is_directory(dst)) {
            // Jika keduanya direktori, kita bisa langsung rename
            // rename src ke dst
                        // Jika src adalah file dan dst adalah direktori, kita copy ke dst/src
            // tambahkan file ke dir yang dipilih
            // cari nomor inode dari dst
            // baca daftar entry di current directory
            struct BlockBuffer buf[BLOCK_COUNT] = {0};
            struct EXT2DriverRequest req = {
                .buf          = buf,
                .name         = (char*)".",
                .name_len     = 1,
                .parent_inode = current_dir_inode,
                .buffer_size  = BLOCK_SIZE * BLOCK_COUNT
            };
            int32_t ret = 0;
            user_syscall(READ_DIR,
                         (uint32_t)&req,
                         (uint32_t)&ret,
                         0);
            if (ret != 0) {
                user_syscall(PUTS, (uint32_t)"[mv] READ_DIR error\n", 21, red);
                return;
            }
            // cari entry ".."
            uint32_t parent_inode = 0, offset = 0;
            struct EXT2DirectoryEntry *e;
            while ((e = get_directory_entry(buf, offset)) != NULL) {
                char *ename = get_entry_name(e);
                if (e->name_len == strlen(dst) &&
                    strncmp(dst, ename, strlen(dst)) == 0){
                    parent_inode = e->inode;
                    break;
                }
                offset += e->rec_len;
            }
            if (parent_inode == 0) {
                user_syscall(PUTS, (uint32_t)"[mv] parent not found\n", 23, red);
                return;
            }
            // copy‐recursive lalu hapus src
            do_cpdir(src, src,
                     current_dir_inode,
                     parent_inode);
            do_rmdir(src);
            return;
        }
        else {
            do_cpdir(src, dst, current_dir_inode, current_dir_inode);
            do_rmdir(src);
            return;
        }
        return;
    }

    // file to file (rename) or file to dir (move)
    if (is_file(src)) {
        // jika dst adalah parent dari parent si src
        if (strlen(dst) == 2 && dst[0] == '.' && dst[1] == '.') {
            // baca daftar entry di current directory
            struct BlockBuffer buf[BLOCK_COUNT] = {0};
            struct EXT2DriverRequest req = {
                .buf          = buf,
                .name         = (char*)".",
                .name_len     = 1,
                .parent_inode = current_dir_inode,
                .buffer_size  = BLOCK_SIZE * BLOCK_COUNT
            };
            int32_t ret = 0;
            user_syscall(READ_DIR,
                         (uint32_t)&req,
                         (uint32_t)&ret,
                         0);
            if (ret != 0) {
                user_syscall(PUTS, (uint32_t)"[mv] READ_DIR error\n", 21, red);
                return;
            }
            // cari entry ".."
            uint32_t parent_inode = 0, offset = 0;
            struct EXT2DirectoryEntry *e;
            while ((e = get_directory_entry(buf, offset)) != NULL) {
                char *ename = get_entry_name(e);
                if (e->name_len == 2 &&
                    ename[0] == '.' && ename[1] == '.') {
                    parent_inode = e->inode;
                    break;
                }
                offset += e->rec_len;
            }
            if (parent_inode == 0) {
                user_syscall(PUTS, (uint32_t)"[mv] parent not found\n", 23, red);
                return;
            }
            do_cp(src, src, current_dir_inode, parent_inode);
            do_rm(src); // hapus file src setelah copy
            return;
        }
        else if (is_directory(dst)) {
            // Jika src adalah file dan dst adalah direktori, kita copy ke dst/src
            // tambahkan file ke dir yang dipilih
            // cari nomor inode dari dst
            struct BlockBuffer bls[BLOCK_COUNT] = {0};
            struct EXT2DriverRequest req = {
                .buf          = bls,
                .name         = (char*)dst,
                .name_len     = strlen(dst),
                .parent_inode = current_dir_inode,
                .buffer_size  = BLOCK_SIZE * BLOCK_COUNT
            };
            int32_t dir_ret = 0;
            user_syscall(READ_DIR, (uint32_t)&req, (uint32_t)&dir_ret, 0);
            if (dir_ret != 0) {
                user_syscall(PUTS, (uint32_t)"[mv] READ_DIR error\n", 21, red);
                return;
            }
            // ambil inode dari direktori dst
            struct EXT2DirectoryEntry *entry = get_directory_entry(bls, 0);
            if (!entry || entry->inode == 0) {
                user_syscall(PUTS, (uint32_t)"[mv] dst directory not found\n", 29, red);
                return;
            }
            uint32_t dst_inode = entry->inode;
            
            // 1) siapkan buffer untuk baca (BLOCK_COUNT sudah didefinisikan)
            struct BlockBuffer buf[BLOCK_COUNT] = {0};

            // 2) siapkan request READ untuk file src
            struct EXT2DriverRequest read_req = {
                .buf           = buf,
                .name          = (char*)src,
                .name_len      = strlen(src),
                .parent_inode  = current_dir_inode,
                .buffer_size   = BLOCK_SIZE * BLOCK_COUNT,
                .is_directory  = false
            };

            // 3) panggil user_syscall READ
            int32_t rret = 0;
            user_syscall(READ, (uint32_t)&read_req, (uint32_t)&rret, 0);

            // 4) laporkan hasilnya
            if (rret != 0) {
                user_syscall(PUTS, (uint32_t)"[cp] READ ERR\n", 14, red);
                return;
            }

            // 5) siapkan read_request WRITE untuk file dst
            struct EXT2DriverRequest wreq = {
                .buf           = buf,
                .name          = (char*)src, // nama file src
                .name_len      = strlen(src),
                .parent_inode  = dst_inode, // inode dari direktori dst
                .buffer_size   = BLOCK_SIZE * BLOCK_COUNT,
                .is_directory  = false
            };
            int32_t wret = 0;
            user_syscall(WRITE, (uint32_t)&wreq, (uint32_t)&wret, 0);

            // 6) laporkan hasil WRITE
            if (wret == 0) {
                user_syscall(PUTS, (uint32_t)"[mv] OK\n", 8, 0xF);
            } else if (wret == 1) {
                user_syscall(PUTS, (uint32_t)"[mv] Entry dengan nama sudah ada\n", 36, 0xC);
            } else if (wret == 2) {
                user_syscall(PUTS, (uint32_t)"[mv] Parent folder tidak dapat dibaca / invalid\n", 50, 0xC);
            } else {
                user_syscall(PUTS, (uint32_t)"[mv] Error selain kategori diatas\n", 38, 0xC);
            }

            do_rm(src); // hapus file src setelah copy
        } else {
            // Jika keduanya file, kita bisa langsung rename
            do_cp(src, dst, current_dir_inode, current_dir_inode);
            do_rm(src);
        }
    }

}

void run_command() {
    if (check_command("clear")) {
        user_syscall(CLEAR, 0, 0, 0);
    } else if (check_command("ls")) {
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
        // 2) panggil user_syscall untuk baca direktori
        user_syscall(READ_DIR, (uint32_t)&req, (uint32_t)&retcode, 0);
        if (retcode != 0) {
            // kalau gagal, hentikan dan laporkan
            user_syscall(PUTS, (uint32_t)"[ls] READ_DIR ERR\n", 18, red);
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
                user_syscall(PUTS, (uint32_t)get_entry_name(entry), entry->name_len, 0xF);
                user_syscall(PUTS, (uint32_t)"\n", 1, 0xF);
            }
            offset += entry->rec_len;
        }
    } else if (check_command("cat")) {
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

        // 3) panggil user_syscall READ
        user_syscall(READ,(uint32_t)&req,(uint32_t)&ret, 0);

        // 4) jika error, laporkan
        if (ret != 0) {
            user_syscall(PUTS, (uint32_t)"[cat] READ ERR\n", 16, red);
            return;
        }

        // 5) cetak kontennya (data.buf sudah di–zero, jadi strlen mengukur panjang sebenarnya)
        uint32_t len = strlen((char*)data.buf);
        if (len > 0) {
            user_syscall(PUTS,(uint32_t)data.buf,len,0xF);
        }
    }  else if (check_command("mkdir")) {
        char *dirname = command + 6;
        do_mkdir(dirname);
    } else if (check_command("cp")) {
        // parse argumen: cp SRC DST
        char *space = strrchr(command + 3, ' ');
        if (!space) {
            user_syscall(PUTS, (uint32_t)"usage: cp SOURCE DEST\n", 21, red);
        } else {
            *space = '\0';
            const char *src = command + 3;
            const char *dst = space + 1;
            do_cp(src, dst, current_dir_inode, current_dir_inode);
        }
    }  else if (check_command("rm")) {
        // parse argumen: rm FILE
        const char *name = command + 3;
        if (*name == '\0') {
            user_syscall(PUTS, (uint32_t)"usage: rm FILE\n", 16, red);
        } else {
            do_rm(name);
        }
    } else if (check_command("mv")) {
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
            user_syscall(PUTS, (uint32_t)"Error: mv requires exactly 2 arguments\n", 39, red);
            user_syscall(PUTS, (uint32_t)"usage: mv SOURCE DEST\n", 22, red);
            return;
        }
        
        // Original parsing logic (now safe because we validated argument count)
        char *space = strrchr(command + 3, ' ');
        *space = '\0';
        const char *src = command + 3;
        const char *dst = space + 1;
        
        do_mv(src, dst);
    } else if (check_command("find")) {
        const char *name = command + 5;
        if (*name == '\0') {
            user_syscall(PUTS, (uint32_t)"usage: find NAME EMPTY\n", 18, red);
        } else {
            do_find(name);
        }
    } else if (check_command("cd")) {
        change_directory();
    } else if (check_command("stat")) {
        char *target = command + 5;
        // buang spasi depan
        while (*target == ' ') target++;
        if (is_directory(target)) {
            user_syscall(PUTS, (uint32_t)"[stat] directory\n", 17, white);
        } else if (is_file(target)) {
            user_syscall(PUTS, (uint32_t)"[stat] file\n", 12, white);
        } else {
            user_syscall(PUTS, (uint32_t)"[stat] not found\n", 17, red);
        }
    } else if (check_command("exec")) {
        exec(command + 5);
    } else if (check_command("kill")) {
        kill(command + 5);
    }  else if (check_command("ps")) {
        ps();
    } else if (check_command("cpdir")) {
        // parse argumen: cpdir SRC DST
        char *space = strrchr(command + 6, ' ');
        if (!space) {
            user_syscall(PUTS, (uint32_t)"usage: cpdir SOURCE DEST\n", 25, red);
        } else {
            *space = '\0';
            const char *src = command + 6;
            const char *dst = space + 1;


            do_cpdir(src, dst, current_dir_inode, current_dir_inode);
        }
    } else if (check_command("rmdir")) {
        // parse argumen: cpdir SRC DST
        const char *name = command + 6;

        do_rmdir(name);
    } else if (check_command("help")) {
        user_syscall(PUTS, (uint32_t)"Available commands:\n",                           20, light_cyan);
        user_syscall(PUTS, (uint32_t)"clear - Clear the screen\n",                       25, light_cyan);
        user_syscall(PUTS, (uint32_t)"ls - List files in current directory\n",           37, light_cyan);
        user_syscall(PUTS, (uint32_t)"cat <file> - Display file content\n",               34, light_cyan);
        user_syscall(PUTS, (uint32_t)"mkdir <dir> - Create a new directory\n",           37, light_cyan);
        user_syscall(PUTS, (uint32_t)"cp <src> <dst> - Copy file or directory\n",         40, light_cyan);
        user_syscall(PUTS, (uint32_t)"rm <file> - Remove a file\n",                       26, light_cyan);
        user_syscall(PUTS, (uint32_t)"mv <src> <dst> - Move or rename file/directory\n",   47, light_cyan);
        user_syscall(PUTS, (uint32_t)"find <name> - Find files/directories by name\n",    45, light_cyan);
        user_syscall(PUTS, (uint32_t)"cd <dir> - Change current directory\n",             36, light_cyan);
        user_syscall(PUTS, (uint32_t)"stat <name> - Show type of file or directory\n",    45, light_cyan);
        user_syscall(PUTS, (uint32_t)"exec <file> - Execute a program file\n",           37, light_cyan);
        user_syscall(PUTS, (uint32_t)"kill <pid> - Terminate a process by PID\n",         40, light_cyan);
        user_syscall(PUTS, (uint32_t)"ps - List running processes\n",                     28, light_cyan);
        user_syscall(PUTS, (uint32_t)"cpdir <src> <dst> - Copy directory recursively\n",  47, light_cyan);
        user_syscall(PUTS, (uint32_t)"rmdir <dir> - Remove a directory\n",                33, light_cyan);

    }  else {
        user_syscall(PUTS, (uint32_t) "Command not found\n", 18, red);
    }
}



int main(void) {
    user_syscall(KEYBOARD, 0, 0, 0);
    { struct BlockBuffer write_buf[BLOCK_COUNT] = {0}; const char *msg = "Hello from Ext2 FS!\n"; memcpy(write_buf[0].buf, msg, strlen(msg)); struct EXT2DriverRequest wr_req = { .buf = write_buf, .name = "hello.txt", .name_len = strlen("hello.txt"), .parent_inode = current_dir_inode, .buffer_size = strlen(msg), }; int32_t wret; user_syscall(WRITE, (uint32_t)&wr_req, (uint32_t)&wret, 0); }
    { struct BlockBuffer write_buf[BLOCK_COUNT] = {0}; const char *msg = "Hello from\n babimo!\n"; memcpy(write_buf[0].buf, msg, strlen(msg)); struct EXT2DriverRequest wr_req = { .buf = write_buf, .name = "babimo", .name_len = strlen("babimo"), .parent_inode = current_dir_inode, .buffer_size = strlen(msg), }; int32_t wret; user_syscall(WRITE, (uint32_t)&wr_req, (uint32_t)&wret, 0); }

    do_mkdir("testdir");
    do_mkdir("testdir2");
    struct BlockBuffer bls[BLOCK_COUNT] = {0};
    struct EXT2DriverRequest req = {
        .buf          = bls,
        .name         = "testdir",
        .name_len     = strlen("testdir"),
        .parent_inode = current_dir_inode,
        .buffer_size  = BLOCK_SIZE * BLOCK_COUNT
    };
    int32_t retcode = 0;
    user_syscall(READ_DIR, (uint32_t)&req, (uint32_t)&retcode, 0);
    if (retcode != 0) {
        user_syscall(PUTS, (uint32_t)"[init] READ_DIR testdir ERR\n", 28, red);
        return -1;
    }
        uint8_t *dir_buf = bls[0].buf;
        struct EXT2DirectoryEntry *entry = get_directory_entry(dir_buf, 0);
        if (!entry || entry->inode == 0) {
            user_syscall(PUTS, (uint32_t)"[init] testdir not found\n", 26, red);
            return -1;
        }
    for (int i = 0; i < 2; i++) {
        struct BlockBuffer write_buf[BLOCK_COUNT] = {0};
        char filename[32];
        const char *msg;
        strcpy(filename, i == 0 ? "file1" : "file2"); msg = i == 0 ? "Hello from file in testdir 111!\n" : "Hello from file in testdir 222!\n";
        // copy pesan ke buffer driver
        memcpy(write_buf[0].buf, msg, strlen(msg));
        struct EXT2DriverRequest wr_req = {
            .buf          = write_buf,
            .name         = filename,
            .name_len     = strlen(filename),
            .parent_inode = entry->inode, // inode dari testdir
            .buffer_size  = strlen(msg),
        };
        int32_t wret;
        user_syscall(WRITE, (uint32_t)&wr_req, (uint32_t)&wret, 0);
    }
    current_dir_inode = entry->inode;
    do_mkdir("testdir3");
    struct BlockBuffer bls2[BLOCK_COUNT] = {0};
    struct EXT2DriverRequest req2 = {
        .buf          = bls2,
        .name         = "testdir3",
        .name_len     = strlen("testdir3"),
        .parent_inode = current_dir_inode,
        .buffer_size  = BLOCK_SIZE * BLOCK_COUNT
    };

    int32_t retcode2 = 0;
    user_syscall(READ_DIR, (uint32_t)&req2, (uint32_t)&retcode2, 0);
    if (retcode2 != 0) {
        user_syscall(PUTS, (uint32_t)"[init] READ_DIR testdir3 ERR\n", 28, red);
        return -1;
    }

    uint8_t *dir_buf2 = bls2[0].buf;
    struct EXT2DirectoryEntry *entry2 = get_directory_entry(dir_buf2, 0);
    if (!entry2 || entry2->inode == 0) {
        user_syscall(PUTS, (uint32_t)"[init] testdir3 not found\n", 26, red);
        return -1;
    }

    // buat file di testdir3
    for (int i = 0; i < 2; i++) {
        struct BlockBuffer write_buf[BLOCK_COUNT] = {0};
        char filename[32];
        const char *msg;
        strcpy(filename, i == 0 ? "file3" : "file4"); msg = i == 0 ? "Hello from file in testdir3 333!\n" : "Hello from file in testdir3 444!\n";
        // copy pesan ke buffer driver
        memcpy(write_buf[0].buf, msg, strlen(msg));
        struct EXT2DriverRequest wr_req = {
            .buf          = write_buf,
            .name         = filename,
            .name_len     = strlen(filename),
            .parent_inode = entry2->inode, // inode dari testdir3
            .buffer_size  = strlen(msg),
        };
        int32_t wret;
        user_syscall(WRITE, (uint32_t)&wr_req, (uint32_t)&wret, 0);
    }
    current_dir_inode = 1; // kembali ke root

    // Welcome message
    user_syscall(PUTS, (uint32_t)"Welcome to the OverridOS!\n", 26, light_cyan);
    user_syscall(PUTS, (uint32_t)"Type 'help' for available commands.\n\n", 37, light_cyan);

    while (true) {
        user_syscall(PUTS, (uint32_t) path, path_size, light_cyan);
        user_syscall(PUTS, (uint32_t) "$ ", 2, green);
        get_command();
        run_command();
    }
    return 0;
}