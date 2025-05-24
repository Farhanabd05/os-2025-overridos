#ifndef USER_SHELL_H
#define USER_SHELL_H

#include <stdint.h>
#include "../stdlib/string.h"   // untuk memcpy, strlen, dll

// ukuran maksimal prompt
#define PROMPT_SIZE    1024

#define BIOS_BLACK          0b0000
#define BIOS_BLUE           0b0001
#define BIOS_GREEN          0b0010
#define BIOS_CYAN           0b0011
#define BIOS_RED            0b0100
#define BIOS_MAGENTA        0b0101
#define BIOS_BROWN          0b0110
#define BIOS_GREY           0b0111   // Also called LIGHT GREY
#define BIOS_DARK_GREY      0b1000
#define BIOS_LIGHT_BLUE     0b1001
#define BIOS_LIGHT_GREEN    0b1010
#define BIOS_LIGHT_CYAN     0b1011
#define BIOS_LIGHT_RED      0b1100
#define BIOS_LIGHT_MAGENTA  0b1101
#define BIOS_YELLOW         0b1110
#define BIOS_WHITE          0b1111

// syscall numbers yang kita gunakan
#define ACTIVATE_KEYBOARD 7
#define GET_PROMPT        9

// state untuk shell
typedef struct {
    char prompt[PROMPT_SIZE];
    int  prompt_len;
    char cwd[256];       // buffer untuk working directory
} shell_state_t;

extern shell_state_t shell_state;

// inisialisasi shell_state sebelum dipakai
void init_shell_state(void);

// baca input user ke shell_state.prompt
void get_prompt(void);

// parsing & eksekusi perintah
void run_prompt(void);

// bersihkan prompt_len & prompt content
void clear_prompt(void);

// cetak working directory (mengisi shell_state.cwd lalu syscall menulis)
void print_curr_dir(void);

#endif // USER_SHELL_H
