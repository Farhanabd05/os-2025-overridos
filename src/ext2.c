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

bool check_directory(uint32_t inode) {
    if(inode > INODES_PER_GROUP*GROUPS_COUNT)return 0;

	uint32_t inode_bgd = inode_to_bgd(inode);
	uint32_t local_inode = inode_to_local(inode);
	uint32_t i_table_entry = (local_inode-1)/INODES_PER_TABLE;
	uint32_t i_t_inode_entry = (local_inode-1)%INODES_PER_TABLE;

	struct BlockBuffer inode_table;
	read_blocks(&inode_table,bgdt.table[inode_bgd].bg_inode_table+i_table_entry,1);
	
	struct EXT2Inode* inode_table_ptr = (struct EXT2Inode*) &inode_table;
	inode_table_ptr+=i_t_inode_entry;

	return (inode_table_ptr->i_mode == EXT2_S_IFDIR);
}

int8_t write(struct EXT2DriverRequest *request) {
    // If it's a directory request, delegate to write_directory
    if (request->is_directory) {
        return write_directory(request);
    }
    
    // Check if parent inode exists and is a directory
    struct EXT2Inode parent_node = get_inode(request->parent_inode);
    if(request->parent_inode <= 0 || request->parent_inode > INODES_PER_GROUP * GROUPS_COUNT) {
        return 2; // Parent directory invalid
    }

    if(!check_directory(request->parent_inode)) {
        return 2; // Parent inode is not a directory
    }
    
    // Check if a file or folder with the same name already exists in parent directory
    struct BlockBuffer dir_buf;
    
    // Search through all blocks of the directory
    for (int block_idx = 0; block_idx < 12; block_idx++) { // Direct blocks only
        if (parent_node.i_block[block_idx] == 0) {
            break; // End of directory blocks
        }
        
        read_blocks(&dir_buf, parent_node.i_block[block_idx], 1);
        uint32_t offset = 0;
        
        while (offset < BLOCK_SIZE) {
            struct EXT2DirectoryEntry *entry = get_directory_entry(&dir_buf, offset);
            if (entry->rec_len == 0) break; // Invalid entry, end of entries
            
            if (entry->inode != 0) {
                char *entry_name = get_entry_name(entry);
                if (entry->name_len == request->name_len && 
                    memcmp(entry_name, request->name, request->name_len) == 0) {
                    return 1; // Entry with same name already exists
                }
            }
            
            offset += entry->rec_len;
        }
    }
    
    // Allocate inode for new file
    uint32_t new_inode = allocate_node();
    if (new_inode == 0) return -1; // Failed to allocate inode
    
    // Create and initialize the inode data structure
    struct EXT2Inode file_node = {0};
    file_node.i_mode = EXT2_S_IFREG; // Regular file
    file_node.i_size = request->buffer_size;
    
    // Calculate needed blocks and allocate them (First Fit Algorithm)
    uint32_t blocks_needed = (request->buffer_size + BLOCK_SIZE - 1) / BLOCK_SIZE;
    file_node.i_blocks = blocks_needed * 2;  // EXT2 counts in 512-byte chunks
    
    // Allocate data blocks and write data
    uint8_t *src = (uint8_t *)request->buf;
    for (uint32_t i = 0; i < blocks_needed; i++) {
        uint32_t block = disk_alloc_block(0); // First fit algorithm
        if (block == 0) {
            // Cleanup if allocation fails
            for (uint32_t j = 0; j < i; j++) {
                disk_free_block(file_node.i_block[j]);
            }
            deallocate_node(new_inode);
            return -1;
        }
        
        file_node.i_block[i] = block;
        
        // Write data to block
        struct BlockBuffer data_buf = {0};
        uint32_t bytes_to_write = request->buffer_size - (i * BLOCK_SIZE);
        if (bytes_to_write > BLOCK_SIZE) bytes_to_write = BLOCK_SIZE;
        
        memcpy(data_buf.buf, src + (i * BLOCK_SIZE), bytes_to_write);
        write_blocks(&data_buf, block, 1);
    }
    
    // Update inode on disk
    sync_node(&file_node, new_inode);
    
    // --- Now find a place to add the directory entry ---
    
    // First try to find a deleted entry we can reuse or append to existing entries
    bool entry_added = false;
    
    for (int block_idx = 0; block_idx < 12; block_idx++) { // Direct blocks only
        if (parent_node.i_block[block_idx] == 0) {
            break; // End of directory blocks
        }
        
        read_blocks(&dir_buf, parent_node.i_block[block_idx], 1);
        uint32_t offset = 0;
        struct EXT2DirectoryEntry *last_entry = NULL;
        
        // First pass: look for deleted entries to reuse
        while (offset < BLOCK_SIZE) {
            struct EXT2DirectoryEntry *entry = get_directory_entry(&dir_buf, offset);
            if (entry->rec_len == 0) break; // Invalid entry
            
            // Found a deleted entry we can reuse
            if (entry->inode == 0 && entry->rec_len >= get_entry_record_len(request->name_len)) {
                // Reuse this slot
                entry->inode = new_inode;
                entry->name_len = request->name_len;
                entry->file_type = EXT2_FT_REG_FILE;
                memcpy(get_entry_name(entry), request->name, request->name_len);
                write_blocks(&dir_buf, parent_node.i_block[block_idx], 1);
                entry_added = true;
                break;
            }
            
            last_entry = entry;
            offset += entry->rec_len;
        }
        
        // If we added the entry, we're done
        if (entry_added) {
            break;
        }
        
        // If last_entry exists, try to append after it
        if (last_entry) {
            // Calculate remaining space after the last entry's actual size
            uint16_t actual_last_len = get_entry_record_len(last_entry->name_len);
            uint32_t remaining_space = last_entry->rec_len - actual_last_len;
            
            // If we have enough space, add the entry
            if (remaining_space >= get_entry_record_len(request->name_len)) {
                // Adjust the record length of the last entry to its actual size
                last_entry->rec_len = actual_last_len;
                
                // Create the new entry after the last one
                struct EXT2DirectoryEntry *new_entry = (struct EXT2DirectoryEntry *)((uint8_t *)last_entry + actual_last_len);
                new_entry->inode = new_inode;
                new_entry->name_len = request->name_len;
                new_entry->file_type = EXT2_FT_REG_FILE;
                new_entry->rec_len = remaining_space;
                memcpy(get_entry_name(new_entry), request->name, request->name_len);
                
                write_blocks(&dir_buf, parent_node.i_block[block_idx], 1);
                entry_added = true;
                break;
            }
        }
    }
    
    // If we added the entry, we're done
    if (entry_added) {
        return 0;
    }
    
    // If we get here, we need to allocate a new block for the directory
    uint32_t new_dir_block = disk_alloc_block(0);
    if (new_dir_block == 0) {
        // Clean up allocated resources
        for (uint32_t i = 0; i < blocks_needed; i++) {
            disk_free_block(file_node.i_block[i]);
        }
        deallocate_node(new_inode);
        return -1;
    }
    
    // Find an empty block pointer slot in the directory inode
    int empty_block_idx = -1;
    for (int i = 0; i < 12; i++) { // Direct blocks only for simplicity
        if (parent_node.i_block[i] == 0) {
            empty_block_idx = i;
            break;
        }
    }
    
    if (empty_block_idx == -1) {
        // No space for additional blocks in directory inode
        disk_free_block(new_dir_block);
        for (uint32_t i = 0; i < blocks_needed; i++) {
            disk_free_block(file_node.i_block[i]);
        }
        deallocate_node(new_inode);
        return -1;
    }
    
    // Initialize the new directory block
    struct BlockBuffer new_dir_buf = {0};
    struct EXT2DirectoryEntry *new_entry = (struct EXT2DirectoryEntry *)new_dir_buf.buf;
    new_entry->inode = new_inode;
    new_entry->name_len = request->name_len;
    new_entry->file_type = EXT2_FT_REG_FILE;
    new_entry->rec_len = BLOCK_SIZE; // Use the whole block
    memcpy(get_entry_name(new_entry), request->name, request->name_len);
    
    // Update directory inode and write blocks
    parent_node.i_block[empty_block_idx] = new_dir_block;
    parent_node.i_size += BLOCK_SIZE;
    parent_node.i_blocks += 2;  // EXT2 counts in 512-byte units
    sync_node(&parent_node, request->parent_inode);
    write_blocks(&new_dir_buf, new_dir_block, 1);

    return 0;
}

/* Delete file or directory from the filesystem */
int8_t delete(struct EXT2DriverRequest request) {
    // Check if parent inode exists and is a directory
    struct EXT2Inode parent_node = get_inode(request.parent_inode);
    if (parent_node.i_size == 0 || !(parent_node.i_mode & EXT2_S_IFDIR)) {
        return 2; // Parent directory invalid
    }
    
    // Find the entry in parent directory
    struct BlockBuffer dir_buf;
    uint32_t target_inode = 0;
    struct EXT2DirectoryEntry *target_entry = NULL;
    uint32_t target_block_idx = 0;
    uint32_t prev_offset = 0;
    struct EXT2DirectoryEntry *prev_entry = NULL;
    
    // Iterate through directory blocks
    for (int block_idx = 0; block_idx < 12; block_idx++) {
        if (parent_node.i_block[block_idx] == 0) {
            break; // End of directory blocks
        }
        
        read_blocks(&dir_buf, parent_node.i_block[block_idx], 1);
        
        uint32_t offset = 0;
        prev_offset = 0;
        prev_entry = NULL;
        
        while (offset < BLOCK_SIZE) {
            struct EXT2DirectoryEntry *entry = get_directory_entry(&dir_buf, offset);
            if (entry->rec_len == 0) break;
            
            if (entry->inode != 0) {
                if (entry->name_len == request.name_len && 
                    memcmp(get_entry_name(entry), request.name, request.name_len) == 0) {
                    target_inode = entry->inode;
                    target_entry = entry;
                    target_block_idx = block_idx;
                    break;
                }
            }
            
            prev_entry = entry;
            prev_offset = offset;
            offset += entry->rec_len;
        }
        
        if (target_inode != 0) break;
    }
    
    if (target_inode == 0) {
        return 1; // Entry not found
    }
    
    // Get the inode of the entry to be removed
    struct EXT2Inode target_node = get_inode(target_inode);
    
    // Check if it's a directory and not empty
    if (target_node.i_mode & EXT2_S_IFDIR) {
        if (!is_directory_empty(target_inode)) {
            return 2; // Directory not empty
        }
        
        // If this is a directory, decrement the used directory count in BGD
        uint32_t bg = inode_to_bgd(target_inode);
        if (bgdt.table[bg].bg_used_dirs_count > 0) {
            bgdt.table[bg].bg_used_dirs_count--;
        }
        
        // Write BGDT back
        struct BlockBuffer bgdt_buf;
        memcpy(bgdt_buf.buf, &bgdt, sizeof(bgdt));
        write_blocks(&bgdt_buf, BGDT_SECTOR, 1);
    }
    
    // Free all data blocks associated with the inode
    for (uint32_t i = 0; i < 12; i++) { // Direct blocks only for simplicity
        if (target_node.i_block[i] != 0) {
            disk_free_block(target_node.i_block[i]);
        } else {
            break;
        }
    }
    
    // Free the inode
    deallocate_node(target_inode);
    
    // Mark the directory entry as unused (set inode to 0)
    // Read the block again since it might have been modified
    read_blocks(&dir_buf, parent_node.i_block[target_block_idx], 1);
    target_entry = get_directory_entry(&dir_buf, prev_offset + prev_entry->rec_len);
    
    // Two options:
    // 1. If it's the first entry in the block, just mark it as unused
    // 2. If it's not the first entry, merge it with the previous entry
    
    if (prev_entry == NULL || prev_offset == 0) {
        // It's the first entry, just mark it as unused
        target_entry->inode = 0;
    } else {
        // Merge with previous entry by extending its rec_len
        prev_entry = get_directory_entry(&dir_buf, prev_offset);
        prev_entry->rec_len += target_entry->rec_len;
    }
    
    // Write back the directory block
    write_blocks(&dir_buf, parent_node.i_block[target_block_idx], 1);
    
    return 0;
}
