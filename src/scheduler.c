#include "header/process/scheduler.h"
#include "header/process/process.h"
#include "header/cpu/interrupt.h"
#include "header/memory/paging.h"
#include "header/text/framebuffer.h"

extern struct ProcessControlBlock _process_list[PROCESS_COUNT_MAX];

// Track which PID is currently running
static uint32_t scheduler_current_pid = UINT32_MAX;

void scheduler_init(void) {
    // Activate timer interrupt for preemption
    activate_timer_interrupt();

    // Find first READY process and start it immediately
    for (uint32_t i = 0; i < PROCESS_COUNT_MAX; i++) {
        if (_process_list[i].metadata.state == READY &&
            _process_list[i].context.page_directory_virtual_addr) {
            scheduler_current_pid = i;
            _process_list[i].metadata.state = RUNNING;
            // Load its page directory and context
            paging_use_page_directory((struct PageDirectory*)_process_list[i].context.page_directory_virtual_addr);
            process_context_switch(_process_list[i].context);
            break;
        }
    }
}

void scheduler_save_context_to_current_running_pcb(struct Context ctx) {
    if (scheduler_current_pid != UINT32_MAX) {
        _process_list[scheduler_current_pid].context = ctx;
    }
}

static uint32_t scheduler_round_robin_get_next_pid(void) {
    uint32_t next = scheduler_current_pid;
    // Search for next READY process in round-robin order
    for (uint32_t i = 1; i <= PROCESS_COUNT_MAX; i++) {
        uint32_t candidate = (next + i) % PROCESS_COUNT_MAX;
        if (_process_list[candidate].metadata.state == READY &&
            _process_list[candidate].context.page_directory_virtual_addr) {
            return candidate;
        }
    }
    // No other READY: continue current if still valid
    if (scheduler_current_pid != UINT32_MAX &&
        _process_list[scheduler_current_pid].metadata.state == RUNNING) {
        return scheduler_current_pid;
    }
    // Fallback: find any READY
    for (uint32_t i = 0; i < PROCESS_COUNT_MAX; i++) {
        if (_process_list[i].metadata.state == READY &&
            _process_list[i].context.page_directory_virtual_addr) {
            return i;
        }
    }
    // None: halt
    return UINT32_MAX;
}

__attribute__((noreturn)) void scheduler_switch_to_next_process(void) {
    // Save current running state
    if (scheduler_current_pid != UINT32_MAX) {
        if (_process_list[scheduler_current_pid].metadata.state == RUNNING) {
            _process_list[scheduler_current_pid].metadata.state = READY;
        }
    }

    // Determine next PID
    uint32_t next_pid = scheduler_round_robin_get_next_pid();
    if (next_pid == UINT32_MAX) {
        while (1) { __asm__ volatile("hlt"); }
    }

    // Switch to next
    scheduler_current_pid = next_pid;
    _process_list[next_pid].metadata.state = RUNNING;
    paging_use_page_directory((struct PageDirectory*)_process_list[next_pid].context.page_directory_virtual_addr);
    process_context_switch(_process_list[next_pid].context);
}

uint32_t scheduler_get_active_process_count(void) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < PROCESS_COUNT_MAX; i++) {
        enum PROCESS_STATE s = _process_list[i].metadata.state;
        if ((s == READY || s == RUNNING) && _process_list[i].context.page_directory_virtual_addr) {
            count++;
        }
    }
    return count;
}
