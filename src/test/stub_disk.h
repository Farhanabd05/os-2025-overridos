#ifndef _STUB_DISK_H
#define _STUB_DISK_H

#include <string.h>
#include <stdint.h>
// #include "disk.h"

void read_blocks(void *ptr, uint32_t lba, uint8_t count);

void write_blocks(const void *ptr, uint32_t lba, uint8_t count);

#endif