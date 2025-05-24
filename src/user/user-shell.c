#include <stdint.h>
#include "../header/filesystem/ext2.h"
#include "../header/stdlib/string.h"    // untuk strlen()
#include "../header/shell/user-shell.h"     // untuk syscall()
#include "../header/text/framebuffer.h"   // untuk puts()

#define BLOCK_COUNT 16
shell_state_t shell_state;

void clear_prompt(void) {
    shell_state.prompt_len = 0;
    shell_state.prompt[0]   = '\0';
}

void init_shell_state(void) {
    clear_prompt();
    // jika ingin, inisialisasi cwd ke root:
    shell_state.cwd[0] = '/';
    shell_state.cwd[1] = '\0';
}


void syscall(uint32_t eax, uint32_t ebx, uint32_t ecx, uint32_t edx) {
    __asm__ volatile("mov %0, %%ebx" : /* <Empty> */ : "r"(ebx));
    __asm__ volatile("mov %0, %%ecx" : /* <Empty> */ : "r"(ecx));
    __asm__ volatile("mov %0, %%edx" : /* <Empty> */ : "r"(edx));
    __asm__ volatile("mov %0, %%eax" : /* <Empty> */ : "r"(eax));
    // Note : gcc usually use %eax as intermediate register,
    //        so it need to be the last one to mov
    __asm__ volatile("int $0x30");
}

static void print_prompt(void) {
    const char *prompt = "shell> ";
    uint32_t len = strlen(prompt);
    syscall(6, (uint32_t)prompt, len, 0xF);  // 0xF = warna putih
}


void get_prompt() {
    clear_prompt();

    char end_of_buffer = '\0';
    char buf[PROMPT_SIZE];          // PROMPT_SIZE biasanya 1024

    while (1) {
        // syscall 9 = GET_PROMPT
        syscall(GET_PROMPT,
                (uint32_t)&end_of_buffer,
                (uint32_t)&shell_state.prompt_len,
                (uint32_t)buf);

        if (end_of_buffer == '\n') {
            // buang newline di akhir
            shell_state.prompt_len -= 1;
            // salin isi buffer ke shell_state.prompt
            memcpy(shell_state.prompt,
                   buf,
                   shell_state.prompt_len);
            break;
        }
    }

    // akhiri string
    shell_state.prompt[shell_state.prompt_len] = '\0';
}


int main(void) {
    init_shell_state();
    syscall(ACTIVATE_KEYBOARD, 0, 0, 0);  // syscall 7

    while (true) {
        // print header prompt seperti sebelumnya...
        print_prompt();
        get_prompt();   // <-- pakai yang baru
    }
    return 0;
}
