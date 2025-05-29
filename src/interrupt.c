#include "header/cpu/portio.h"
#include "header/cpu/interrupt.h"
#include "header/driver/keyboard.h"
#include "header/memory/paging.h"
#include "header/text/framebuffer.h"
#include "header/filesystem/ext2.h"
#include "header/process/process.h"
#include "header/process/scheduler.h"
#include <stdint.h>

struct TSSEntry _interrupt_tss_entry = {
    .ss0  = GDT_KERNEL_DATA_SEGMENT_SELECTOR,
};

void io_wait(void) {
    out(0x80, 0);
}

void pic_ack(uint8_t irq) {
    if (irq >= 8) out(PIC2_COMMAND, PIC_ACK);
    out(PIC1_COMMAND, PIC_ACK);
}

void pic_remap(void) {
    // Starts the initialization sequence in cascade mode
    out(PIC1_COMMAND, ICW1_INIT | ICW1_ICW4);
    io_wait();
    out(PIC2_COMMAND, ICW1_INIT | ICW1_ICW4);
    io_wait();
    out(PIC1_DATA, PIC1_OFFSET); // ICW2: Master PIC vector offset
    io_wait();
    out(PIC2_DATA, PIC2_OFFSET); // ICW2: Slave PIC vector offset
    io_wait();
    out(PIC1_DATA, 0b0100); // ICW3: tell Master PIC, slave PIC at IRQ2 (0000 0100)
    io_wait();
    out(PIC2_DATA, 0b0010); // ICW3: tell Slave PIC its cascade identity (0000 0010)
    io_wait();

    out(PIC1_DATA, ICW4_8086);
    io_wait();
    out(PIC2_DATA, ICW4_8086);
    io_wait();

    // Disable all interrupts
    out(PIC1_DATA, PIC_DISABLE_ALL_MASK);
    out(PIC2_DATA, PIC_DISABLE_ALL_MASK);
}

void activate_keyboard_interrupt(void)
{
    out(PIC1_DATA, in(PIC1_DATA) & ~(1 << IRQ_KEYBOARD));
}

void activate_timer_interrupt(void) {
    __asm__ volatile("cli");
    // Setup how often PIT fire
    uint32_t pit_timer_counter_to_fire = PIT_TIMER_COUNTER;
    out(PIT_COMMAND_REGISTER_PIO, PIT_COMMAND_VALUE);
    out(PIT_CHANNEL_0_DATA_PIO, (uint8_t) (pit_timer_counter_to_fire & 0xFF));
    out(PIT_CHANNEL_0_DATA_PIO, (uint8_t) ((pit_timer_counter_to_fire >> 8) & 0xFF));

    // Activate the interrupt
    out(PIC1_DATA, in(PIC1_DATA) & ~(1 << IRQ_TIMER));
}

void uint32_to_hex(uint32_t value, char *out) {
    const char *hex = "0123456789ABCDEF";
    out[0] = '0';
    out[1] = 'x';
    for (int i = 0; i < 8; i++) {
        out[2 + i] = hex[(value >> (28 - i * 4)) & 0xF];
    }
    out[10] = '\0';
}

void main_interrupt_handler(struct InterruptFrame frame)
{
    switch (frame.int_number)
    {
    case PIC1_OFFSET + IRQ_KEYBOARD:
        keyboard_isr();
        break;
        // ...
    case 0x30:  // ADD THIS CASE
        syscall(frame);
        break;
    case (PIC1_OFFSET + IRQ_TIMER):
        scheduler_save_context_to_current_running_pcb((struct Context) {
            .cpu = frame.cpu,
            .eip = frame.int_stack.eip,
            .eflags = frame.int_stack.eflags,
            .page_directory_virtual_addr = paging_get_current_page_directory_addr()
        });
        /* WAJIB: beri tahu PIC bahwa IRQ0 sudah selesai */
        pic_ack(IRQ_TIMER);
        scheduler_switch_to_next_process();
        break;
    case  PAGE_FAULT:
        // Handle page fault
        uint32_t cr2;
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));

        char msg1[] = "[Page Fault] Virtual address: ";
        char addr_hex[11];
        uint32_to_hex(cr2, addr_hex);

        puts(msg1, strlen(msg1), 0xC);
        puts(addr_hex, strlen(addr_hex), 0xC);
        puts("\n", 1, 0xC);

        while (1) __asm__("hlt");
            __asm__("hlt");
            break;
        }
}

void set_tss_kernel_current_stack(void) {
    uint32_t stack_ptr;
    // Reading base stack frame instead esp
    __asm__ volatile ("mov %%ebp, %0": "=r"(stack_ptr) : /* <Empty> */);
    // Add 8 because 4 for ret address and other 4 is for stack_ptr variable
    _interrupt_tss_entry.esp0 = stack_ptr + 8; 
}


uint8_t cmos_read(uint8_t reg) {
    out(CMOS_ADDRESS_PORT, reg);
    return in(CMOS_DATA_PORT);
}

void syscall(struct InterruptFrame frame) {
    switch (frame.cpu.general.eax) {
        case 0:{
            *((int8_t *)frame.cpu.general.ecx) = read(*(struct EXT2DriverRequest*)frame.cpu.general.ebx);
            break;
            }
        case 1 : 
            // read dir
            *((int8_t *)frame.cpu.general.ecx) = read_directory((struct EXT2DriverRequest*)frame.cpu.general.ebx);
            break;
        case 2 :
            // write
            *((int8_t *)frame.cpu.general.ecx) = write((struct EXT2DriverRequest*)frame.cpu.general.ebx);
            break;
        case 3 :
            // delete
            *((int8_t *)frame.cpu.general.ecx) = delete(*(struct EXT2DriverRequest*)frame.cpu.general.ebx);
            break;
        case 4:
            get_keyboard_buffer((char*) frame.cpu.general.ebx);
            break;
        case 5 :
            // put
            framebuffer_put((char)frame.cpu.general.ebx, frame.cpu.general.edx);
            break;
        case 6:
            // puts
		    puts((char *)frame.cpu.general.ebx, frame.cpu.general.ecx, frame.cpu.general.edx);
            break;
        case 7: 
            keyboard_state_activate();
            break;
        case 8:
            // clear screen
            framebuffer_clear();
            break;
        case 13:
            // Create New Process
            *(uint32_t*)frame.cpu.general.ecx = process_create_user_process(*(struct EXT2DriverRequest*) frame.cpu.general.ebx);
            break;
        case 14:
            // Destroy Process
            process_destroy(frame.cpu.general.ebx);
            break;
        case 15:
            // Get List Active PCB
            getActivePCB((struct ProcessControlBlock*)frame.cpu.general.ebx,(int*)frame.cpu.general.ecx);
            break;
        case 16:
            // Read CMOS Clock
            *((uint8_t*)frame.cpu.general.ebx+0) = cmos_read(0x04);
            *((uint8_t*)frame.cpu.general.ebx+1) = cmos_read(0x02);
            *((uint8_t*)frame.cpu.general.ebx+2) = cmos_read(0x00);
            break;
        case 23:
            // Write Framebuffer without inserting to buffer terminal
            for(int i=0;i<20;i++){
                write_exact_loc(23,59+i,*((char*)frame.cpu.general.ebx+i),0xF,0);
            }
    }
}

