#include <stdint.h>
#include <stddef.h>
#include "../header/stdlib/string.h"

void* memset(void *s, int c, size_t n) {
    uint8_t *buf = (uint8_t*) s;
    for (size_t i = 0; i < n; i++)
        buf[i] = (uint8_t) c;
    return s;
}

void* memcpy(void* restrict dest, const void* restrict src, size_t n) {
    uint8_t *dstbuf       = (uint8_t*) dest;
    const uint8_t *srcbuf = (const uint8_t*) src;
    for (size_t i = 0; i < n; i++)
        dstbuf[i] = srcbuf[i];
    return dstbuf;
}

int memcmp(const void *s1, const void *s2, size_t n) {
    const uint8_t *buf1 = (const uint8_t*) s1;
    const uint8_t *buf2 = (const uint8_t*) s2;
    for (size_t i = 0; i < n; i++) {
        if (buf1[i] < buf2[i])
            return -1;
        else if (buf1[i] > buf2[i])
            return 1;
    }

    return 0;
}

void *memmove(void *dest, const void *src, size_t n) {
    uint8_t *dstbuf       = (uint8_t*) dest;
    const uint8_t *srcbuf = (const uint8_t*) src;
    if (dstbuf < srcbuf) {
        for (size_t i = 0; i < n; i++)
            dstbuf[i]   = srcbuf[i];
    } else {
        for (size_t i = n; i != 0; i--)
            dstbuf[i-1] = srcbuf[i-1];
    }

    return dest;
}

int strlen(const char *str) {
    int len = 0;
    while (str[len] != '\0') {
        len++;
    }
    return len;
}

int strncmp(const char *s1, const char *s2, size_t n){
    for (size_t i = 0; i < n; i++) {
        if (s1[i] != s2[i]) {
            return s1[i] - s2[i];
        }
        if (s1[i] == '\0') {
            break;
        }
    }
    return 0;
}

char *strncpy(char *dest, const char *src, size_t n) {
    size_t i;
    for (i = 0; i < n && src[i] != '\0'; i++)
        dest[i] = src[i];
    for ( ; i < n; i++)
        dest[i] = '\0';
    return dest;
}

int strcmp(const char *s1, const char *s2) {
    while (*s1 && (*s1 == *s2)) {
        s1++;
        s2++;
    }
    return *(const unsigned char*)s1 - *(const unsigned char*)s2;
}

char *strrchr(const char *s, int c) {
    const char *last = NULL;
    do {
        if (*s == (char)c)
            last = s;
    } while (*s++);
    return (char *)last;
}

char *strcpy(char *dest, const char *src) {
    char *ret = dest;
    while ((*dest++ = *src++));
    return ret;
}

char *strcat(char *dest, const char *src) {
    char *ret = dest;
    while (*dest)
        dest++;
    while ((*dest++ = *src++));
    return ret;
}

size_t strcspn(const char *s1, const char *s2) {
    size_t len = 0;
    const char *p;
    while (s1[len] != '\0') {
        for (p = s2; *p != '\0'; p++) {
            if (s1[len] == *p) {
                return len;
            }
        }
        len++;
    }
    return len;
}

char* my_strtok(char* str, char delim) {
    static char* saved_token = NULL;
    char* token_start;

    if (str != NULL) {
        // New string, update saved_token
        saved_token = str;
    } else if (saved_token == NULL || *saved_token == '\0') {
        // No more tokens left
        return NULL;
    }

    // Find the start of the next token
    token_start = saved_token;

    // Skip leading delimiters
    while (*token_start == delim) {
        token_start++;
    }

    if (*token_start == '\0') {
        // No more tokens
        saved_token = NULL;
        return NULL;
    }

    // Find the end of the token
    char* token_end = token_start;
    while (*token_end != '\0' && *token_end != delim) {
        token_end++;
    }

    // Update saved_token for next call
    if (*token_end == '\0') {
        saved_token = token_end; // Point to the end of the string
    } else {
        *token_end = '\0';  // Null-terminate the token
        saved_token = token_end + 1;  // Move saved_token to next token
    }

    return token_start;
}

int string_to_int(const char *str) {
    int result = 0;
    int sign = 1; // Sign of the number, initially positive

    // Handle negative sign if present
    if (*str == '-') {
        sign = -1;
        str++; // Move to the next character
    }

    // Iterate through each character of the string
    while (*str != '\0') {
        // Check if the character is a digit
        if (*str >= '0' && *str <= '9') {
            // Convert the character to its integer value and add it to the result
            result = result * 10 + (*str - '0');
        } else {
            // If a non-digit character is encountered, stop conversion
            break;
        }
        str++; // Move to the next character
    }

    return sign * result;
}
int wordLen(const char* str, uint16_t idx) {
    int ctr = 0;
    int word_start = -1;
    int word_end = -1;

    for (int i = 0; i<strlen(str)-1; i++) {
        if (word_start != -1 && word_end == -1 && str[i] == ' ') {
            word_end = i;
        }
        if (i == 0 && str[i] != ' ') {
            ctr++;
            if (ctr == idx + 1) {
                word_start = i;
            }
        }
        else if (str[i] ==' ' && str[i+1] != ' ') {
            ctr++;
            if (ctr == idx + 1) {
                word_start = i + 1;
            }
        }
    }

    if (word_end == -1)
        word_end = strlen(str);

    uint16_t n = word_end - word_start;
    return n;
}

void getWord(const char* str, uint16_t idx, char* buf) {
    int ctr = 0;
    int word_start = -1;

    for (int i = 0; i<strlen(str)-1; i++) {
        if (i == 0 && str[i] != ' ') {
            ctr++;
            if (ctr == idx + 1) {
                word_start = i;
            }
        }
        else if (str[i] ==' ' && str[i+1] != ' ') {
            ctr++;
            if (ctr == idx + 1) {
                word_start = i + 1;
            }
        }
    }
    
    uint16_t n = wordLen(str, idx);
    for (int i = 0; i < n; i++) {
        buf[i] = str[word_start + i];
    }
    buf[n] = '\0';
}

int countWords(const char* str) {
    int ctr = 0;
    for (int i = 0; i<strlen(str)-1; i++) {
        if (i == 0 && str[i] != ' ') {
            ctr++;
        }
        else if (str[i] ==' ' && str[i+1] != ' ') {
            ctr++;
        }
    }
    return ctr;
}
