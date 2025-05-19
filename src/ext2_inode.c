// File: ext2_inode.c
#include "header/filesystem/ext2_inode.h"
#include "header/filesystem/ext2_constants.h"
#include "header/filesystem/ext2_structs.h"
#include "header/driver/disk.h" // disk_read_block / disk_write_block
#include <string.h>


struct EXT2Superblock _superblock;
struct EXT2BlockGroupDescriptorTable bgdt;

// helper bit operations on byte-array bitmap
static inline bool test_bit(const uint8_t *bitmap, uint32_t index)
{
    return bitmap[index / 8] & (1 << (index % 8));
}

static inline void set_bit(uint8_t *bitmap, uint32_t index)
{
    bitmap[index / 8] |= 1 << (index % 8);
}

static inline void clear_bit(uint8_t *bitmap, uint32_t index)
{
    bitmap[index / 8] &= ~(1 << (index % 8));
}

uint32_t disk_alloc_block(uint32_t preferred_group)
{
    uint8_t bitmap[BLOCK_SIZE];
    uint32_t groups = GROUPS_COUNT;
    for (uint32_t i = 0; i < groups; i++)
    {
        uint32_t bg = (preferred_group + i) % groups;
        read_blocks(bitmap, bgdt.table[bg].bg_block_bitmap, 1);
        for (uint32_t b = _superblock.s_first_data_block; b < _superblock.s_blocks_per_group; b++)
        {
            if (!test_bit(bitmap, b))
            {
                set_bit(bitmap, b);
                write_blocks(bitmap, bgdt.table[bg].bg_block_bitmap, 1);
                // update superblock free count
                _superblock.s_free_blocks_count--;
                write_blocks(&_superblock, SUPERBLOCK_BLOCK, SUPERBLOCK_BLOCK_COUNT);
                return bg * _superblock.s_blocks_per_group + b;
            }
        }
    }
    return 0;
}

/**
 * @brief Bebaskan satu blok data
 * @param block_num nomor blok global yang akan di-free
 */
void disk_free_block(uint32_t block_num)
{
    uint8_t bitmap[BLOCK_SIZE];
    uint32_t bg = block_num / _superblock.s_blocks_per_group;
    uint32_t local = block_num % _superblock.s_blocks_per_group;
    read_blocks(bitmap, bgdt.table[bg].bg_block_bitmap, 1);
    clear_bit(bitmap, local);
    write_blocks(bitmap, bgdt.table[bg].bg_block_bitmap, 1);
    // update superblock free count
    _superblock.s_free_blocks_count++;
    write_blocks(&_superblock, SUPERBLOCK_BLOCK, SUPERBLOCK_BLOCK_COUNT);
}

uint32_t inode_to_bgd(uint32_t inode)
{
    if (_superblock.s_inodes_per_group == 0) return 0;
    return (inode - 1) / _superblock.s_inodes_per_group;
}

uint32_t inode_to_local(uint32_t inode)
{
    if (_superblock.s_inodes_per_group == 0) return 0;
    return (inode - 1) % _superblock.s_inodes_per_group;
}

uint32_t allocate_node(void)
{   
    for (uint32_t bg = 0; bg < GROUPS_COUNT; ++bg)
    {
        // load inode bitmap
        uint8_t buf[BLOCK_SIZE];
        read_blocks(buf, bgdt.table[bg].bg_inode_bitmap, 1);

        for (uint32_t i = 0; i < _superblock.s_inodes_per_group; ++i)
        {
            if (!test_bit(buf, i))
            {
                // skip reversed inode
                if ((bg * _superblock.s_inodes_per_group + i + 1) == 1) continue;
                set_bit(buf, i);
                _superblock.s_free_inodes_count--;
                write_blocks(buf, bgdt.table[bg].bg_inode_bitmap, 1);
                write_blocks(&_superblock,
                             SUPERBLOCK_BLOCK,
                             SUPERBLOCK_BLOCK_COUNT);
                return (bg * _superblock.s_inodes_per_group) + i + 1;
            }
        }
    }
    return 0; // none free
}

void deallocate_node(uint32_t inode)
{
    if (inode == 0) return;  // inode 0 tidak valid
    uint32_t bg = inode_to_bgd(inode);
    uint32_t local = inode_to_local(inode);

    uint8_t buf[BLOCK_SIZE];
    read_blocks(buf, bgdt.table[bg].bg_inode_bitmap, 1);
    clear_bit(buf, local);
    // write back inode bitmap
    write_blocks(buf, bgdt.table[bg].bg_inode_bitmap, 1);
    // update superblock
    _superblock.s_free_inodes_count++;
    // write back superblock
    write_blocks(&_superblock,
                 SUPERBLOCK_BLOCK,
                 SUPERBLOCK_BLOCK_COUNT);
}

void deallocate_blocks(uint32_t block_num, uint32_t blocks)
{
    uint8_t buf[BLOCK_SIZE];
    read_blocks(buf, block_num, 1);
    for (uint32_t i = 0; i < blocks; i++)
    {
        clear_bit(buf, i);
    }
    write_blocks(buf, block_num, 1);
}

uint32_t deallocate_block(uint32_t block_num, uint32_t blocks_per_group,
                          struct BlockBuffer *bitmap, uint32_t depth,
                          uint32_t *last_bgd, bool bgd_loaded)
{
    if (depth == 0)
    {
        deallocate_blocks(*(uint32_t *)bitmap->buf, blocks_per_group);
        return 0;
    }
    for (uint32_t i = 0; i < blocks_per_group; i++)
    {
        uint32_t bg = block_num / blocks_per_group;
        uint32_t local = block_num % blocks_per_group;
        if (bg == *last_bgd && bgd_loaded)
        {
            clear_bit(bitmap->buf, local);
        }
        else
        {
            read_blocks(bitmap->buf, bgdt.table[bg].bg_block_bitmap, 1);
            clear_bit(bitmap->buf, local);
            write_blocks(bitmap->buf, bgdt.table[bg].bg_block_bitmap, 1);
        }
    }
    return 0;
}

void sync_node(struct EXT2Inode *node, uint32_t inode)
{
    uint32_t bg = inode_to_bgd(inode);
    uint32_t local = inode_to_local(inode);
    uint32_t inode_size = sizeof(struct EXT2Inode);
    uint32_t per_block = BLOCK_SIZE / inode_size;
    uint32_t blk_idx = local / per_block;
    uint32_t offset = local % per_block;
    uint8_t buf[BLOCK_SIZE];
    read_blocks(buf, bgdt.table[bg].bg_inode_table + blk_idx, 1);
    memcpy(buf + offset * inode_size, node, inode_size);
    write_blocks(buf, bgdt.table[bg].bg_inode_table + blk_idx, 1);
}

void allocate_node_blocks(void *ptr, struct EXT2Inode *node, uint32_t prefered_bgd)
{
    uint32_t needed = (node->i_size + BLOCK_SIZE - 1) / BLOCK_SIZE;
    uint32_t idx = 0;
    // Direct blocks
    while (idx < 12 && needed)
    {
        uint32_t blk = disk_alloc_block(prefered_bgd);
        node->i_block[idx] = blk;
        write_blocks((uint8_t *)ptr + idx * BLOCK_SIZE, blk, 1);
        idx++;
        needed--;
    }

    // Indirect block (single)
    if (needed > 0)
    {
        uint32_t indirect_blk = disk_alloc_block(prefered_bgd);
        node->i_block[12] = indirect_blk;
        uint32_t indirect_buf[BLOCK_SIZE / 4] = {0};
        for (uint32_t i = 0; i < BLOCK_SIZE / 4 && needed; i++)
        {
            uint32_t blk = disk_alloc_block(prefered_bgd);
            indirect_buf[i] = blk;
            write_blocks((uint8_t *)ptr + idx * BLOCK_SIZE, blk, 1);
            idx++;
            needed--;
        }
        write_blocks(indirect_buf, indirect_blk, 1);
    }

    // Double indirect block
    if (needed > 0)
    {
        uint32_t double_indirect_blk = disk_alloc_block(prefered_bgd);
        node->i_block[13] = double_indirect_blk;
        uint32_t dbl_indirect_buf[BLOCK_SIZE / 4] = {0};
        for (uint32_t i = 0; i < BLOCK_SIZE / 4 && needed; i++)
        {
            uint32_t indirect_blk = disk_alloc_block(prefered_bgd);
            dbl_indirect_buf[i] = indirect_blk;
            uint32_t indirect_buf[BLOCK_SIZE / 4] = {0};
            for (uint32_t j = 0; j < BLOCK_SIZE / 4 && needed; j++)
            {
                uint32_t blk = disk_alloc_block(prefered_bgd);
                indirect_buf[j] = blk;
                write_blocks((uint8_t *)ptr + idx * BLOCK_SIZE, blk, 1);
                idx++;
                needed--;
            }
            write_blocks(indirect_buf, indirect_blk, 1);
        }
        write_blocks(dbl_indirect_buf, double_indirect_blk, 1);
    }

    // Triple indirect block
    if (needed > 0)
    {
        uint32_t triple_indirect_blk = disk_alloc_block(prefered_bgd);
        node->i_block[14] = triple_indirect_blk;
        uint32_t tpl_indirect_buf[BLOCK_SIZE / 4] = {0};
        for (uint32_t i = 0; i < BLOCK_SIZE / 4 && needed; i++)
        {
            uint32_t double_indirect_blk = disk_alloc_block(prefered_bgd);
            tpl_indirect_buf[i] = double_indirect_blk;
            uint32_t dbl_indirect_buf[BLOCK_SIZE / 4] = {0};
            for (uint32_t j = 0; j < BLOCK_SIZE / 4 && needed; j++)
            {
                uint32_t indirect_blk = disk_alloc_block(prefered_bgd);
                dbl_indirect_buf[j] = indirect_blk;
                uint32_t indirect_buf[BLOCK_SIZE / 4] = {0};
                for (uint32_t k = 0; k < BLOCK_SIZE / 4 && needed; k++)
                {
                    uint32_t blk = disk_alloc_block(prefered_bgd);
                    indirect_buf[k] = blk;
                    write_blocks((uint8_t *)ptr + idx * BLOCK_SIZE, blk, 1);
                    idx++;
                    needed--;
                }
                write_blocks(indirect_buf, indirect_blk, 1);
            }
            write_blocks(dbl_indirect_buf, double_indirect_blk, 1);
        }
        write_blocks(tpl_indirect_buf, triple_indirect_blk, 1);
    }
}


struct EXT2Inode get_inode(uint32_t inode) {
    struct EXT2Inode result = {0};

    if (inode == 0 || inode > _superblock.s_inodes_count) {
        return result; // inode invalid, kembalikan inode kosong
    }

    uint32_t bg = inode_to_bgd(inode);
    uint32_t local = inode_to_local(inode);
    uint32_t inode_size = sizeof(struct EXT2Inode);
    uint32_t per_block = BLOCK_SIZE / inode_size;
    uint32_t blk_idx = local / per_block;
    uint32_t offset = local % per_block;

    uint8_t buf[BLOCK_SIZE];
    read_blocks(buf, bgdt.table[bg].bg_inode_table + blk_idx, 1);

    memcpy(&result, buf + offset * inode_size, inode_size);
    return result;
}