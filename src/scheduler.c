#include "header/process/scheduler.h"
#include "header/process/process.h"
#include "header/cpu/interrupt.h"
#include "header/memory/paging.h"
#include "header/text/framebuffer.h"

static struct {
    uint32_t current_running_pid;
    uint32_t active_process_count;
    bool scheduler_initialized;
    uint32_t timer_ticks;
    uint32_t time_slice_ticks;
} scheduler_state = {
    .current_running_pid = 0,
    .active_process_count = 0,
    .scheduler_initialized = false,
    .timer_ticks = 0,
    .time_slice_ticks = 50
};

extern struct ProcessControlBlock _process_list[PROCESS_COUNT_MAX];

void scheduler_init(void) {
    activate_timer_interrupt();

    scheduler_state.active_process_count = 0;
    
    for (uint32_t i = 0; i < PROCESS_COUNT_MAX; i++) {
        if (_process_list[i].metadata.state == READY) {
            scheduler_state.active_process_count++;
            if (scheduler_state.current_running_pid == 0 && _process_list[i].context.page_directory_virtual_addr != NULL) {
                _process_list[i].metadata.state = RUNNING;
                scheduler_state.current_running_pid = i;
            } else if (scheduler_state.current_running_pid == 0 && i == 0) {
                 _process_list[i].metadata.state = RUNNING;
                 scheduler_state.current_running_pid = i;
            }
        }
    }

    scheduler_state.scheduler_initialized = true;
}

void scheduler_save_context_to_current_running_pcb(struct Context ctx) {
    struct ProcessControlBlock *current_pcb = process_get_current_running_pcb_pointer();
    if (current_pcb != NULL) {
        current_pcb->context = ctx;
    }
}

static uint32_t scheduler_round_robin_get_next_pid(void) {
    uint32_t next_pid = scheduler_state.current_running_pid;
    uint32_t initial_pid = next_pid; 
    bool found_next = false;

    for (uint32_t i = 0; i < PROCESS_COUNT_MAX; i++) {
        next_pid = (next_pid + 1) % PROCESS_COUNT_MAX;

        if (_process_list[next_pid].metadata.state == READY &&
            _process_list[next_pid].context.page_directory_virtual_addr != NULL) {
            found_next = true;
            return next_pid;
        }
    }
    
    if (!found_next && _process_list[initial_pid].metadata.state == RUNNING && _process_list[initial_pid].context.page_directory_virtual_addr != NULL) {
        return initial_pid;
    }
    
    // Fallback: cari process READY mana saja jika tidak ada yang setelah current_running_pid
    for (uint32_t i = 0; i < PROCESS_COUNT_MAX; i++) {
        if (_process_list[i].metadata.state == READY && _process_list[i].context.page_directory_virtual_addr != NULL) {
            return i;
        }
    }

    return scheduler_state.current_running_pid;
}

void scheduler_timer_handler(void) {
    scheduler_state.timer_ticks++;
    
    // Tingkatkan time slice agar process mendapat waktu eksekusi lebih lama
    if (scheduler_state.timer_ticks >= (scheduler_state.time_slice_ticks * 5) &&  // tambah * 5
        scheduler_get_active_process_count() > 1) {
        scheduler_state.timer_ticks = 0;
        scheduler_switch_to_next_process();
    }
}

__attribute__((noreturn)) void scheduler_switch_to_next_process(void) {
    struct ProcessControlBlock *current_pcb = process_get_current_running_pcb_pointer();

    if (current_pcb != NULL && current_pcb->metadata.state == RUNNING) {
        current_pcb->metadata.state = READY;
    }

    uint32_t next_pid = scheduler_round_robin_get_next_pid();

    if (_process_list[next_pid].metadata.state != READY && _process_list[next_pid].metadata.state != RUNNING) {
         // Jika next_pid yang dipilih round robin tidak valid, coba cari lagi dari awal
         bool found_fallback = false;
         for(uint32_t i = 0; i < PROCESS_COUNT_MAX; ++i) {
             if ((_process_list[i].metadata.state == READY || _process_list[i].metadata.state == RUNNING) &&
                 _process_list[i].context.page_directory_virtual_addr != NULL) {
                 next_pid = i;
                 found_fallback = true;
                 break;
             }
         }
         if (!found_fallback) { // Jika benar-benar tidak ada proses yang bisa dijalankan
            while (1) {
                __asm__ volatile("hlt");
            }
         }
    }
    
    // Pastikan process yang akan dijalankan valid
    if (_process_list[next_pid].context.page_directory_virtual_addr == NULL) {
        // Jika process selanjutnya tidak memiliki page directory (mungkin belum sepenuhnya siap atau rusak)
        // Cari process lain yang valid, atau halt jika tidak ada.
        bool found_another = false;
        for(uint32_t i = 0; i < PROCESS_COUNT_MAX; ++i) {
            uint32_t candidate_pid = (next_pid + 1 + i) % PROCESS_COUNT_MAX; // Cek dari setelah next_pid
            if ((_process_list[candidate_pid].metadata.state == READY || _process_list[candidate_pid].metadata.state == RUNNING) &&
                _process_list[candidate_pid].context.page_directory_virtual_addr != NULL) {
                next_pid = candidate_pid;
                found_another = true;
                break;
            }
        }
        if (!found_another) {
             while (1) {
                __asm__ volatile("hlt");
            }
        }
    }


    scheduler_state.current_running_pid = next_pid;
    _process_list[next_pid].metadata.state = RUNNING;

    paging_use_page_directory((struct PageDirectory*)_process_list[next_pid].context.page_directory_virtual_addr);
    
    process_context_switch(_process_list[next_pid].context);
}

uint32_t scheduler_get_active_process_count(void) {
    uint32_t count = 0;
    
    for (uint32_t i = 0; i < PROCESS_COUNT_MAX; i++) {
        if (_process_list[i].metadata.state == READY ||
            _process_list[i].metadata.state == RUNNING) {
             if (_process_list[i].context.page_directory_virtual_addr != NULL) {
                count++;
             }
        }
    }
    
    scheduler_state.active_process_count = count;
    return count;
}