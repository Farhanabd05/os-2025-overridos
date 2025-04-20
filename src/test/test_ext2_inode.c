#include "../header/filesystem/ext2_inode.h"
#include "../header/filesystem/ext2_constants.h"
#include "../header/filesystem/ext2_structs.h"
#include "../header/driver/disk.h" // disk_read_block / disk_write_block
#include "stub_disk.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <assert.h>
extern struct EXT2Superblock _superblock;
extern struct EXT2BlockGroupDescriptorTable bgdt;

/*
compile:
gcc -o test_ext2_inode test/test_ext2_inode.c ext2_inode.c test/stub_disk.c portio.c -I header/filesystem/ -I header/driver/ -I header/cpu/
run:
./test_ext2_inode
*/
int main()
{
    // Inisialisasi superblock dengan benar
    _superblock.s_inodes_per_group = INODES_PER_GROUP;
    _superblock.s_blocks_per_group = BLOCKS_PER_GROUP;
    _superblock.s_free_inodes_count = INODES_PER_GROUP * GROUPS_COUNT - 1; // Reserve inode 1
    _superblock.s_free_blocks_count = BLOCKS_PER_GROUP * GROUPS_COUNT;

    // Inisialisasi block group descriptor
    bgdt.table[0].bg_inode_bitmap = 4; // Lokasi bitmap inode group 0
    bgdt.table[0].bg_block_bitmap = 3;
    bgdt.table[0].bg_inode_table = 5;
    _superblock.s_first_data_block = 1;

    // Test allocate_node()
    uint32_t inode = allocate_node();
    assert(inode == 2); // Pastikan inode pertama yang dialokasi adalah 2
    printf("Allocated inode: %d\n", inode);

    // Test deallocate_node
    deallocate_node(inode);
    printf("Deallocated inode: %d\n", inode);

    // Test disk_alloc_block
    uint32_t block_num = disk_alloc_block(0);
    printf("Allocated block: %d\n", block_num);

    // Test disk_free_block
    disk_free_block(block_num);
    printf("Freed block: %d\n", block_num);

    // Test inode_to_bgd
    uint32_t bgd = inode_to_bgd(inode);
    printf("BGD of inode: %d\n", bgd);

    // Test inode_to_local
    uint32_t local = inode_to_local(inode);
    printf("Local inode: %d\n", local);

    // Test sync_node
    struct EXT2Inode node;
    node.i_size = 10;
    sync_node(&node, inode);
    printf("Synced node: %d\n", inode);

    // Test allocate_node_blocks
    void *ptr = malloc(10);
    allocate_node_blocks(ptr, &node, 0);
    printf("Allocated node blocks: %d\n", inode);

    return 0;
}
