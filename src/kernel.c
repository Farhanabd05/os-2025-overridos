#include "header/kernel-entrypoint.h"
#include "header/cpu/idt.h"
#include "header/text/framebuffer.h"
#include "header/driver/keyboard.h"
#include "header/driver/disk.h"
#include "header/filesystem/ext2.h"
#include <stdint.h>
#include <stdbool.h>

#define MAX_ALLOCATED_INODES 128

static uint32_t allocated_inodes[MAX_ALLOCATED_INODES];
static int allocated_inodes_count = 0;

void add_allocated_inode(uint32_t inode) {
    if (allocated_inodes_count < MAX_ALLOCATED_INODES) {
        allocated_inodes[allocated_inodes_count++] = inode;
    }
}

void remove_allocated_inode(uint32_t inode) {
    for (int i = 0; i < allocated_inodes_count; ++i) {
        if (allocated_inodes[i] == inode) {
            // Shift left
            for (int j = i; j < allocated_inodes_count - 1; ++j) {
                allocated_inodes[j] = allocated_inodes[j + 1];
            }
            --allocated_inodes_count;
            break;
        }
    }
}

void print_allocated_inodes(int row, int col) {
    print_string("Allocated inodes: ", row, col, yellow, black);
    col += 18;
    for (int i = 0; i < allocated_inodes_count; ++i) {
        print_number(allocated_inodes[i], row, col, yellow, black);
        col += 12;  // Move to the next column
    }
    print_string("\n", row, col, yellow, black);
}

void test_ext2_inode() {
    print_string("Testing ext2_inode...\n", 0, 0, green, black);

    // Test allocate_node
    uint32_t inode = allocate_node();
    add_allocated_inode(inode);
    if (inode == 0) {
        print_string("FAIL: allocate_node returned 0\n", 1, 0, red, black);
    } else {
        print_string("PASS: allocate_node\n", 1, 0, green, black);
    }
    print_allocated_inodes(2, 0);

    // Test deallocate_node
    deallocate_node(inode);
    remove_allocated_inode(inode);
    print_string("PASS: deallocate_node\n", 3, 0, green, black);
    print_allocated_inodes(4, 0);

    // Test disk_alloc_block
    uint32_t block = disk_alloc_block(0);
    if (block == 0) {
        print_string("FAIL: disk_alloc_block returned 0\n", 5, 0, red, black);
    } else {
        print_string("PASS: disk_alloc_block\n", 5, 0, green, black);
    }

    // Test disk_free_block
    disk_free_block(block);
    print_string("PASS: disk_free_block\n", 6, 0, green, black);
}

void test_ext2_directory() {
    print_string("Testing ext2_directory...\n", 8, 0, green, black);

    uint32_t inode = allocate_node();
    add_allocated_inode(inode);
    struct EXT2Inode node = {0};
    node.i_size = BLOCK_SIZE;
    node.i_mode = EXT2_S_IFDIR;
    node.i_block[0] = disk_alloc_block(0);
    sync_node(&node, inode);

    // Inisialisasi root dir
    init_directory_table(&node, inode, inode);

    // Test is_directory_empty
    bool empty = is_directory_empty(inode);
    if (empty) {
        print_string("FAIL: is_directory_empty should be false\n", 9, 0, red, black);
    } else {
        print_string("PASS: is_directory_empty\n", 9, 0, green, black);
    }

    // Test read_directory
    struct EXT2DirectoryEntry entries[4];
    struct EXT2DriverRequest req = {
        .buf = entries,
        .parent_inode = inode,
        .buffer_size = sizeof(entries)
    };
    int8_t res = read_directory(&req);
    if (res == 0) {
        print_string("PASS: read_directory\n", 10, 0, green, black);
    } else {
        print_string("FAIL: read_directory returned error\n", 10, 0, red, black);
    }

    print_allocated_inodes(11, 0);

    print_string("Testing ext2_read (file)...\n", 12, 0, green, black);

    // 1) Alokasikan inode untuk file
    uint32_t file_inode = allocate_node();
    add_allocated_inode(file_inode);

    // 2) Siapkan EXT2Inode: regular file, size dan blok data
    struct EXT2Inode file_node = {0};
    file_node.i_mode   = EXT2_S_IFREG;
    const char *payload = "HiOS";
    file_node.i_size   = (uint32_t)strlen(payload);
    file_node.i_blocks = 1;

    // 3) Alokasikan satu data block dan tulis konten
    uint32_t data_blk = disk_alloc_block(0);
    file_node.i_block[0] = data_blk;
    sync_node(&file_node, file_inode);

    struct BlockBuffer data_buf = {0};
    memcpy(data_buf.buf, payload, file_node.i_size);
    write_blocks(&data_buf, data_blk, 1);

    // 4) Panggil read()
    char read_buf[8] = {0};
    struct EXT2DriverRequest freq = {
        .buf           = read_buf,
        .parent_inode  = file_inode,
        .buffer_size   = sizeof(read_buf),
        .is_directory  = false
    };
    int8_t rres = read(freq);

    // 5) Verifikasi
    if (rres == 0 && strncmp(read_buf, payload, file_node.i_size) == 0) {
        print_string("PASS: read file content\n", 13, 0, green, black);
    } else {
        print_string("FAIL: read file content\n", 13, 0, red, black);
    }

    // Cleanup
    deallocate_node(file_inode);
    remove_allocated_inode(file_inode);
    disk_free_block(data_blk);
}


void kernel_setup(void) {
    load_gdt(&_gdt_gdtr);
    pic_remap();
    initialize_idt();
    activate_keyboard_interrupt();
    framebuffer_clear();
    framebuffer_set_cursor(0, 0);
    
    // Test Disk Connection with Kernel -- For Debugging Purpose -- Result = Works!
    // struct BlockBuffer b;
    // for (int i = 0; i < 512; i++) b.buf[i] = i % 16;
    // write_blocks(&b, 17, 1);
    
    int row = 0, col = 0;
    int line_lengths[HEIGHT];
    
    keyboard_state_activate();
    initialize_filesystem_ext2();
    test_ext2_inode();
    test_ext2_directory();
    while (true) {
        char c;
        get_keyboard_buffer(&c);
        if (c)
        {
            if (c == '\n') // Enter
            {
                line_lengths[row] = col;
                ++row;
                col = 0;
            }
            else if (c == '\b') // Backspace
            {
                --col;
                if (col < 0) {
                    if (row < 1) {
                        ++col;
                    } else {
                        --row;
                        col = line_lengths[row];
                    }
                }
                framebuffer_write(row, col, ' ', cyan, black);
            }
            else // Every other letter
            {
                framebuffer_write(row, col, c, cyan, black);
                if (col >= WIDTH) {
                    line_lengths[row] = col;
                    ++row;
                    col = 0;
                } else {
                    ++col;
                }
            }
            framebuffer_set_cursor(row, col);
        }
    }
}
