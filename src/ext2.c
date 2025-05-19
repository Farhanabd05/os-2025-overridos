#include "header/filesystem/ext2.h"

const uint8_t fs_signature[BLOCK_SIZE] = {
    'C', 'o', 'u', 'r', 's', 'e', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ',  ' ',
    'D', 'e', 's', 'i', 'g', 'n', 'e', 'd', ' ', 'b', 'y', ' ', ' ', ' ', ' ',  ' ',
    'L', 'a', 'b', ' ', 'S', 'i', 's', 't', 'e', 'r', ' ', 'I', 'T', 'B', ' ',  ' ',
    'M', 'a', 'd', 'e', ' ', 'w', 'i', 't', 'h', ' ', '<', '3', ' ', ' ', ' ',  ' ',
    '-', '-', '-', '-', '-', '-', '-', '-', '-', '-', '-', '2', '0', '2', '5', '\n',
    [BLOCK_SIZE-2] = 'O',
    [BLOCK_SIZE-1] = 'k',
};

bool is_empty_storage(void) {
    char boot_sector_data[BLOCK_SIZE];
    read_blocks(boot_sector_data, BOOT_SECTOR, 1);

    // Bandingkan signature dengan awal dari boot sector
    return memcmp(boot_sector_data, fs_signature, BLOCK_SIZE) != 0;
}

void create_ext2(void) {
    // write fs_signature into boot sector
    struct BlockBuffer b;
    memcpy(b.buf, fs_signature, BLOCK_SIZE);
    write_blocks(&b, BOOT_SECTOR, 1);

    // initialize super block
    _superblock = (struct EXT2Superblock) {0};
    _superblock.s_inodes_count = INODES_PER_GROUP * GROUPS_COUNT;
    _superblock.s_blocks_count = BLOCKS_PER_GROUP * GROUPS_COUNT;

    _superblock.s_r_blocks_count = 0;
    _superblock.s_free_blocks_count = _superblock.s_blocks_count - 3 - (INODES_TABLE_BLOCK_COUNT + 2) * GROUPS_COUNT; // HARUS DIPERBAIKIN NANTI SESUAI SISA BERAPA BLOK LAGI
    _superblock.s_free_inodes_count = _superblock.s_inodes_count - 3 - (INODES_TABLE_BLOCK_COUNT + 2) * GROUPS_COUNT; // HARUS DIPERBAIKIN NANTI SESUAI SISA BERAPA INODE LAGI
    _superblock.s_first_data_block = 1;
    _superblock.s_first_ino = 1;

    _superblock.s_blocks_per_group = BLOCKS_PER_GROUP;
    _superblock.s_frags_per_group = BLOCKS_PER_GROUP;
    _superblock.s_inodes_per_group = INODES_PER_GROUP;

    _superblock.s_magic = EXT2_SUPER_MAGIC;
    _superblock.s_prealloc_blocks = 0;
    _superblock.s_prealloc_dir_blocks = 0;

    // write superblock
    struct BlockBuffer b2;
    memcpy(b2.buf, &_superblock, sizeof(_superblock));
    write_blocks(&b2, SUPERBLOCK_SECTOR, 1);

    // initialize block group descriptor table
    bgdt = (struct EXT2BlockGroupDescriptorTable) {0};
    uint32_t first_block_in_group = 0;

    for (unsigned int i = 0; i < GROUPS_COUNT; i++) {
        first_block_in_group = i * BLOCKS_PER_GROUP;
        
        // First group contains superblock and BGDT
        uint32_t metadata_start = (i == 0) ? 2 : 0;  // Superblock and BGDT are in blocks 1-2
        
        bgdt.table[i].bg_block_bitmap = first_block_in_group + metadata_start + 1;
        bgdt.table[i].bg_inode_bitmap = first_block_in_group + metadata_start + 2;
        bgdt.table[i].bg_inode_table = first_block_in_group + metadata_start + 3;
        
        // Calculate blocks used by metadata in this group
        uint32_t metadata_blocks = metadata_start + 2 + INODES_TABLE_BLOCK_COUNT; // 2 for bitmaps
        
        bgdt.table[i].bg_free_blocks_count = BLOCKS_PER_GROUP - metadata_blocks - ((i == 0) ? 1 : 0);
        
        // For first group, account for root inode
        bgdt.table[i].bg_free_inodes_count = INODES_PER_GROUP - ((i == 0) ? 1 : 0);
        bgdt.table[i].bg_used_dirs_count = (i == 0) ? 1 : 0;
        
        // Zero padding and reserved fields
        bgdt.table[i].bg_pad = 0;
        memset(bgdt.table[i].bg_reserved, 0, sizeof(bgdt.table[i].bg_reserved));
    }

    // write block group descriptor table
    struct BlockBuffer b3;
    memcpy(b3.buf, &bgdt, sizeof(bgdt));
    write_blocks(&b3, BGDT_SECTOR, 1);

    // update super block free blocks and free inodes
    _superblock.s_free_blocks_count = 0;
    _superblock.s_free_inodes_count = 0;
    for (unsigned int i = 0; i < GROUPS_COUNT; i++) {
        _superblock.s_free_blocks_count += bgdt.table[i].bg_free_blocks_count;
        _superblock.s_free_inodes_count += bgdt.table[i].bg_free_inodes_count;
    }

    // write superblock
    memcpy(b2.buf, &_superblock, sizeof(_superblock));
    write_blocks(&b2, SUPERBLOCK_SECTOR, 1);

    // initialize block bitmap
    for (unsigned int i = 0; i < GROUPS_COUNT; i++) {
        struct BlockBuffer block_bitmap = {0};
        uint32_t used_blocks = BLOCKS_PER_GROUP - bgdt.table[i].bg_free_blocks_count; // block bitmap + inode bitmap + inode table

        for (uint32_t j = 0; j < used_blocks; j++) {
            block_bitmap.buf[j / 8] |= 1 << (j % 8);
        }

        write_blocks(&block_bitmap, bgdt.table[i].bg_block_bitmap, 1);
    }

    // initialize inode bitmap
    for (unsigned int i = 0; i < GROUPS_COUNT; i++) {
        struct BlockBuffer inode_bitmap = {0};
    
        if (i == 0) {
            inode_bitmap.buf[0] |= 1;  // inode 1 (root)
        }
    
        write_blocks(&inode_bitmap, bgdt.table[i].bg_inode_bitmap, 1);
    }

    // initialize root inode
    struct EXT2Inode root_inode = {0};

    root_inode.i_mode = EXT2_S_IFDIR;           // EXT2_S_IFDIR = 0x4000
    root_inode.i_size = BLOCK_SIZE;             // 1 blok
    root_inode.i_blocks = 1;                    // EXT2 counts in 512-byte chunks = 2
    root_inode.i_block[0] = 21;                 // blok untuk isi direktori root

    struct BlockBuffer inode_table_buf;
    memcpy(&((struct EXT2Inode *)inode_table_buf.buf)[0], &root_inode, sizeof(struct EXT2Inode)); // inode 1 = index 0
    write_blocks(&inode_table_buf, bgdt.table[0].bg_inode_table, 1);

    // initialize root directory
    init_directory_table(&root_inode, 1, 1);
}

void initialize_filesystem_ext2(void) {
    if (is_empty_storage()) {
        create_ext2();
    } else {
        // Membaca superblock dari block ke-1
        struct BlockBuffer b;
        read_blocks(&b, 1, 1);
        memcpy(&_superblock, b.buf, sizeof(struct EXT2Superblock));

        // Membaca Block Group Descriptor Table dari block ke-2
        read_blocks(&b, 2, 1);
        memcpy(&bgdt, b.buf, sizeof(struct EXT2BlockGroupDescriptorTable));
    }
}

int8_t read(struct EXT2DriverRequest request) {
    // Jika direktori, delegasikan ke read_directory
    if (request.is_directory) {
        return read_directory(&request);
    }

    // Baca inode file
    struct EXT2Inode node = get_inode(request.parent_inode);
    if (node.i_size == 0) {
        return -1; // inode kosong atau invalid
    }

    // Hitung jumlah byte yang akan dibaca
    uint32_t to_read = node.i_size;
    if (to_read > request.buffer_size) {
        to_read = request.buffer_size;
    }

    // Baca blok satu per satu
    uint8_t *dst = (uint8_t *)request.buf;
    uint32_t blocks = (to_read + BLOCK_SIZE - 1) / BLOCK_SIZE;
    for (uint32_t i = 0; i < blocks; i++) {
        read_blocks(dst + i * BLOCK_SIZE, node.i_block[i], 1);
    }

    return 0;
}
