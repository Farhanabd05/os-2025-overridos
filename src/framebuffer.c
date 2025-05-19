#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "header/stdlib/string.h"
#include "header/text/framebuffer.h"
#include "header/cpu/portio.h"

static uint16_t* _framebuffer_memory = (uint16_t*) FRAMEBUFFER_MEMORY_OFFSET;

int round_down_div(int x, int y)  {
    return (x >= 0 ? x / y : (x - (y - 1)) / y);
}
void framebuffer_set_cursor(uint8_t r, uint8_t c) {
    uint16_t position = r * WIDTH + c;
    out(CURSOR_PORT_CMD, 0x0F);
    out(CURSOR_PORT_DATA, (uint8_t) (position & 0xFF));
    out(CURSOR_PORT_CMD, 0x0E);
    out(CURSOR_PORT_DATA, (uint8_t) ((position >> 8) & 0xFF));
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
    for (int i = 0; i < HEIGHT; ++i) {
        for (int j = 0; j < WIDTH; ++j) {
            framebuffer_write(i, j, 0x00, cyan, black);
        }
    }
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