#include "header/process/process.h"
#include "header/memory/paging.h"
#include "header/stdlib/string.h"
#include "header/cpu/gdt.h"
#include <string.h>

struct ProcessControlBlock _process_list[PROCESS_COUNT_MAX] = {0};

static struct ProcessManagerState process_manager_state = {
    .is_process_active = {[0 ... PROCESS_COUNT_MAX-1]  = false},
    .active_process_count = 0,
};

int32_t process_list_get_inactive_index(){
    int32_t ret = 0;
    while(ret < PROCESS_COUNT_MAX && process_manager_state.is_process_active[ret]){
        ret++;
    }
    process_manager_state.is_process_active[ret] = true;
    process_manager_state.active_process_count++;
    return ret;
}

struct ProcessControlBlock* process_get_current_running_pcb_pointer(void){
    for (uint32_t i = 0; i < PROCESS_COUNT_MAX; i++){
        if (process_manager_state.is_process_active[i] && _process_list[i].metadata.state==RUNNING){
            return &_process_list[i];
        }
    }
    return NULL;
}

uint32_t ceil_div(uint32_t numerator, uint32_t denominator) {
    return (numerator + denominator - 1) / denominator;
}

/**
 * Generate a new process ID (PID) for the next process.
 * 
 * @return New PID value
 */
uint32_t process_generate_new_pid(int32_t index) {
    return (uint32_t) index;
}

static uint8_t process_load_buffer[0x10000];

int32_t process_create_user_process(struct EXT2DriverRequest request) {
    // copy filename
    char filename[256];
    strncpy(filename, request.name, request.name_len);
    int32_t retcode = PROCESS_CREATE_SUCCESS;
    int32_t p_index = -1; // Initialize to invalid index
    struct PageDirectory *old_page_dir = NULL;
    bool page_dir_switched = false;

    /////////////////// VALIDATING  ///////////////////
    
    if (process_manager_state.active_process_count >= PROCESS_COUNT_MAX) {
        retcode = PROCESS_CREATE_FAIL_MAX_PROCESS_EXCEEDED;
        goto exit_cleanup;
    }

    // Ensure entrypoint is not located at kernel's section at higher half
    if ((uint32_t) request.buf >= KERNEL_VIRTUAL_ADDRESS_BASE) {
        retcode = PROCESS_CREATE_FAIL_INVALID_ENTRYPOINT;
        goto exit_cleanup;
    }

    // Check whether memory is enough for the executable and additional frame for user stack
    uint32_t page_frame_count_needed = ceil_div(request.buffer_size, PAGE_FRAME_SIZE) + 2;
    if (!paging_allocate_check(page_frame_count_needed) || page_frame_count_needed > PROCESS_PAGE_FRAME_COUNT_MAX) {
        retcode = PROCESS_CREATE_FAIL_NOT_ENOUGH_MEMORY;
        goto exit_cleanup;
    }

    /////////////////// VALIDATING  ///////////////////

    // Process PCB 
    p_index = process_list_get_inactive_index();
    if (p_index >= PROCESS_COUNT_MAX) {
        retcode = PROCESS_CREATE_FAIL_MAX_PROCESS_EXCEEDED;
        goto exit_cleanup;
    }
    
    struct ProcessControlBlock *new_pcb = &(_process_list[p_index]);
    
    // Mark process as active immediately to prevent race conditions
    process_manager_state.is_process_active[p_index] = true;
    process_manager_state.active_process_count++;
    
    memset(new_pcb, 0, sizeof(struct ProcessControlBlock));
    
    // Load executable to kernel buffer FIRST (before any page directory operations)
    struct EXT2DriverRequest load_request = request;
    load_request.buf = process_load_buffer;
    int8_t read_result = read(load_request);
    if (read_result != 0) {
        retcode = PROCESS_CREATE_FAIL_FS_READ_FAILURE;
        goto exit_cleanup;
    }
    
    // Create new page directory
    new_pcb->context.page_directory_virtual_addr = paging_create_new_page_directory();
    if (!new_pcb->context.page_directory_virtual_addr) {
        retcode = PROCESS_CREATE_FAIL_NOT_ENOUGH_MEMORY;
        goto exit_cleanup;
    }
    
    // Switch to new page directory temporarily
    old_page_dir = paging_get_current_page_directory_addr();
    paging_use_page_directory(new_pcb->context.page_directory_virtual_addr);
    page_dir_switched = true;
    
    // Allocate virtual memory for process
    for (uint32_t i = 0; i < page_frame_count_needed; i++) {
        void *virtual_addr = (void*)(i * PAGE_FRAME_SIZE);
        if (!paging_allocate_user_page_frame(new_pcb->context.page_directory_virtual_addr, virtual_addr)) {
            retcode = PROCESS_CREATE_FAIL_NOT_ENOUGH_MEMORY;
            goto exit_cleanup;
        }
        new_pcb->memory.virtual_addr_used[i] = virtual_addr;
        new_pcb->memory.page_frame_used_count++;
    }
    
    // Copy executable from kernel buffer to virtual address 0
    memcpy((void*)0x0, process_load_buffer, request.buffer_size);
    
    // Setup initial context
    memset(&new_pcb->context.cpu, 0, sizeof(struct CPURegister));
    new_pcb->context.eip = 0x0; // Entry point at virtual address 0
    new_pcb->context.eflags = CPU_EFLAGS_BASE_FLAG | CPU_EFLAGS_FLAG_INTERRUPT_ENABLE;
    
    // Setup segment registers for user mode (with user privilege level 3)
    new_pcb->context.cpu.segment.ds = GDT_USER_DATA_SEGMENT_SELECTOR | 0x3;
    new_pcb->context.cpu.segment.es = GDT_USER_DATA_SEGMENT_SELECTOR | 0x3;
    new_pcb->context.cpu.segment.fs = GDT_USER_DATA_SEGMENT_SELECTOR | 0x3;
    new_pcb->context.cpu.segment.gs = GDT_USER_DATA_SEGMENT_SELECTOR | 0x3;
    
    // Setup stack pointer to end of allocated virtual memory (grows downward)
    new_pcb->context.cpu.stack.esp = (page_frame_count_needed * PAGE_FRAME_SIZE) - 4;
    new_pcb->context.cpu.stack.ebp = new_pcb->context.cpu.stack.esp;
    
    // 7. Setup metadata
    new_pcb->metadata.pid = process_generate_new_pid(p_index);
    new_pcb->metadata.state = READY;
    new_pcb->metadata.active = true;
    strncpy(new_pcb->metadata.name, filename,sizeof(new_pcb->metadata.name));
    new_pcb->metadata.name[sizeof(new_pcb->metadata.name) - 1] = '\0'; // Ensure null-termination
    
    // 8. Restore kernel page directory
    paging_use_page_directory(old_page_dir);
    page_dir_switched = false;
    
    return PROCESS_CREATE_SUCCESS;

exit_cleanup:
    // Restore page directory first if it was switched
    if (page_dir_switched && old_page_dir) {
        paging_use_page_directory(old_page_dir);
    }
    
    // Cleanup on error
    if (p_index >= 0 && p_index < PROCESS_COUNT_MAX) {
        struct ProcessControlBlock *pcb = &(_process_list[p_index]);
        
        // Free allocated page frames
        for (uint32_t i = 0; i < pcb->memory.page_frame_used_count; i++) {
            if (pcb->memory.virtual_addr_used[i] != NULL) {
                paging_free_user_page_frame(pcb->context.page_directory_virtual_addr, 
                                           pcb->memory.virtual_addr_used[i]);
            }
        }
        
        // Free page directory
        if (pcb->context.page_directory_virtual_addr) {
            paging_free_page_directory(pcb->context.page_directory_virtual_addr);
        }
        
        // Reset PCB
        memset(pcb, 0, sizeof(struct ProcessControlBlock));
        
        // Mark process as inactive
        process_manager_state.is_process_active[p_index] = false;
        process_manager_state.active_process_count--;
    }
    
    return retcode;
}

bool process_destroy(uint32_t pid) {
    if (pid >= PROCESS_COUNT_MAX || !process_manager_state.is_process_active[pid]) {
        return false; // Invalid PID
    }

    struct ProcessControlBlock* pcb = &_process_list[pid];

    // Change state to BLOCKED before destroy (if needed)
    if (pcb->metadata.state == RUNNING) {
        pcb->metadata.state = BLOCK;
    }

    // Switch to kernel page directory to safely unmap process memory
    struct PageDirectory* current_pd = paging_get_current_page_directory_addr();

    // Free all used memory pages
    for (uint32_t i = 0; i < pcb->memory.page_frame_used_count; i++) {
        if (pcb->memory.virtual_addr_used[i] != NULL) {
            paging_free_user_page_frame(pcb->context.page_directory_virtual_addr, pcb->memory.virtual_addr_used[i]);
            pcb->memory.virtual_addr_used[i] = NULL;
        }
    }

    // Free page directory
    if (pcb->context.page_directory_virtual_addr != NULL) {
        paging_free_page_directory(pcb->context.page_directory_virtual_addr);
        pcb->context.page_directory_virtual_addr = NULL;
    }

    // Reset PCB
    memset(pcb, 0, sizeof(struct ProcessControlBlock));

    // Mark process as inactive
    process_manager_state.is_process_active[pid] = false;
    process_manager_state.active_process_count--;

    // Restore original page directory
    paging_use_page_directory(current_pd);

    return true;
}


void getActivePCB(struct ProcessControlBlock* ptr, int* count) {
    *count = 0;
    for (int i = 0; i < PROCESS_COUNT_MAX; i++) {
        if (_process_list[i].metadata.active) {
            ptr[*count] = _process_list[i];
            (*count)++;
        }
    }
}