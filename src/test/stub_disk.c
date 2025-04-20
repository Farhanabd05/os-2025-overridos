
#include "stub_disk.h"
#include <string.h>
#include <stdint.h>
// #include "disk.h"

#define MOCK_DISK_SIZE 8192
#define BLOCK_SIZE 512
uint8_t fake_disk[MOCK_DISK_SIZE * BLOCK_SIZE];

void read_blocks(void *ptr, uint32_t lba, uint8_t count) {
    memcpy(ptr, &fake_disk[lba * BLOCK_SIZE], count * BLOCK_SIZE);
}

void write_blocks(const void *ptr, uint32_t lba, uint8_t count) {
    memcpy(&fake_disk[lba * BLOCK_SIZE], ptr, count * BLOCK_SIZE);
}
