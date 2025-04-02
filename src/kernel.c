#include "header/kernel-entrypoint.h"
#include "header/cpu/gdt.h"
#include "header/ch1/framebuffer.h"
#include "header/ch1/portio.h"
#include <stdint.h>
#include <stdbool.h>

void kernel_setup(void) {
    framebuffer_clear();
    framebuffer_write(3, 8,  'H', 0, 0xF);
    framebuffer_write(3, 9,  'a', 0, 0xF);
    framebuffer_write(3, 10, 'i', 0, 0xF);
    framebuffer_write(3, 11, '!', 0, 0xF);
    framebuffer_set_cursor(3, 10);
    while (true);
}
