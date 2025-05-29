#ifndef _FRAMEBUFFER_H
#define _FRAMEBUFFER_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/**
 * Terminal framebuffer
 * Resolution: 80x25
 * Starting at FRAMEBUFFER_MEMORY_OFFSET,
 * - Even number memory: Character, 8-bit
 * - Odd number memory:  Character color lower 4-bit, Background color upper 4-bit
*/
#define FRAMEBUFFER_MEMORY_OFFSET ((uint8_t*) 0xC00B8000)
#define CURSOR_PORT_CMD    0x03D4
#define CURSOR_PORT_DATA   0x03D5
#define WIDTH 80
#define HEIGHT 25

#define black 0x00
#define blue 0x01
#define green 0x02
#define cyan 0x03
#define red 0x04
#define magenta 0x05
#define brown 0x06
#define light_gray 0x07
#define dark_gray 0x08
#define light_blue 0x09
#define light_green 0x0A
#define light_cyan 0x0B
#define light_red 0x0C
#define light_magenta 0x0D
#define yellow 0x0E
#define white 0x0F

 struct FramebufferState{
        uint8_t row; 
        uint8_t col; 
        uint8_t fg; 
        uint8_t bg; 
    
}__attribute((packed)); 

/**
 * Set framebuffer character and color with corresponding parameter values.
 * More details: https://en.wikipedia.org/wiki/BIOS_color_attributes
 *
 * @param row Vertical location (index start 0)
 * @param col Horizontal location (index start 0)
 * @param c   Character
 * @param fg  Foreground / Character color
 * @param bg  Background color
 */
void framebuffer_write(uint8_t row, uint8_t col, char c, uint8_t fg, uint8_t bg);

/**
 * Set cursor to specified location. Row and column starts from 0
 *
 * @param r row
 * @param c column
*/
void framebuffer_set_cursor(uint8_t r, uint8_t c);

/**
 * Set all cell in framebuffer character to 0x00 (empty character)
 * and color to 0x07 (gray character & black background)
 * Extra note: It's allowed to use different color palette for this
 *
 */
void framebuffer_clear(void);

void print_string(const char* str, int row, int col, uint8_t fg, uint8_t bg);
// Fungsi untuk mencetak angka ke layar
void print_number(uint32_t num, int row, int col, uint8_t fg, uint8_t bg);

void framebuffer_newline(void);
void framebuffer_put(char c,uint8_t fg_color);
void puts(char* c, int len,  uint8_t fg_color);

void write_exact_loc(uint8_t row, uint8_t col, char c, uint8_t fg, uint8_t bg);
#endif