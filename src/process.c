#include "header/process/process.h"
#include "header/filesystem/ext2.h"
#include "header/memory/paging.h"
#include "header/stdlib/string.h"
#include "header/cpu/gdt.h"

struct ProcessControlBlock _process_list[PROCESS_COUNT_MAX];

struct ProcessState process_manager_state = {
    .active_process_count = 0,
    .cur_idx = -1,
    .total_pid = 0,
};

void get_active_pcbs(struct ProcessControlBlock* ptr, int* count) {
    *count = 0;
    for (int i = 0; i < PROCESS_COUNT_MAX; i++) {
        if (_process_list[i].metadata.active) {
            ptr[*count] = _process_list[i];
            (*count)++;
        }
    }
}

int get_inactive_process_index() {
    for (int i = 0; i < PROCESS_COUNT_MAX; i++) {
        if (!_process_list[i].metadata.active) return i;
    }
    return -1;
}

uint32_t generate_new_pid() {
    return ++process_manager_state.total_pid;
}

uint32_t ceil_div(uint32_t a, uint32_t b) {
    return (a + b - 1) / b;
}

bool release_memory(struct ProcessControlBlock* pcb) {
    for (uint32_t i = 0; i < pcb->memory.page_frame_used_count; i++) {
        void* addr = pcb->memory.virtual_addr_used[i];
        paging_free_user_page_frame(pcb->context.page_directory_virtual_addr, addr);
        pcb->memory.virtual_addr_used[i] = NULL;
    }

    struct PageDirectory* current_pd = paging_get_current_page_directory_addr();
    paging_use_page_directory(pcb->context.page_directory_virtual_addr);
    paging_free_page_directory(pcb->context.page_directory_virtual_addr);
    if (current_pd != pcb->context.page_directory_virtual_addr) {
        paging_use_page_directory(current_pd);
    }

    pcb->memory.page_frame_used_count = 0;
    return true;
}

int32_t process_create_user_process(struct EXT2DriverRequest request) {
    if (process_manager_state.active_process_count >= PROCESS_COUNT_MAX) return PROCESS_CREATE_FAIL_MAX_PROCESS_EXCEEDED;
    if ((uint32_t)request.buf >= KERNEL_VIRTUAL_ADDRESS_BASE) return PROCESS_CREATE_FAIL_INVALID_ENTRYPOINT;

    int32_t index = get_inactive_process_index();
    if (index == -1) return PROCESS_CREATE_FAIL_MAX_PROCESS_EXCEEDED;

    uint32_t pages_needed = ceil_div(request.buffer_size + PAGE_FRAME_SIZE, PAGE_FRAME_SIZE);
    if (pages_needed > PROCESS_PAGE_FRAME_COUNT_MAX || !paging_allocate_check(pages_needed)) return PROCESS_CREATE_FAIL_NOT_ENOUGH_MEMORY;

    struct ProcessControlBlock* pcb = &_process_list[index];
    memset(pcb, 0, sizeof(struct ProcessControlBlock));

    memcpy(pcb->metadata.name, request.name, 8);
    pcb->metadata.pid = generate_new_pid();
    pcb->metadata.active = true;
    pcb->metadata.cur_state = READY;

    struct PageDirectory* current_pd = paging_get_current_page_directory_addr();
    pcb->context.page_directory_virtual_addr = paging_create_new_page_directory();
    paging_use_page_directory(pcb->context.page_directory_virtual_addr);

    for (uint32_t i = 0; i < pages_needed; i++) {
        void* addr = request.buf + i * PAGE_FRAME_SIZE;
        paging_allocate_user_page_frame(pcb->context.page_directory_virtual_addr, addr);
        pcb->memory.virtual_addr_used[i] = addr;
    }

    pcb->memory.page_frame_used_count = pages_needed;
    if (read(request) != 0) return PROCESS_CREATE_FAIL_FS_READ_FAILURE;

    paging_use_page_directory(current_pd);

    pcb->context.eip = (uint32_t)request.buf;
    pcb->context.eflags = CPU_EFLAGS_BASE_FLAG | CPU_EFLAGS_FLAG_INTERRUPT_ENABLE;

    uint16_t seg = GDT_USER_DATA_SEGMENT_SELECTOR;
    pcb->context.cpu.segment.ds = seg;
    pcb->context.cpu.segment.es = seg;
    pcb->context.cpu.segment.fs = seg;
    pcb->context.cpu.segment.gs = seg;

    pcb->context.cpu.stack.esp = (uint32_t)request.buf + request.buffer_size - 4;
    process_manager_state.active_process_count++;
    return PROCESS_CREATE_SUCCESS;
}

struct ProcessControlBlock* process_get_current_running_pcb_pointer(void) {
    return process_manager_state.cur_idx == -1 ? NULL : &_process_list[process_manager_state.cur_idx];
}

bool process_destroy(uint32_t pid) {
    for (int i = 0; i < PROCESS_COUNT_MAX; i++) {
        if (_process_list[i].metadata.pid == pid && _process_list[i].metadata.active) {
            release_memory(&_process_list[i]);
            _process_list[i].metadata.active = false;
            process_manager_state.active_process_count--;

            if (process_manager_state.active_process_count == 0) {
                asm volatile("outw %0, %1" : : "a"((uint16_t)0x2000), "Nd"((uint16_t)0x604));
            }
            return true;
        }
    }
    return false;
}
