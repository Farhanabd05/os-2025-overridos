#include "header/kernel-entrypoint.h"
#include "header/cpu/gdt.h"
#include "header/cpu/idt.h"
#include "header/ch1/framebuffer.h"
#include "header/ch1/portio.h"
#include "header/ch1/interrupt.h"

#include <stdint.h>
#include <stdbool.h>

void kernel_setup(void) {
    load_gdt(&_gdt_gdtr);
    pic_remap();
    initialize_idt();
    framebuffer_clear();
    framebuffer_set_cursor(0, 0);
    __asm__("int $0x4");
    while (true);
}
