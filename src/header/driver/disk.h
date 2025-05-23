/**
 * @file disk.h
 * @brief Provides interface for ATA disk driver using block-based operations.
 *
 * The disk driver implements Logical Block Addressing (LBA) and blocking
 * operations with busy-wait until completion.
 */

 #ifndef _DISK_H
 #define _DISK_H
 
 #include <stdint.h>
 #include <stdbool.h>
 #include <stddef.h>
 
 /** Status register bits for ATA (register 0x1F7) */
 #define ATA_STATUS_BSY   0x80  /**< Drive busy */
 #define ATA_STATUS_RDY   0x40  /**< Drive ready */
 #define ATA_STATUS_DRQ   0x08  /**< Data request */
 #define ATA_STATUS_DF    0x20  /**< Device fault */
 #define ATA_STATUS_ERR   0x01  /**< Error occurred */
 
  /** Full block size: 512 bytes */
 #define BLOCK_SIZE 512
 /** Half the block size: 256 words (512 bytes) */
 #define HALF_BLOCK_SIZE 256

 // Block buffer data type - @param buf Byte buffer with size of BLOCK_SIZE
struct BlockBuffer {
    uint8_t buf[BLOCK_SIZE * 16];
} ; // __attribute__((packed)); If want to ignore offset in memory use this : __attribute__((packed))
 
 /**
  * @brief Read multiple 512-byte blocks from disk.
  *
  * Blocking operation: busy-waits until the read completes.
  *
  * @param ptr       Pointer to the memory buffer where data will be stored.
  * @param logical_block_address  Starting block address (LBA).
  * @param block_count  Number of blocks to read.
  */
 void read_blocks(void *ptr,
                  uint32_t logical_block_address,
                  uint8_t block_count);
 
 /**
  * @brief Write multiple 512-byte blocks to disk.
  *
  * Blocking operation: busy-waits until the write completes.
  *
  * @param ptr       Pointer to the memory buffer containing data to write.
  * @param logical_block_address  Starting block address (LBA).
  * @param block_count  Number of blocks to write.
  */
 void write_blocks(const void *ptr,
                   uint32_t logical_block_address,
                   uint8_t block_count);
 
 #endif 