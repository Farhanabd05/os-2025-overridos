#include "header/filesystem/ext2_directory.h"

// Add prototype for get_inode if not already included


/* Directory entry helpers */
char *get_entry_name(void *entry) {
    if (entry == NULL) {
        return NULL; // Return NULL if the entry pointer is invalid
    }
    return (char *)entry + sizeof(struct EXT2DirectoryEntry);
}
struct EXT2DirectoryEntry* get_directory_entry(void *ptr, uint32_t offset) {
    return (struct EXT2DirectoryEntry *)((uint8_t *)ptr + offset);
}
struct EXT2DirectoryEntry* get_next_directory_entry(struct EXT2DirectoryEntry *entry) {
    return (struct EXT2DirectoryEntry *)((uint8_t *)entry + entry->rec_len);
}
uint16_t get_entry_record_len(uint8_t name_len) {
    // Round up to the nearest 4 bytes
    uint16_t record_len = sizeof(struct EXT2DirectoryEntry) + name_len;
    if (record_len % 4 != 0) {
        record_len += 4 - (record_len % 4);
    }
    return record_len;
    // return sizeof(struct EXT2DirectoryEntry) + name_len;
}
uint32_t get_dir_first_child_offset(void *ptr) {
    struct EXT2DirectoryEntry *entry = get_directory_entry(ptr, 0);
    if (!entry) return 0;
    return (uint32_t)((uint8_t *)entry + get_entry_record_len(entry->name_len));
}

/* Directory operations */
void init_directory_table(struct EXT2Inode *node, uint32_t inode, uint32_t parent_inode) {
    // initialize root directory
    struct BlockBuffer dir_block_buf = {0};
    struct EXT2DirectoryEntry* entry = (struct EXT2DirectoryEntry*)dir_block_buf.buf;
    
    // Entry 1: "."
    entry->inode = inode;
    entry->name_len = 1;
    entry->file_type = EXT2_FT_DIR;
    entry->rec_len = 12;  // 8-byte aligned: 9 (struct) + 1 (name) => round up to 12
    memcpy((char*)(entry + 1), ".", 1); // name starts immediately after the struct

    // Entry 2: ".."
    struct EXT2DirectoryEntry* entry2 = (struct EXT2DirectoryEntry*)((uint8_t*)entry + entry->rec_len);
    entry2->inode = parent_inode;
    entry2->name_len = 2;
    entry2->file_type = EXT2_FT_DIR;
    entry2->rec_len = BLOCK_SIZE - entry->rec_len; // Fill the rest
    memcpy((char*)(entry2 + 1), "..", 2);

    // Write block
    write_blocks(&dir_block_buf, node->i_block[0], 1);
}
bool is_directory_empty(uint32_t inode) {
    struct EXT2Inode node = get_inode(inode);
    if (node.i_size == 0) return true;
    struct BlockBuffer buf;
    read_blocks(&buf, node.i_block[0], 1);
    struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)buf.buf;
    if (entry->inode == 0) return true;
    return false;
}
int8_t read_directory(struct EXT2DriverRequest *prequest) {
    // Baca inode folder
    struct EXT2Inode dir_inode = get_inode(prequest->parent_inode);
    struct BlockBuffer buf;
    read_blocks(&buf, dir_inode.i_block[0], 1);

    // Iterasi semua entry, salin ke prequest->buf jika masih muat
    uint32_t offset = 0;
    uint8_t *dst = (uint8_t *)prequest->buf;
    while (offset < dir_inode.i_size) {
        struct EXT2DirectoryEntry *entry = get_directory_entry(buf.buf, offset);
        if (entry->inode != 0) {
            uint16_t rec_len = get_entry_record_len(entry->name_len);
            if (rec_len > prequest->buffer_size) break;
            memcpy(dst, entry, rec_len);
            dst += rec_len;
            prequest->buffer_size -= rec_len;
        }
        offset += entry->rec_len;
    }

    // Update buffer size
    prequest->buffer_size = (uint32_t)(dst - (uint8_t *)prequest->buf);
    return 0;
}

int8_t write_directory(struct EXT2DriverRequest *prequest) {
    // Check if parent inode exists and is a directory
    struct EXT2Inode parent_node = get_inode(prequest->parent_inode);
    if (parent_node.i_size == 0 || !(parent_node.i_mode & EXT2_S_IFDIR)) {
        return 2; // Parent directory invalid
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
            if (entry->rec_len == 0) break; // Invalid entry
            
            if (entry->inode != 0) {
                char *entry_name = get_entry_name(entry);
                if (entry->name_len == prequest->name_len && 
                    memcmp(entry_name, prequest->name, prequest->name_len) == 0) {
                    return 1; // Entry with same name already exists
                }
            }
            
            offset += entry->rec_len;
        }
    }
    
    // Allocate inode for new directory
    uint32_t new_inode = allocate_node();
    if (new_inode == 0) return -1; // Failed to allocate inode
    
    // Create and initialize the inode data structure
    struct EXT2Inode dir_node = {0};
    dir_node.i_mode = EXT2_S_IFDIR; // Directory
    dir_node.i_size = BLOCK_SIZE;   // Start with one block
    dir_node.i_blocks = 2;  // EXT2 counts in 512-byte chunks
    
    // Allocate a block for the directory contents
    uint32_t dir_block = disk_alloc_block(0); // First fit algorithm
    if (dir_block == 0) {
        deallocate_node(new_inode);
        return -1;
    }
    
    dir_node.i_block[0] = dir_block;
    
    // Update inode on disk
    sync_node(&dir_node, new_inode);
    
    // Initialize directory with "." and ".." entries
    init_directory_table(&dir_node, new_inode, prequest->parent_inode);
    
    // Find a place to add the directory entry in parent directory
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
            if (entry->inode == 0 && entry->rec_len >= get_entry_record_len(prequest->name_len)) {
                // Reuse this slot
                entry->inode = new_inode;
                entry->name_len = prequest->name_len;
                entry->file_type = EXT2_FT_DIR;
                memcpy(get_entry_name(entry), prequest->name, prequest->name_len);
                write_blocks(&dir_buf, parent_node.i_block[block_idx], 1);
                entry_added = true;
                break;
            }
            
            last_entry = entry;
            offset += entry->rec_len;
        }
        
        if (entry_added) {
            break;
        }
        
        // If last_entry exists, try to append after it
        if (last_entry) {
            uint16_t actual_last_len = get_entry_record_len(last_entry->name_len);
            uint32_t remaining_space = last_entry->rec_len - actual_last_len;
            
            if (remaining_space >= get_entry_record_len(prequest->name_len)) {
                // Adjust the last entry's record length to its actual size
                last_entry->rec_len = actual_last_len;
                
                // Create the new entry after the last one
                struct EXT2DirectoryEntry *new_entry = (struct EXT2DirectoryEntry *)((uint8_t *)last_entry + actual_last_len);
                new_entry->inode = new_inode;
                new_entry->name_len = prequest->name_len;
                new_entry->file_type = EXT2_FT_DIR;
                new_entry->rec_len = remaining_space;
                memcpy(get_entry_name(new_entry), prequest->name, prequest->name_len);
                
                write_blocks(&dir_buf, parent_node.i_block[block_idx], 1);
                entry_added = true;
                break;
            }
        }
    }
    
    if (entry_added) {
        // Update directory count in block group descriptor
        uint32_t bg = inode_to_bgd(new_inode);
        bgdt.table[bg].bg_used_dirs_count++;
        
        // Write BGDT to disk
        struct BlockBuffer bgdt_buf;
        memcpy(bgdt_buf.buf, &bgdt, sizeof(bgdt));
        write_blocks(&bgdt_buf, BGDT_SECTOR, 1);
        
        return 0;
    }
    
    // Need to allocate a new block for parent directory
    uint32_t new_dir_block = disk_alloc_block(0);
    if (new_dir_block == 0) {
        // Clean up allocated resources
        disk_free_block(dir_block);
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
        disk_free_block(dir_block);
        deallocate_node(new_inode);
        return -1;
    }
    
    // Initialize the new directory block
    struct BlockBuffer new_dir_buf = {0};
    struct EXT2DirectoryEntry *new_entry = (struct EXT2DirectoryEntry *)new_dir_buf.buf;
    new_entry->inode = new_inode;
    new_entry->name_len = prequest->name_len;
    new_entry->file_type = EXT2_FT_DIR;
    new_entry->rec_len = BLOCK_SIZE; // Use the whole block
    memcpy(get_entry_name(new_entry), prequest->name, prequest->name_len);
    
    // Update parent directory inode and write blocks
    parent_node.i_block[empty_block_idx] = new_dir_block;
    parent_node.i_size += BLOCK_SIZE;
    parent_node.i_blocks += 2;  // EXT2 counts in 512-byte units
    sync_node(&parent_node, prequest->parent_inode);
    write_blocks(&new_dir_buf, new_dir_block, 1);
    
    // Update directory count in block group descriptor
    uint32_t bg = inode_to_bgd(new_inode);
    bgdt.table[bg].bg_used_dirs_count++;
    
    // Write BGDT to disk
    struct BlockBuffer bgdt_buf;
    memcpy(bgdt_buf.buf, &bgdt, sizeof(bgdt));
    write_blocks(&bgdt_buf, BGDT_SECTOR, 1);
    
    return 0;
}

bool find_file_inode(uint32_t parent_inode, const char *name, uint32_t name_len) {
    struct EXT2DirectoryEntry entries[8];
    struct EXT2DriverRequest dir_req = {
        .buf = entries,
        .parent_inode = parent_inode,
        .buffer_size = sizeof(entries),
        .is_directory = true
    };
    
    read_directory(&dir_req);
    
    for (uint32_t offset = 0; offset < dir_req.buffer_size;) {
        struct EXT2DirectoryEntry *entry = (struct EXT2DirectoryEntry *)((uint8_t*)entries + offset);
        if (entry->inode == 0) break;
        
        char *entry_name = get_entry_name(entry);
        if (entry->name_len == name_len && memcmp(entry_name, name, name_len) == 0) {
            return entry->inode;
        }
        offset += entry->rec_len;
    }
    return 0;
}