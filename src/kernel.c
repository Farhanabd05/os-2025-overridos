#include "header/kernel-entrypoint.h"
#include "header/cpu/idt.h"
#include "header/text/framebuffer.h"
#include "header/driver/keyboard.h"
#include "header/driver/disk.h"
#include <stdint.h>
#include <stdbool.h>

void kernel_setup(void) {
    load_gdt(&_gdt_gdtr);
    pic_remap();
    initialize_idt();
    activate_keyboard_interrupt();
    framebuffer_clear();
    framebuffer_set_cursor(0, 0);

    // Test Disk Connection with Kernel -- For Debugging Purpose -- Result = Works!
    // struct BlockBuffer b;
    // for (int i = 0; i < 512; i++) b.buf[i] = i % 16;
    // write_blocks(&b, 17, 1);

    int row = 0, col = 0;
    int line_lengths[HEIGHT];

    keyboard_state_activate();
    while (true) {
        char c;
        get_keyboard_buffer(&c);
        if (c)
        {
            if (c == '\n') // Enter
            {
                line_lengths[row] = col;
                ++row;
                col = 0;
            }
            else if (c == '\b') // Backspace
            {
                --col;
                if (col < 0) {
                    if (row < 1) {
                        ++col;
                    } else {
                        --row;
                        col = line_lengths[row];
                    }
                }
                framebuffer_write(row, col, ' ', cyan, black);
            }
            else // Every other letter
            {
                framebuffer_write(row, col, c, cyan, black);
                if (col >= WIDTH) {
                    line_lengths[row] = col;
                    ++row;
                    col = 0;
                } else {
                    ++col;
                }
            }
            framebuffer_set_cursor(row, col);
        }
    }
}
