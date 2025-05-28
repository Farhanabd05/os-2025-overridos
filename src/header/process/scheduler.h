// scheduler.h - Pastikan deklarasi header sesuai dengan implementasi
#ifndef _SCHEDULER_H
#define _SCHEDULER_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "process.h"

/**
 * Initialize scheduler and activate timer interrupt
 */
void scheduler_init(void);

/**
 * Save context to current running process PCB
 * @param ctx Context to save
 */
void scheduler_save_context_to_current_running_pcb(struct Context ctx);

/**
 * Handle timer interrupt and decide whether to switch process
 * This is NOT noreturn - it only triggers switch when needed
 */
void scheduler_timer_handler(void);

/**
 * Switch to next process using round-robin algorithm
 * This function does NOT return - it switches context directly
 */
__attribute__((noreturn)) void scheduler_switch_to_next_process(void);

/**
 * Get number of active processes
 * @return Number of processes in READY or RUNNING state
 */
uint32_t scheduler_get_active_process_count(void);

/**
 * Context switch function - defined in assembly
 * This function does NOT return - it switches to new process context
 * @param ctx Context to switch to
 */
extern __attribute__((noreturn)) void process_context_switch(struct Context ctx);

#endif