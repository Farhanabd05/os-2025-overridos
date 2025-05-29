#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "header/stdlib/string.h"
#include "header/text/framebuffer.h"
#include "header/cpu/portio.h"

static uint16_t* _framebuffer_memory = (uint16_t*) FRAMEBUFFER_MEMORY_OFFSET;

static struct FramebufferState framebuffer_state = {
        .row = 0, 
        .col = 0, 
        .fg = 0xF, 
        .bg = 0
    };

int round_down_div(int x, int y)  {
    return (x >= 0 ? x / y : (x - (y - 1)) / y);
}
void framebuffer_set_cursor(uint8_t r, uint8_t c) {
    uint16_t position = r * WIDTH + c;
    out(CURSOR_PORT_CMD, 0x0F);
    out(CURSOR_PORT_DATA, (uint8_t) (position & 0xFF));
    out(CURSOR_PORT_CMD, 0x0E);
    out(CURSOR_PORT_DATA, (uint8_t) ((position >> 8) & 0xFF));
    framebuffer_state.row = r;
    framebuffer_state.col = c;
}

void framebuffer_write(uint8_t row, uint8_t col, char c, uint8_t fg, uint8_t bg)
{
    // buat ngehandle newline
    row += round_down_div(row, WIDTH);
    col %= WIDTH;
    uint16_t position = row * WIDTH + col;
    uint16_t attribute = (bg << 4) | (fg & 0x0F);
    _framebuffer_memory[position] = (attribute << 8) | c;
}

void framebuffer_clear(void) {
    for (int i = 0; i < 20; ++i) { // Clear only rows 0 to 19
        for (int j = 0; j < WIDTH; ++j) {
            framebuffer_write(i, j, 0x00, cyan, black);
        }
    }
    framebuffer_state.row = 0;
    framebuffer_state.col = 0;

    framebuffer_set_cursor(0, 0); // Reset cursor to the top-left corner
}

void print_string(const char* str, int row, int col, uint8_t fg, uint8_t bg) {
    int i = 0;
    while (str[i] != '\0') {
        framebuffer_write(row, col + i, str[i], fg, bg);
        i++;
    }
}

// Fungsi untuk mencetak angka ke layar
void print_number(uint32_t num, int row, int col, uint8_t fg, uint8_t bg) {
    char buffer[11];
    int i = 0;
    
    if (num == 0) {
        framebuffer_write(row, col, '0', fg, bg);
        return;
    }
    
    while (num > 0) {
        buffer[i++] = (num % 10) + '0';
        num /= 10;
    }
    
    for (int j = 0; j < i; j++) {
        framebuffer_write(row, col + j, buffer[i - j - 1], fg, bg);
    }
}

void framebuffer_scrollup(){
    for(int row = 0; row < 21; row++){
        uint16_t* upper_row = (uint16_t*)(FRAMEBUFFER_MEMORY_OFFSET + row * WIDTH * 2);
        uint16_t* lower_row = (uint16_t*)(FRAMEBUFFER_MEMORY_OFFSET + (row + 1) * WIDTH * 2);
        memcpy(upper_row, lower_row, WIDTH * sizeof(uint16_t));
    }

    // Clear row 20 (last row of the scrollable area)
    uint16_t* last_row = (uint16_t*)(FRAMEBUFFER_MEMORY_OFFSET) + (21 * WIDTH);
    memset(last_row, 0, WIDTH * sizeof(uint16_t)); // Clear last row
}

void framebuffer_newline()
{       
        if (framebuffer_state.row >= 20) {
                framebuffer_scrollup();
                framebuffer_state.row--;
        }
        
        framebuffer_state.row++;
        framebuffer_state.col = 0;

        // Handling Framebuffer limit
        if (framebuffer_state.row >= HEIGHT)
        {
                framebuffer_state.row = 0;
        }

        framebuffer_set_cursor(framebuffer_state.row, framebuffer_state.col);
}

void framebuffer_put(char c, uint8_t fg_color){
    

        if (c == '\n')
        {
                framebuffer_newline();
                return;
        } else if (c == '\b') {
            if (framebuffer_state.col > 0) {
                framebuffer_state.col--;
            } else if (framebuffer_state.row > 0) {
                framebuffer_state.row--;
                framebuffer_state.col = WIDTH - 1;
            }

            // Hapus karakter dengan menulis spasi
            framebuffer_write(framebuffer_state.row, framebuffer_state.col, ' ', fg_color, framebuffer_state.bg);
            framebuffer_set_cursor(framebuffer_state.row, framebuffer_state.col);
            return;
        }

        framebuffer_write(framebuffer_state.row, framebuffer_state.col, c, fg_color, framebuffer_state.bg);
        framebuffer_state.col++;


    if (framebuffer_state.col >= WIDTH)
        {
                framebuffer_newline();
        }
        else
        {
        framebuffer_set_cursor(framebuffer_state.row, framebuffer_state.col);
        }
}

void puts(char* c, int len,  uint8_t fg_color) {
    for(int i = 0; i < len; i++) {
        framebuffer_put(c[i], fg_color);
    }
}

void write_exact_loc(uint8_t row, uint8_t col, char c, uint8_t fg, uint8_t bg){
    size_t loc = (row * 80 + col) * 2; // Menghitung posisi karakter c
    uint8_t color = (bg << 4) | (fg & 0X0F); // Memberi warna dan warna background pada karakter c
    FRAMEBUFFER_MEMORY_OFFSET[loc] = c;
    FRAMEBUFFER_MEMORY_OFFSET[loc + 1] = color;
}
