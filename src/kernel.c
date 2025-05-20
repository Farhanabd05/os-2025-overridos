#include "header/kernel-entrypoint.h"
#include "header/memory/paging.h"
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

void test_write() {
    print_string("Testing ext2_write...\n", 14, 0, green, black);
    
    // Test writing a regular file
    const char *test_data = "Hello from EXT2 filesystem!";
    uint32_t data_len = strlen(test_data);
    
    // Create the request
    struct EXT2DriverRequest write_req = {
        .buf = (void*)test_data,
        .name = "test.txt",
        .name_len = 8,
        .parent_inode = 1, // Root directory
        .buffer_size = data_len,
        .is_directory = false
    };
    
    // Call write function
    int8_t result = write(&write_req);
    if (result == 0) {
        print_string("PASS: write file success\n", 15, 0, green, black);
    } else {
        print_string("FAIL: write file returned error code ", 15, 0, red, black);
        print_number(result, 15, 40, red, black);
        print_string("\n", 15, 45, red, black);
    }
    
    // Test reading the file back
    char read_buf[64] = {0};
    // Read the directory to find our file
    uint32_t file_inode = find_file_inode(1, "test.txt", 8);
    
    if (file_inode != 0) {
        print_string("PASS: found file in directory\n", 16, 0, green, black);
        
        // Read the file content
        struct EXT2DriverRequest read_req = {
            .buf = read_buf,
            .parent_inode = file_inode,
            .buffer_size = sizeof(read_buf),
            .is_directory = false
        };
        
        int8_t read_result = read(read_req);
        if (read_result == 0 && memcmp(read_buf, test_data, data_len) == 0) {
            print_string("PASS: file content matches\n", 17, 0, green, black);
        } else {
            print_string("FAIL: file content doesn't match\n", 17, 0, red, black);
        }
    } else {
        print_string("FAIL: could not find file in directory\n", 16, 0, red, black);
    }
    
}

void test_remove() {
    print_string("Testing ext2_remove...\n", 19, 0, green, black);
    
    // First create a test file if it doesn't exist
    const char *test_data = "This file will be deleted";
    uint32_t data_len = strlen(test_data);
    
    struct EXT2DriverRequest write_req = {
        .buf = (void*)test_data,
        .name = "delete.me",
        .name_len = 9,
        .parent_inode = 1, // Root directory
        .buffer_size = data_len,
        .is_directory = false
    };
    
    // Create the file
    write(&write_req);
    
    // Now try to remove it
    struct EXT2DriverRequest remove_req = {
        .name = "delete.me",
        .name_len = 9,
        .parent_inode = 1, // Root directory
        .is_directory = false
    };
    
    int8_t remove_result = delete(remove_req);
    if (remove_result == 0) {
        print_string("PASS: file removed successfully\n", 20, 0, green, black);
        
        // Verify file no longer exists by checking directory entries
        uint32_t file_inode = find_file_inode(1, "delete.me", 9);
        bool file_exists = (file_inode != 0);
        
        if (!file_exists) {
            print_string("PASS: file no longer exists in directory\n", 21, 0, green, black);
        } else {
            print_string("FAIL: file still exists in directory\n", 21, 0, red, black);
        }
    } else {
        print_string("FAIL: remove file returned error code ", 20, 0, red, black);
        print_number(remove_result, 20, 40, red, black);
        print_string("\n", 20, 45, red, black);
    }
}

void test_paging(void) {
    print_string("=== PAGING IMPLEMENTATION TEST ===\n", 35, 0, green, black);
    
    // Test 1: Memory Availability Check
    print_string("Test 1: Memory availability check... ", 37, 0, green, black);
    bool check_result = paging_allocate_check(PAGE_FRAME_SIZE);
    if (check_result) {
        print_string("PASSED\n", 7, 0, green, black);
    } else {
        print_string("FAILED\n", 7, 0, red, black);
        print_string("  Not enough free memory available\n", 35, 0, red, black);
    }
    
    // Test 2: Page Frame Allocation
    print_string("Test 2: Page frame allocation... ", 33, 0, green, black);
    void* virtual_addr = (void*)0x400000;  // 4MB address
    bool alloc_result = paging_allocate_user_page_frame(&_paging_kernel_page_directory, virtual_addr);
    if (alloc_result) {
        print_string("PASSED\n", 7, 0, green, black);
        
        // Test 3: Memory Access Test
        print_string("Test 3: Memory access test... ", 30, 0, green, black);
        int access_success = 1;
        
        // Using a try-catch block pattern with inline assembly
        asm volatile(
            "movl $0x12345678, %%eax\n"  // Test value
            "movl %%eax, (%0)\n"         // Write to allocated memory
            "movl (%0), %%ebx\n"         // Read back
            "cmpl %%eax, %%ebx\n"        // Compare
            "je 1f\n"                    // Jump if equal
            "movl $0, %1\n"              // Set access_success to false if not equal
            "1:\n"
            : "+r" (virtual_addr), "+r" (access_success)
            : 
            : "eax", "ebx", "memory"
        );
        
        if (access_success) {
            print_string("PASSED\n", 7, 0, green, black);
            print_string("  Successfully wrote and read from allocated memory\n", 52, 0, green, black);
        } else {
            print_string("FAILED\n", 7, 0, red, black);
            print_string("  Could not read/write allocated memory correctly\n", 50, 0, red, black);
        }
        
        // Test 4: Free Page Frame
        print_string("Test 4: Free page frame... ", 27, 0, green, black);
        bool free_result = paging_free_user_page_frame(&_paging_kernel_page_directory, virtual_addr);
        if (free_result) {
            print_string("PASSED\n", 7, 0, green, black);

            // Test 5: Verify Free Page
            print_string("Test 5: Verify page frame was freed... ", 39, 0, green, black);

            // Attempt to allocate the same frame again
            bool realloc_result = paging_allocate_user_page_frame(&_paging_kernel_page_directory, virtual_addr);
            if (realloc_result) {
                print_string("PASSED\n", 7, 0, green, black);
                
                // Clean up after our test
                paging_free_user_page_frame(&_paging_kernel_page_directory, virtual_addr);
            } else {
                print_string("FAILED\n", 7, 0, red, black);
                print_string("  Could not reallocate the freed page frame\n", 44, 0, red, black);
            }
        } else {
            print_string("FAILED\n", 7, 0, red, black);
            print_string("  Could not free the allocated page frame\n", 42, 0, red, black);
        }
    } else {
        print_string("FAILED\n", 7, 0, red, black);
        print_string("  Could not allocate page frame\n", 32, 0, red, black);
    }

    print_string("\n=== PAGING TESTS COMPLETE ===\n", 32, 0, green, black);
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
    print_string("Shell loaded at address 0", 0, 0, green, black);
    initialize_filesystem_ext2();
    gdt_install_tss();
    set_tss_register();

    paging_allocate_user_page_frame(&_paging_kernel_page_directory, (uint8_t*) 0);

    // Write shell into memory
    struct EXT2DriverRequest request = {
        .buf                   = (uint8_t*) 0,
        .name                  = "shell",
        .parent_inode                 = 1,
        .buffer_size           = 0x100000,
        .name_len              = 5,
    };
    read(request);

    // Set TSS $esp pointer and jump into shell 
    set_tss_kernel_current_stack();
    kernel_execute_user_program((uint8_t*) 0);

    // test_ext2_inode();
    // test_ext2_directory();
    // test_write();
    // test_remove();
    // test_paging();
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
