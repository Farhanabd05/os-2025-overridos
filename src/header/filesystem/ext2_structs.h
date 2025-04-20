#ifndef EXT2_STRUCTS_H
#define EXT2_STRUCTS_H

#include "ext2_constants.h"
#include <stdint.h>
#include <stdbool.h>
#include "../stdlib/string.h"

/* Driver request packet */
struct EXT2DriverRequest {
    void    *buf;
    char    *name;
    uint8_t  name_len;
    uint32_t parent_inode;
    uint32_t buffer_size;
    bool     is_directory;
} __attribute__((packed));

/* Superblock layout */
struct EXT2Superblock {
    uint32_t s_inodes_count;
    uint32_t s_blocks_count;
    uint32_t s_r_blocks_count;
    uint32_t s_free_blocks_count;
    uint32_t s_free_inodes_count;
    uint32_t s_first_data_block;
    uint32_t s_first_ino;
    uint32_t s_blocks_per_group;
    uint32_t s_frags_per_group;
    uint32_t s_inodes_per_group;
    uint16_t s_magic;
    uint8_t  s_prealloc_blocks;
    uint8_t  s_prealloc_dir_blocks;
} __attribute__((packed));

/* Block group descriptor */
struct EXT2BlockGroupDescriptor {
    uint32_t bg_block_bitmap;
    uint32_t bg_inode_bitmap;
    uint32_t bg_inode_table;
    uint16_t bg_free_blocks_count;
    uint16_t bg_free_inodes_count;
    uint16_t bg_used_dirs_count;
    uint16_t bg_pad;
    uint32_t bg_reserved[3];
} __attribute__((packed));

struct EXT2BlockGroupDescriptorTable {
    struct EXT2BlockGroupDescriptor table[GROUPS_COUNT];
};

/* Inode structure */
struct EXT2Inode {
    uint16_t i_mode;
    uint32_t i_size;
    uint32_t i_blocks;
    uint32_t i_block[15];
} __attribute__((packed));

struct EXT2InodeTable {
    struct EXT2Inode table[INODES_PER_GROUP];
};

/* Directory entry */
struct EXT2DirectoryEntry {
    uint32_t inode;
    uint16_t rec_len;
    uint16_t name_len;
    uint8_t  file_type;
} __attribute__((packed));

#endif // EXT2_STRUCTS_H
