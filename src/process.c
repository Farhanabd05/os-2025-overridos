#include "header/process/process.h"
#include "header/filesystem/ext2.h"
#include "header/memory/paging.h"
#include "header/stdlib/string.h"
#include "header/cpu/gdt.h"

static void user_syscall_2(uint32_t eax, uint32_t ebx, uint32_t ecx, uint32_t edx) {
    __asm__ volatile("mov %0, %%ebx" : /* <Empty> */ : "r"(ebx));
    __asm__ volatile("mov %0, %%ecx" : /* <Empty> */ : "r"(ecx));
    __asm__ volatile("mov %0, %%edx" : /* <Empty> */ : "r"(edx));
    __asm__ volatile("mov %0, %%eax" : /* <Empty> */ : "r"(eax));
    // Note : gcc usually use %eax as intermediate register,
    //        so it need to be the last one to mov
    __asm__ volatile("int $0x30");
}

void puts_22(char* val, uint32_t color)
{
    user_syscall_2(6, (uint32_t) val, strlen(val), color);
}

struct ProcessControlBlock _process_list[PROCESS_COUNT_MAX];

struct ProcessState process_manager_state = {
    .active_process_count = 0,
    .cur_idx = -1,
    .total_pid = 0,
};

void getActivePCB(struct ProcessControlBlock* ptr, int* count) {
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

uint32_t ceil_div(uint32_t a,uint32_t b){
    if (b == 0) {
        return 0;
    }

    uint32_t result = a / b;

    if (a % b != 0) {
        result++;
    }

    return result;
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

// Tambahkan helper function untuk print integer
void puts_22_integer(int number) {
    char buffer[20];
    int i = 0;
    if (number == 0) {
        puts_22("0", 0xF);
        return;
    }
    
    if (number < 0) {
        puts_22("-", 0xF);
        number = -number;
    }
    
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
    puts_22(buffer, 0xF);
}

void puts_22_hex(uint32_t value) {
    char buffer[12] = "0x";
    char hex_chars[] = "0123456789ABCDEF";
    
    for (int i = 7; i >= 0; i--) {
        buffer[2 + (7-i)] = hex_chars[(value >> (i * 4)) & 0xF];
    }
    buffer[10] = '\0';
    puts_22(buffer, 0xF);
}

int32_t process_create_user_process(struct EXT2DriverRequest request) {
    puts_22("Creating new user process: ", 0xF);
    puts_22(request.name, 0xE);
    puts_22("\n", 0xF);
    char filename[1024];
    for(int i = 0; i < request.name_len && i < 1023; i++) {
        filename[i] = request.name[i];
    }
    
    if (process_manager_state.active_process_count >= PROCESS_COUNT_MAX) {
        puts_22("ERROR: Max process count exceeded\n", 0x4);
        return PROCESS_CREATE_FAIL_MAX_PROCESS_EXCEEDED;
    }
    
    if ((uint32_t)request.buf >= KERNEL_VIRTUAL_ADDRESS_BASE) {
        puts_22("ERROR: Invalid entrypoint - ", 0x4);
        puts_22_hex((uint32_t)request.buf);
        puts_22("\n", 0x4);
        return PROCESS_CREATE_FAIL_INVALID_ENTRYPOINT;
    }

    int32_t index = get_inactive_process_index();
    if (index == -1) {
        puts_22("ERROR: No inactive process slot available\n", 0x4);
        return PROCESS_CREATE_FAIL_MAX_PROCESS_EXCEEDED;
    }
    puts_22("Using process slot: ", 0xF);
    puts_22_integer(index);
    puts_22("\n", 0xF);

    uint32_t pages_needed = ceil_div(request.buffer_size + PAGE_FRAME_SIZE, PAGE_FRAME_SIZE);
    puts_22("Pages needed: ", 0xF);
    puts_22_integer(pages_needed);
    puts_22("\n", 0xF);
    
    if (pages_needed > PROCESS_PAGE_FRAME_COUNT_MAX || !paging_allocate_check(pages_needed)) {
        puts_22("ERROR: Not enough memory\n", 0x4);
        return PROCESS_CREATE_FAIL_NOT_ENOUGH_MEMORY;
    }

    struct ProcessControlBlock* pcb = &_process_list[index];
    memset(pcb, 0, sizeof(struct ProcessControlBlock));
    
    memcpy(pcb->metadata.name, request.name, 8);
    pcb->metadata.pid = generate_new_pid();
    puts_22("Assigned PID: ", 0xF);
    puts_22_integer(pcb->metadata.pid);
    puts_22("\n", 0xF);
    
    pcb->metadata.active = true;
    pcb->metadata.cur_state = READY;

    struct PageDirectory* current_pd = paging_get_current_page_directory_addr();
    puts_22("Creating new page directory...\n", 0xF);
    pcb->context.page_directory_virtual_addr = paging_create_new_page_directory();
    paging_use_page_directory(pcb->context.page_directory_virtual_addr);

    puts_22("Allocating user pages...\n", 0xF);
    for (uint32_t i = 0; i < pages_needed; i++) {
        void* addr = request.buf + i * PAGE_FRAME_SIZE;
        paging_allocate_user_page_frame(pcb->context.page_directory_virtual_addr, addr);
        // paging_allocate_user_page_frame(
        pcb->memory.virtual_addr_used[i] = addr;
    }

    pcb->memory.page_frame_used_count = pages_needed;
    puts_22("Reading file into memory...\n", 0xF);

    request.name = filename;
    int8_t read_ret = read(request);
    puts_22("read() returned: ", 0xF);
    puts_22_integer(read_ret);
    puts_22("\n", 0xF);

    if (read_ret != 0) {
        puts_22("    parent_inode = ", 0xE);  puts_22_integer(request.parent_inode);  puts_22("\n", 0xE);
        puts_22("    buffer_size  = ", 0xE);  puts_22_integer(request.buffer_size);   puts_22("\n", 0xE);
        puts_22("    name_len     = ", 0xE);  puts_22_integer(request.name_len);      puts_22("\n", 0xE);
        puts_22("    name         = ", 0xE);  puts_22(request.name, 0xE);             puts_22("\n", 0xE);

        puts_22("ERROR: File system read failure\n", 0x4);
        return PROCESS_CREATE_FAIL_FS_READ_FAILURE;
    }

    paging_use_page_directory(current_pd);

    pcb->context.eip = (uint32_t)request.buf;
    puts_22("Entry point: ", 0xF);
    puts_22_hex(pcb->context.eip);
    puts_22("\n", 0xF);
    
    pcb->context.eflags = CPU_EFLAGS_BASE_FLAG | CPU_EFLAGS_FLAG_INTERRUPT_ENABLE;

    uint16_t seg = GDT_USER_DATA_SEGMENT_SELECTOR;
    pcb->context.cpu.segment.ds = seg;
    pcb->context.cpu.segment.es = seg;
    pcb->context.cpu.segment.fs = seg;
    pcb->context.cpu.segment.gs = seg;

    pcb->context.cpu.stack.esp = (uint32_t)request.buf + request.buffer_size - 4;
    puts_22("Stack pointer: ", 0xF);
    puts_22_hex(pcb->context.cpu.stack.esp);
    puts_22("\n", 0xF);
    
    process_manager_state.active_process_count++;
    puts_22("Process created successfully! Active processes: ", 0xA);
    puts_22_integer(process_manager_state.active_process_count);
    puts_22("\n", 0xA);
    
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
