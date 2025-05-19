// File: ext2_constants.h
#ifndef EXT2_CONSTANTS_H
#define EXT2_CONSTANTS_H

#include "../driver/disk.h"
#include <stdint.h>
#include <stdbool.h>

/* Filesystem constants */
#define BOOT_SECTOR              0        // legacy from FAT32 filesystem
#define SUPERBLOCK_SECTOR 1 // sector of superblock [Not in IF2130 OS]
#define DISK_SPACE               4194304u // 4MB disk space
#define EXT2_SUPER_MAGIC         0xEF53   // ext2 filesystem identifier
#define INODE_SIZE               sizeof(struct EXT2Inode)
#define INODES_PER_TABLE         (BLOCK_SIZE / INODE_SIZE)
#define GROUPS_COUNT             ((BLOCK_SIZE / sizeof(struct EXT2BlockGroupDescriptor)) / 2u)
#define BLOCKS_PER_GROUP         (DISK_SPACE / BLOCK_SIZE / GROUPS_COUNT)
#define INODES_TABLE_BLOCK_COUNT 16u
#define INODES_PER_GROUP         (INODES_PER_TABLE * INODES_TABLE_BLOCK_COUNT)
#define BGDT_SECTOR 2 // sector of superblock [Not in IF2130 OS]

/* Inode type flags */
#define EXT2_S_IFREG 0x8000 // regular file
#define EXT2_S_IFDIR 0x4000 // directory

/* File type constants */
#define EXT2_FT_UNKNOWN  0 // unknown
#define EXT2_FT_REG_FILE 1 // regular file
#define EXT2_FT_DIR      2 // directory
#define EXT2_FT_NEXT     3 // character device

#define SUPERBLOCK_BLOCK 2
#define SUPERBLOCK_BLOCK_COUNT 2
#endif // EXT2_CONSTANTS_H