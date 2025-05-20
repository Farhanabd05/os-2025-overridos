#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "header/memory/paging.h"

static uint32_t debug_info[16] = {0};
static int debug_index = 0;

// Debug function for tracking paging operations
void debug_paging(const char* function_name, int line){
    debug_info[debug_index % 16] = (line << 16) | (debug_index & 0xFFFF);
    debug_index++;
    // In a real implementation, you might want to print this information
    // or have a way to inspect it through debugging
    // For now, we just store it in an array
    (void)function_name; // Suppress unused parameter warning
}
__attribute__((aligned(0x1000))) struct PageDirectory _paging_kernel_page_directory = {
    .entries  = {
        [0] = {
            .flag.present_bit       = 1,
            .flag.write_bit         = 1,
            .flag.use_pagesize_4_mb = 1,
            .lower_address          = 0,
        },
        [0x300] = {
            .flag.present_bit       = 1,
            .flag.write_bit         = 1,
            .flag.use_pagesize_4_mb = 1,
            .lower_address          = 0,
        },
    }
};

static struct PageManagerState page_manager_state = {
    .page_frame_map = {
        [0]                            = true,
        [1 ... PAGE_FRAME_MAX_COUNT-1] = false
    },
    // TODO: Initialize page manager state properly
    .free_page_frame_count = PAGE_FRAME_MAX_COUNT - 1
};


void update_page_directory_entry(
    struct PageDirectory *page_dir,
    void *physical_addr, 
    void *virtual_addr, 
    struct PageDirectoryEntryFlag flag
) {
    debug_paging("update_page_directory_entry", __LINE__);

    // Using uintptr_t for safe pointer to integer conversion
    uint32_t page_index = ((uintptr_t) virtual_addr >> 22) & 0x3FF;
    page_dir->entries[page_index].flag          = flag;
    page_dir->entries[page_index].lower_address = ((uintptr_t) physical_addr >> 22) & 0x3FF;
    flush_single_tlb(virtual_addr);
}

void flush_single_tlb(void *virtual_addr) {
    debug_paging("flush_single_tlb", __LINE__);
    asm volatile("invlpg (%0)" : /* <Empty> */ : "b"(virtual_addr): "memory");
}



/* --- Memory Management --- */
// TODO: Implement
bool paging_allocate_check(uint32_t amount) {
    debug_paging("paging_allocate_check", __LINE__);
    uint32_t frames_needed = (amount + PAGE_FRAME_SIZE - 1);
    // TODO: Check whether requested amount is available
    return frames_needed <= page_manager_state.free_page_frame_count;
}


bool paging_allocate_user_page_frame(struct PageDirectory *page_dir, void *virtual_addr) {
    /**
     * TODO: Find free physical frame and map virtual frame into it
     * - Find free physical frame in page_manager_state.page_frame_map[] using any strategies
     * - Mark page_manager_state.page_frame_map[]
     * - Update page directory with user flags:
     *     > present bit    true
     *     > write bit      true
     *     > user bit       true
     *     > pagesize 4 mb  true
     */ 
    debug_paging("paging_allocate_user_page_frame_start", __LINE__);
    // find free physical frame
    uint32_t frame_idx;
    bool found = false;
    for (frame_idx = 1; frame_idx < PAGE_FRAME_MAX_COUNT; frame_idx++) {
        if (!page_manager_state.page_frame_map[frame_idx]) {
            found = true;
            break;
        }
    }
    if (!found) {
        debug_paging("paging_allocate_user_page_frame_no_free_frame", __LINE__);
        return false; // No free frame available
    }
    // mark the frame as used
    page_manager_state.page_frame_map[frame_idx] = true;
    page_manager_state.free_page_frame_count--;

    // calculate physical address using uintptr_t for proper pointer arithmetic
    void* physical_addr = (void*)((uintptr_t)frame_idx * PAGE_FRAME_SIZE);
    
    // set up page directory entry with user flags
    struct PageDirectoryEntryFlag flag = {
        .present_bit       = 1,
        .write_bit         = 1,
        .user_bit          = 1,
        .use_pagesize_4_mb = 1
    };

    // update page directory entry
    update_page_directory_entry(page_dir, physical_addr, virtual_addr, flag);
    debug_paging("paging_allocate_user_page_frame_end", __LINE__);
    return true;
}

bool paging_free_user_page_frame(struct PageDirectory *page_dir, void *virtual_addr) {
    /* 
     * TODO: Deallocate a physical frame from respective virtual address
     * - Use the page_dir.table values to check mapped physical frame
     * - Remove the entry by setting it into 0
     */
     debug_paging("paging_free_user_page_frame_start", __LINE__);

     // get the page directory index
    uint32_t page_index = ((uintptr_t) virtual_addr >> 22) & 0x3FF;

    // check if the page is present
    if (!page_dir->entries[page_index].flag.present_bit) {
        debug_paging("paging_free_user_page_frame_not_present", __LINE__);
        return false; // Page not present
    }

    // get the frame index from the page directory entry
    uint32_t frame_idx = page_dir->entries[page_index].lower_address;

    // bounds check
    if (frame_idx >= PAGE_FRAME_MAX_COUNT) {
        debug_paging("paging_free_user_page_frame_invalid_frame_idx", __LINE__);
        return false; // Invalid frame index
    }

    // mark the frame as free
    page_manager_state.page_frame_map[frame_idx] = false;
    page_manager_state.free_page_frame_count++;

    // clear the page directory entry (mark as not present)
    struct PageDirectoryEntryFlag empty_flag = {0};
    page_dir->entries[page_index].flag = empty_flag;
    page_dir->entries[page_index].lower_address = 0;

    flush_single_tlb(virtual_addr); // Flush the TLB for the virtual address

    debug_paging("paging_free_user_page_frame_end", __LINE__);
    return true;
}