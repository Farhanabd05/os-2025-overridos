// File: ext2_inode.h
#ifndef EXT2_INODE_H
#define EXT2_INODE_H

#include "ext2_structs.h"
#include <stdint.h>
#include <stdbool.h>

extern struct EXT2Superblock _superblock;
extern struct EXT2BlockGroupDescriptorTable bgdt;

/* Inode group and allocation */
uint32_t inode_to_bgd(uint32_t inode);
uint32_t inode_to_local(uint32_t inode);
uint32_t allocate_node(void);
void deallocate_node(uint32_t inode);
void deallocate_blocks(uint32_t block_num, uint32_t blocks);
uint32_t deallocate_block(uint32_t block_num, uint32_t blocks_per_group, struct BlockBuffer *bitmap, uint32_t depth, uint32_t *last_bgd, bool bgd_loaded);

/* Sync and block assignment */
void sync_node(struct EXT2Inode *node, uint32_t inode);
void allocate_node_blocks(void *ptr, struct EXT2Inode *node, uint32_t prefered_bgd);

uint32_t disk_alloc_block(uint32_t preferred_group);
void disk_free_block(uint32_t block_num);
struct EXT2Inode get_inode(uint32_t inode);
#endif // EXT2_INODE_H