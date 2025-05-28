#include "header/process/scheduler.h"
#include "header/process/process.h"
#include "header/cpu/interrupt.h"

void user_syscall_22(uint32_t eax, uint32_t ebx, uint32_t ecx, uint32_t edx) {
    __asm__ volatile("mov %0, %%ebx" : /* <Empty> */ : "r"(ebx));
    __asm__ volatile("mov %0, %%ecx" : /* <Empty> */ : "r"(ecx));
    __asm__ volatile("mov %0, %%edx" : /* <Empty> */ : "r"(edx));
    __asm__ volatile("mov %0, %%eax" : /* <Empty> */ : "r"(eax));
    // Note : gcc usually use %eax as intermediate register,
    //        so it need to be the last one to mov
    __asm__ volatile("int $0x30");
}

void puts_3(char* val, uint32_t color)
{
    user_syscall_22(6, (uint32_t) val, strlen(val), color);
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
    puts_3(buffer,0xF);
}

void scheduler_init(void) {
    // Initialize the process manager state
    activate_timer_interrupt();
}
void scheduler_save_context_to_current_running_pcb(struct Context ctx){
    struct ProcessControlBlock* cur_run = &_process_list[process_manager_state.cur_idx];
    cur_run->context.cpu = ctx.cpu;
    cur_run->context.eflags = ctx.eflags;
    cur_run->context.eip = ctx.eip;
}


void scheduler_switch_to_next_process(void){
    // if (process_manager_state.active_process_count > 1) {
    int idx = (process_manager_state.cur_idx + 1) % PROCESS_COUNT_MAX;
    while (!_process_list[idx].metadata.active) {
        idx = (idx + 1) % PROCESS_COUNT_MAX;
    }
    _process_list[process_manager_state.cur_idx].metadata.cur_state = READY;
    struct Context *ctx = &_process_list[idx].context;
    paging_use_page_directory(ctx->page_directory_virtual_addr);
    puts_3("DEBUG: scheduling PID=", 0x0A);
    puts_2_integer(_process_list[idx].metadata.pid);
    puts_3("\n", 0x0A);
    paging_use_page_directory(ctx->page_directory_virtual_addr);
    process_manager_state.cur_idx = idx;
    _process_list[idx].metadata.cur_state = RUNNING;
    process_context_switch(*ctx);
}
